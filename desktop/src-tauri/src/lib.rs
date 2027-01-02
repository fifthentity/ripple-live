// Ripple Live – Desktop-Hülle (Tauri).
// Die Visuals selbst sind die unveränderte Web-App; hier kommt nur dazu, was der macOS-WebView fehlt:
// MIDI (natives CoreMIDI über midir), absturzsichere Aufnahme direkt in eine Datei, Speichern-Dialoge,
// das „Interface-Fenster“ als echtes zweites Fenster, „Bildschirm wach halten“ und Updates.

use std::{
    collections::HashMap,
    fs::{self, OpenOptions},
    io::{Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
    sync::{
        atomic::{AtomicBool, AtomicU32, Ordering},
        mpsc, Mutex,
    },
    thread,
    time::Duration,
};

use midir::{Ignore, MidiInput, MidiInputConnection, MidiOutput, MidiOutputConnection};
use serde::Serialize;
use tauri::{
    ipc::{InvokeBody, Request, Response},
    utils::config::BackgroundThrottlingPolicy,
    webview::NewWindowResponse,
    AppHandle, Emitter, Manager, RunEvent, State, WebviewUrl, WebviewWindowBuilder, WindowEvent,
};

// ---------- MIDI ----------

#[derive(Serialize, Clone, PartialEq, Default)]
struct Ports {
    inputs: Vec<String>,
    outputs: Vec<String>,
}

#[derive(Serialize, Clone)]
struct MidiMsg {
    port: String,
    data: Vec<u8>,
}

struct MidiState {
    ports: Mutex<Ports>,
    out: Mutex<mpsc::Sender<(String, Vec<u8>)>>,
}

/// Portnamen eindeutig machen (zwei gleiche Geräte → „Name 2“).
fn unique(names: Vec<String>) -> Vec<String> {
    let mut seen: HashMap<String, u32> = HashMap::new();
    names
        .into_iter()
        .map(|n| {
            let c = seen.entry(n.clone()).or_insert(0);
            *c += 1;
            if *c == 1 {
                n
            } else {
                format!("{n} {c}")
            }
        })
        .collect()
}

fn input_names(mi: &MidiInput) -> Vec<String> {
    unique(mi.ports().iter().map(|p| mi.port_name(p).unwrap_or_default()).collect())
}

fn output_names(mo: &MidiOutput) -> Vec<String> {
    unique(mo.ports().iter().map(|p| mo.port_name(p).unwrap_or_default()).collect())
}

fn connect_input(app: &AppHandle, name: &str) -> Option<MidiInputConnection<()>> {
    let mut mi = MidiInput::new("Ripple Live").ok()?;
    mi.ignore(Ignore::ActiveSense); // SysEx kommt durch: das APC40 meldet so seine Fader-Stellungen
    let names = input_names(&mi);
    let idx = names.iter().position(|n| n == name)?;
    let port = mi.ports().get(idx)?.clone();
    let app = app.clone();
    let port_name = name.to_string();
    mi.connect(
        &port,
        "ripple-live-in",
        move |_ts, msg, _| {
            let _ = app.emit(
                "midi-msg",
                MidiMsg {
                    port: port_name.clone(),
                    data: msg.to_vec(),
                },
            );
        },
        (),
    )
    .ok()
}

/// Hält alle MIDI-Eingänge verbunden und meldet neue/entfernte Geräte (Hot-Plug).
fn midi_watch(app: AppHandle) {
    let (Ok(scan_in), Ok(scan_out)) = (MidiInput::new("Ripple Live Scan"), MidiOutput::new("Ripple Live Scan")) else {
        return; // der Aufrufer versucht es in ein paar Sekunden erneut
    };
    let mut conns: HashMap<String, MidiInputConnection<()>> = HashMap::new();
    let mut known_outs: Vec<String> = Vec::new();
    loop {
        let ins = input_names(&scan_in);
        let outs = output_names(&scan_out);
        conns.retain(|n, _| ins.contains(n));
        // Abgesteckte Ausgänge schließen, damit die LEDs nach dem Wiederanstecken sicher eine frische Verbindung bekommen
        for n in known_outs.iter().filter(|n| !outs.contains(n)) {
            let _ = app.state::<MidiState>().out.lock().unwrap_or_else(|e| e.into_inner()).send((n.clone(), Vec::new()));
        }
        known_outs = outs.clone();
        for n in &ins {
            if !conns.contains_key(n) {
                if let Some(c) = connect_input(&app, n) {
                    conns.insert(n.clone(), c);
                }
            }
        }
        let now = Ports {
            inputs: ins.into_iter().filter(|n| conns.contains_key(n)).collect(),
            outputs: outs,
        };
        let changed = {
            let st = app.state::<MidiState>();
            let mut p = st.ports.lock().unwrap_or_else(|e| e.into_inner());
            if *p != now {
                *p = now.clone();
                true
            } else {
                false
            }
        };
        if changed {
            let _ = app.emit("midi-ports", now);
        }
        thread::sleep(Duration::from_millis(1500));
    }
}

/// Eigener Thread für MIDI-Ausgänge (Verbindungen bleiben offen).
fn midi_out(rx: mpsc::Receiver<(String, Vec<u8>)>) {
    let mut conns: HashMap<String, MidiOutputConnection> = HashMap::new();
    for (name, data) in rx {
        if data.is_empty() {
            conns.remove(&name); // Gerät wurde abgesteckt
            continue;
        }
        if !conns.contains_key(&name) {
            if let Ok(mo) = MidiOutput::new("Ripple Live") {
                let names = output_names(&mo);
                if let Some(port) = names.iter().position(|n| *n == name).and_then(|i| mo.ports().get(i).cloned()) {
                    if let Ok(c) = mo.connect(&port, "ripple-live-out") {
                        conns.insert(name.clone(), c);
                    }
                }
            }
        }
        if let Some(c) = conns.get_mut(&name) {
            if c.send(&data).is_err() {
                conns.remove(&name);
            }
        }
    }
}

#[tauri::command]
fn midi_ports(st: State<MidiState>) -> Ports {
    st.ports.lock().unwrap_or_else(|e| e.into_inner()).clone()
}

#[tauri::command]
fn midi_send(st: State<MidiState>, port: String, data: Vec<u8>) {
    let _ = st.out.lock().unwrap_or_else(|e| e.into_inner()).send((port, data));
}

// ---------- Aufnahme: direkt in ~/Movies/Ripple Live, jede Sekunde gesichert ----------

#[derive(Serialize)]
struct RecItem {
    name: String,
    size: u64,
}

fn rec_dir(app: &AppHandle) -> Result<PathBuf, String> {
    let d = app.path().video_dir().map_err(|e| e.to_string())?.join("Ripple Live");
    fs::create_dir_all(&d).map_err(|e| e.to_string())?;
    Ok(d)
}

fn rec_path(app: &AppHandle, name: &str) -> Result<PathBuf, String> {
    let ok = name.starts_with("ripple-")
        && !name.contains("..")
        && name.len() < 200
        && name.chars().all(|c| c.is_ascii_alphanumeric() || "._-".contains(c));
    if !ok {
        return Err("Ungültiger Dateiname".into());
    }
    Ok(rec_dir(app)?.join(name))
}

/// Läuft gerade eine Aufnahme? (Schützt vor versehentlichem Schließen.)
static RECORDING: AtomicBool = AtomicBool::new(false);

// Alle Datei-Befehle laufen als async außerhalb des Haupt-Threads: fsync und große Kopien
// würden sonst das Fenster anhalten und das Bild ruckeln lassen.
#[tauri::command(async)]
fn rec_open(app: AppHandle, name: String) -> Result<(), String> {
    fs::File::create(rec_path(&app, &name)?).map_err(|e| e.to_string())?;
    RECORDING.store(true, Ordering::SeqCst);
    Ok(())
}

#[tauri::command]
async fn rec_append(app: AppHandle, request: Request<'_>) -> Result<(), String> {
    let name = request
        .headers()
        .get("x-name")
        .and_then(|v| v.to_str().ok())
        .ok_or("Name fehlt")?
        .to_string();
    let InvokeBody::Raw(bytes) = request.body() else {
        return Err("Keine Daten".into());
    };
    let mut f = OpenOptions::new()
        .append(true)
        .open(rec_path(&app, &name)?)
        .map_err(|e| e.to_string())?;
    f.write_all(bytes).map_err(|e| e.to_string())?;
    f.sync_data().map_err(|e| e.to_string())?;
    Ok(())
}

#[tauri::command(async)]
fn rec_close(app: AppHandle, name: String) -> Result<(), String> {
    RECORDING.store(false, Ordering::SeqCst);
    let f = fs::File::open(rec_path(&app, &name)?).map_err(|e| e.to_string())?;
    let _ = f.sync_all();
    Ok(())
}

#[tauri::command(async)]
fn rec_list(app: AppHandle) -> Result<Vec<RecItem>, String> {
    let mut v = Vec::new();
    for e in fs::read_dir(rec_dir(&app)?).map_err(|e| e.to_string())?.flatten() {
        let name = e.file_name().to_string_lossy().to_string();
        if name.starts_with("ripple-") {
            if let Ok(m) = e.metadata() {
                if m.is_file() {
                    v.push(RecItem { name, size: m.len() });
                }
            }
        }
    }
    Ok(v)
}

#[tauri::command(async)]
fn rec_remove(app: AppHandle, name: String) -> Result<(), String> {
    fs::remove_file(rec_path(&app, &name)?).map_err(|e| e.to_string())
}

#[tauri::command(async)]
fn rec_export(app: AppHandle, name: String, dest: String) -> Result<(), String> {
    let src = rec_path(&app, &name)?;
    let dest = PathBuf::from(dest);
    if dest == src {
        return Ok(());
    }
    fs::copy(&src, &dest).map(|_| ()).map_err(|e| e.to_string())
}

#[tauri::command(async)]
fn rec_reveal(app: AppHandle) -> Result<(), String> {
    let d = rec_dir(&app)?;
    #[cfg(target_os = "macos")]
    let cmd = "open";
    #[cfg(target_os = "windows")]
    let cmd = "explorer";
    #[cfg(all(not(target_os = "macos"), not(target_os = "windows")))]
    let cmd = "xdg-open";
    std::process::Command::new(cmd).arg(d).spawn().map(|_| ()).map_err(|e| e.to_string())
}

/// Freier Speicher (Bytes) auf dem Laufwerk der Aufnahmen.
#[tauri::command(async)]
fn disk_free(app: AppHandle) -> Result<u64, String> {
    #[cfg(unix)]
    {
        use std::os::unix::ffi::OsStrExt;
        let c = std::ffi::CString::new(rec_dir(&app)?.as_os_str().as_bytes()).map_err(|e| e.to_string())?;
        // SAFETY: gültiger C-String, die Struktur gehört uns und wird nur bei Erfolg gelesen.
        let mut st: libc::statvfs = unsafe { std::mem::zeroed() };
        if unsafe { libc::statvfs(c.as_ptr(), &mut st) } != 0 {
            return Err(std::io::Error::last_os_error().to_string());
        }
        #[allow(clippy::unnecessary_cast)]
        Ok(st.f_bavail as u64 * st.f_frsize as u64)
    }
    #[cfg(not(unix))]
    {
        let _ = app;
        Err("unbekannt".into())
    }
}

fn pct_decode(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::with_capacity(b.len());
    let mut i = 0;
    while i < b.len() {
        if b[i] == b'%' && i + 2 < b.len() {
            if let Ok(v) = u8::from_str_radix(&s[i + 1..i + 3], 16) {
                out.push(v);
                i += 3;
                continue;
            }
        }
        out.push(b[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).to_string()
}

fn header(request: &Request<'_>, name: &str) -> Result<String, String> {
    let v = request.headers().get(name).and_then(|v| v.to_str().ok());
    v.map(pct_decode).ok_or(format!("{name} fehlt"))
}

/// Zwischendatei neben dem Ziel: „Abend.ripple“ → „.Abend.ripple.teil“.
fn part_path(path: &Path) -> Result<PathBuf, String> {
    let name = path.file_name().ok_or("Kein Dateiname")?.to_string_lossy();
    Ok(path.with_file_name(format!(".{name}.teil")))
}

/// Schreibt eine Datei, die der Nutzer im Speichern-Dialog gewählt hat, in Stücken: neu → dazu … → fertig (oder weg).
/// Erst ganz am Ende ersetzt sie das Original. Ein Absturz mitten im Sichern lässt die alte Datei heil.
#[tauri::command]
async fn file_part(request: Request<'_>) -> Result<(), String> {
    let path = PathBuf::from(header(&request, "x-path")?);
    let part = part_path(&path)?;
    let step = header(&request, "x-step")?;
    let bytes: &[u8] = match request.body() {
        InvokeBody::Raw(b) => b,
        _ => &[],
    };
    write_part(&path, &part, &step, bytes).map_err(|e| e.to_string())
}

fn write_part(path: &Path, part: &Path, step: &str, bytes: &[u8]) -> std::io::Result<()> {
    match step {
        "neu" => fs::File::create(part).map(|_| ()),
        "dazu" => OpenOptions::new().append(true).open(part)?.write_all(bytes),
        "fertig" => {
            OpenOptions::new().append(true).open(part)?.sync_all()?;
            fs::rename(part, path)
        }
        _ => fs::remove_file(part),
    }
}

/// Die Web-App darf nur Projektdateien von der Platte lesen.
fn project_path(path: &str) -> Result<PathBuf, String> {
    let p = PathBuf::from(path);
    match p.extension().and_then(|e| e.to_str()).map(str::to_ascii_lowercase).as_deref() {
        Some("ripple") | Some("json") => Ok(p),
        _ => Err("Das ist keine Projektdatei".into()),
    }
}

#[tauri::command(async)]
fn file_size(path: String) -> Result<u64, String> {
    let m = fs::metadata(project_path(&path)?).map_err(|e| e.to_string())?;
    if m.is_file() { Ok(m.len()) } else { Err("Das ist keine Datei".into()) }
}

#[tauri::command(async)]
fn file_read(path: String, start: u64, len: u64) -> Result<Response, String> {
    lies_stueck(&project_path(&path)?, start, len).map(Response::new)
}

fn lies_stueck(path: &Path, start: u64, len: u64) -> Result<Vec<u8>, String> {
    let mut f = fs::File::open(path).map_err(|e| e.to_string())?;
    f.seek(SeekFrom::Start(start)).map_err(|e| e.to_string())?;
    let mut b = Vec::new();
    f.take(len.min(16 << 20)).read_to_end(&mut b).map_err(|e| e.to_string())?;
    Ok(b)
}

/// Projekt, das per Doppelklick geöffnet wurde. Die Web-App holt es ab, sobald sie bereit ist.
static OPENED: Mutex<Option<String>> = Mutex::new(None);

#[tauri::command]
fn opened() -> Option<String> {
    OPENED.lock().ok()?.take()
}

fn open_project(app: &AppHandle, path: &Path) {
    let path = path.to_string_lossy().to_string();
    if project_path(&path).is_ok() {
        if let Ok(mut o) = OPENED.lock() {
            *o = Some(path);
        }
        let _ = app.emit_to("main", "open-file", ());
    }
}

mod ablage;
mod clips;
mod dialog;
mod editor;
mod neben;
mod ende;
mod lock;
mod pad;
mod protokoll;
mod schirm;
mod staende;
#[cfg(feature = "selftest")]
mod selftest;
mod formen;
mod update;
mod worte;
mod worte_maler;
mod worte_wache;
mod worte_zahlen;

// ---------- Interface-Fenster ----------

static UI_N: AtomicU32 = AtomicU32::new(0);

/// „Schwebend“: Interface-Fenster bleibt vor allen anderen Fenstern.
#[tauri::command]
fn ui_window_mode(app: AppHandle, on_top: bool) {
    for (label, w) in app.webview_windows() {
        if label.starts_with("ui-") {
            let _ = w.set_always_on_top(on_top);
        }
    }
}

#[tauri::command]
fn ui_destroy(app: AppHandle) {
    editor::loesen(&app);
    for (label, w) in app.webview_windows() {
        if label.starts_with("ui-") {
            let _ = w.destroy();
        }
    }
}

// ---------- Live-Sicherheit ----------

/// Live-Sperre der Web-App an? Dann fragt Beenden nach.
static LIVE: AtomicBool = AtomicBool::new(false);
/// Beim letzten Mal abgestürzt (Merker-Datei war noch da)?
static CRASHED: AtomicBool = AtomicBool::new(false);
static LOADS: AtomicU32 = AtomicU32::new(0);

fn marker(app: &AppHandle) -> Option<PathBuf> {
    let d = app.path().app_data_dir().ok()?;
    fs::create_dir_all(&d).ok()?;
    Some(d.join("laeuft"))
}

/// Was die Bildrate von außen begrenzt: Energiesparmodus, Wärme (0–3) und Bildwiederholrate des Bildschirms (0 = unbekannt).
#[derive(Serialize, Clone, Copy, Default)]
struct Power {
    low: bool,
    thermal: i64,
    hz: i64,
}

#[tauri::command]
async fn power(app: AppHandle) -> Power {
    #[cfg(target_os = "macos")]
    return mac::power(&app);
    #[cfg(not(target_os = "macos"))]
    {
        let _ = app;
        Power::default()
    }
}

#[cfg(target_os = "macos")]
mod mac {
    use super::Power;
    use objc2::runtime::AnyObject;
    use objc2::{class, msg_send, sel};
    use std::{sync::mpsc, thread, time::Duration};
    use tauri::{AppHandle, Manager, WebviewWindow};

    /// WebKit hält die Bildschleife an, sobald ein Fenster ganz verdeckt ist oder auf einem anderen Schreibtisch liegt.
    /// Beim Auftritt liegt aber oft das Kontrollfenster davor: Erkennung abschalten. Fehlt der Schalter, bleibt alles wie es ist.
    pub fn keep_drawing(w: &WebviewWindow) {
        let w = w.clone();
        // Nicht direkt aus dem Fensteraufbau heraus, sondern gleich danach über die Hauptschleife.
        thread::spawn(move || {
            thread::sleep(Duration::from_millis(250));
            let _ = w.with_webview(|v| unsafe {
                let k = v.inner() as *mut AnyObject;
                if k.is_null() {
                    return;
                }
                let ok: bool = msg_send![k, respondsToSelector: sel!(_setWindowOcclusionDetectionEnabled:)];
                if ok {
                    let _: () = msg_send![k, _setWindowOcclusionDetectionEnabled: false];
                }
            });
        });
    }

    pub fn power(app: &AppHandle) -> Power {
        let Some(w) = app.get_webview_window("main") else { return Power::default() };
        let (tx, rx) = mpsc::channel();
        let asked = w.with_webview(move |v| unsafe {
            let mut p = Power::default();
            let i: *mut AnyObject = msg_send![class!(NSProcessInfo), processInfo];
            if !i.is_null() {
                let ok: bool = msg_send![i, respondsToSelector: sel!(isLowPowerModeEnabled)];
                if ok {
                    p.low = msg_send![i, isLowPowerModeEnabled];
                }
                let t: isize = msg_send![i, thermalState];
                p.thermal = t as i64;
            }
            let n = v.ns_window() as *mut AnyObject;
            if !n.is_null() {
                let c: *mut AnyObject = msg_send![n, screen];
                if !c.is_null() {
                    let ok: bool = msg_send![c, respondsToSelector: sel!(maximumFramesPerSecond)];
                    if ok {
                        let f: isize = msg_send![c, maximumFramesPerSecond];
                        p.hz = f as i64;
                    }
                }
            }
            let _ = tx.send(p);
        });
        if asked.is_err() {
            return Power::default();
        }
        rx.recv_timeout(Duration::from_secs(2)).unwrap_or_default()
    }
}

/// true nach einem Absturz – oder wenn die Seite im laufenden Betrieb neu geladen wurde.
#[tauri::command]
fn was_crash() -> bool {
    lock::ruhe();
    LOADS.fetch_add(1, Ordering::SeqCst) > 0 || CRASHED.load(Ordering::SeqCst)
}

#[tauri::command]
fn set_live(app: AppHandle, on: bool) {
    LIVE.store(on, Ordering::SeqCst);
    if on {
        worte::freigeben(); // Speicher der Grafikkarte zurück an die Show
    }
    lock::show_mark(&app);
}

/// Eigenes Menü: kein ⌘W, kein ⌘H und kein ⌘M (sie nahmen das Bild mitten in der Show weg), ⌘Q fragt immer nach. Gesperrt ist es leer, dann gibt es auch keine Kurzbefehle.
#[cfg(target_os = "macos")]
fn build_menu(app: &AppHandle, locked: bool) -> tauri::Result<()> {
    use tauri::menu::{MenuBuilder, MenuItemBuilder, SubmenuBuilder};
    if locked {
        app.set_menu(MenuBuilder::new(app).item(&SubmenuBuilder::new(app, "Ripple Live").build()?).build()?)?;
        return Ok(());
    }
    let quit = MenuItemBuilder::with_id("quit", "Ripple Live beenden").accelerator("CmdOrCtrl+Q").build(app)?;
    let entry = |id: &str, name: &str, key: &str| MenuItemBuilder::with_id(id, name).accelerator(key).build(app);
    let file = SubmenuBuilder::new(app, "Ablage")
        .item(&entry("new", "Neues Projekt", "CmdOrCtrl+N")?)
        .item(&entry("open", "Öffnen …", "CmdOrCtrl+O")?)
        .separator()
        .item(&entry("save", "Sichern", "CmdOrCtrl+S")?)
        .item(&entry("as", "Sichern unter …", "CmdOrCtrl+Shift+S")?)
        .build()?;
    let main = SubmenuBuilder::new(app, "Ripple Live").about(None).separator().item(&quit).build()?;
    let edit = SubmenuBuilder::new(app, "Bearbeiten").undo().redo().separator().cut().copy().paste().select_all().build()?;
    let window = SubmenuBuilder::new(app, "Fenster")
        .item(&MenuItemBuilder::with_id("wechsel", "Bild ↔ Kontrollfenster (Tab)").build(app)?)
        .item(&entry("voll", "Bild füllt den Bildschirm", "Ctrl+Cmd+F")?)
        .separator()
        .item(&entry("holen", "Bild zurückholen", "CmdOrCtrl+Shift+B")?)
        .build()?;
    app.set_menu(MenuBuilder::new(app).items(&[&main, &file, &edit, &window]).build()?)?;
    Ok(())
}

/// Größe und Ort der Fenster merken, aber nie das Vollbild: Das setzt die App selbst, und zwar auf den richtigen Bildschirm.
pub fn lage_merken() -> tauri_plugin_window_state::StateFlags {
    use tauri_plugin_window_state::StateFlags as F;
    F::SIZE | F::POSITION | F::MAXIMIZED | F::VISIBLE
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    // CoreMIDI meldet neue/entfernte Geräte nur über die Run-Loop des Threads, der den ERSTEN Client anlegt.
    // Darum hier, auf dem Haupt-Thread, einen Client anlegen und offen halten – sonst bliebe die Geräteliste
    // auf dem Stand vom App-Start.
    if let Ok(keep) = MidiInput::new("Ripple Live Geräte") {
        std::mem::forget(keep);
    }

    let (tx, rx) = mpsc::channel();
    thread::spawn(move || midi_out(rx));

    let builder = tauri::Builder::default();
    // Stürzt der Web-Teil ab (macOS beendet z. B. den Grafikprozess), sofort neu laden statt weiß zu bleiben.
    // Die Web-App stellt danach Modus, Regler, Kamera, Audio und Aufnahme selbst wieder her.
    #[cfg(target_os = "macos")]
    let builder = builder.on_web_content_process_terminate(|w| {
        if w.label() == "main" {
            RECORDING.store(false, Ordering::SeqCst);
            protokoll::notiz("Web-Teil ist abgestürzt: wird neu geladen");
            lock::ruhe();
            editor::weg(w.app_handle());
            ui_destroy(w.app_handle().clone());
            let _ = w.reload();
        }
    });
    builder
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_window_state::Builder::default().with_state_flags(lage_merken()).with_filter(|l| !l.starts_with(editor::VOR)).build())
        .plugin(tauri_plugin_updater::Builder::new().build())
        .manage(update::Found::default())
        .manage(MidiState {
            ports: Mutex::new(Ports::default()),
            out: Mutex::new(tx),
        })
        .invoke_handler(tauri::generate_handler![
            midi_ports,
            midi_send,
            rec_open,
            rec_append,
            rec_close,
            rec_list,
            rec_remove,
            rec_export,
            rec_reveal,
            file_part,
            file_size,
            file_read,
            opened,
            dialog::datei_dialog,
            clips::clip_orte,
            clips::clip_ausweis,
            clips::clip_lesen,
            neben::render_finden,
            neben::render_lesen,
            neben::render_teil,
            staende::stand_teil,
            staende::stand_frei,
            staende::staende,
            staende::stand_projekt,
            ui_window_mode,
            ui_destroy,
            editor::ed_an,
            editor::ed_da,
            editor::ed_oben,
            editor::ed_zu,
            ende::app_quit,
            ende::ende_gesehen,
            ende::ende_nein,
            ende::ende_ja,
            schirm::lage,
            schirm::bild_auf,
            schirm::bild_anstoss,
            schirm::aus_an,
            schirm::aus_auf,
            schirm::aus_anstoss,
            schirm::aus_da,
            schirm::aus_weg,
            schirm::zurueckholen,
            schirm::vorn,
            schirm::wechseln,
            ablage::kopieren,
            protokoll::protokoll,
            protokoll::protokoll_lesen,
            protokoll::protokoll_zeigen,
            disk_free,
            was_crash,
            power,
            set_live,
            lock::screens,
            lock::set_locked,
            lock::pulse,
            lock::pointer,
            pad::gamepad,
            lock::bio_info,
            lock::bio_ask,
            lock::bio_cancel,
            lock::battery,
            formen::formen_holen,
            worte::worte_stand,
            worte::worte_laden,
            worte::worte_halt,
            worte::worte_frei,
            worte::worte_weg,
            worte::worte_malen,
            update::app_version,
            update::update_check,
            update::update_install,
            update::update_restart,
            #[cfg(feature = "selftest")]
            ablage::ablage_lesen,
            #[cfg(feature = "selftest")]
            selftest::selftest_save,
            #[cfg(feature = "selftest")]
            selftest::selftest_ziehen,
            #[cfg(feature = "selftest")]
            selftest::selftest_ordner,
            #[cfg(feature = "selftest")]
            selftest::selftest_partial,
            #[cfg(feature = "selftest")]
            selftest::selftest_midi,
            #[cfg(feature = "selftest")]
            selftest::selftest_windows,
            #[cfg(feature = "selftest")]
            selftest::selftest_close_ui,
            #[cfg(feature = "selftest")]
            selftest::selftest_editor,
            #[cfg(feature = "selftest")]
            selftest::selftest_cover,
            #[cfg(feature = "selftest")]
            selftest::selftest_close_main,
            #[cfg(feature = "selftest")]
            selftest::selftest_kill_web,
            #[cfg(feature = "selftest")]
            selftest::selftest_mode,
            #[cfg(feature = "selftest")]
            selftest::selftest_quit,
            #[cfg(feature = "selftest")]
            selftest::selftest_terminate,
            #[cfg(feature = "selftest")]
            selftest::selftest_beamer,
            #[cfg(feature = "selftest")]
            selftest::selftest_dialog,
            #[cfg(feature = "selftest")]
            selftest::selftest_lock,
            #[cfg(feature = "selftest")]
            selftest::selftest_mouse,
            #[cfg(feature = "selftest")]
            selftest::selftest_launchpad,
            #[cfg(feature = "selftest")]
            selftest::selftest_pad,
            #[cfg(feature = "selftest")]
            selftest::selftest_marke,
            #[cfg(feature = "selftest")]
            selftest::selftest_schirm
        ])
        .on_menu_event(|app, ev| {
            match ev.id().as_ref() {
                "quit" => ende::request_quit(app),
                id @ ("new" | "open" | "save" | "as" | "wechsel" | "voll" | "holen") => {
                    let _ = app.emit_to("main", "menu", id);
                }
                _ => {}
            }
        })
        .setup(|app| {
            if let Some(m) = marker(app.handle()) {
                CRASHED.store(m.exists(), Ordering::SeqCst);
                let _ = fs::write(m, b"1");
            }
            protokoll::start(app.handle(), CRASHED.load(Ordering::SeqCst));
            lock::started(app.handle(), CRASHED.load(Ordering::SeqCst));
            lock::watch(app.handle().clone());
            #[cfg(target_os = "macos")]
            build_menu(app.handle(), false)?;
            // Windows und Linux übergeben die doppelgeklickte Datei als Argument, macOS meldet sie als Ereignis (siehe unten).
            if let Some(p) = std::env::args().nth(1) {
                open_project(app.handle(), Path::new(&p));
            }
            let handle = app.handle().clone();
            let opener = app.handle().clone();
            let main = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
                .title("Ripple Live")
                // Clips und Preset-Dateien per Drag-and-drop: Tauri fängt Drops sonst ab, die Web-App sähe sie nie.
                .disable_drag_drop_handler()
                // Bild und Aufnahme laufen weiter, auch wenn das Fenster verdeckt ist (macOS 14+).
                .background_throttling(BackgroundThrottlingPolicy::Disabled)
                // Die Seite darf nie wegnavigieren (z. B. durch eine danebengefallene Datei).
                .on_navigation(|u| {
                    matches!(u.scheme(), "tauri" | "about" | "blob" | "data") || u.host_str().is_some_and(|h| h.ends_with("localhost"))
                })
                .inner_size(1440.0, 900.0)
                .min_inner_size(720.0, 480.0)
                .on_new_window(move |url, features| {
                    // window.open() der Web-App („Interface-Fenster“ / „Schwebend“) → echtes zweites Fenster,
                    // das mit dem Hauptfenster verbunden bleibt (gleiche WebView-Konfiguration).
                    // Hat die Web-App es angekündigt, ist es das Bild für Beamer 2.
                    let (aus, ed) = (schirm::aus_kommt(), editor::kommt());
                    if ed {
                        // Der Controller-Editor: nur Bedienung, er braucht keinen eigenen Bildtakt
                        let b = WebviewWindowBuilder::new(&opener, editor::name(), WebviewUrl::External(url))
                            .inner_size(1000.0, 600.0)
                            .window_features(features)
                            .min_inner_size(560.0, 420.0)
                            .disable_drag_drop_handler()
                            .title("Controller-Editor · APC40 mkII");
                        return match b.build() {
                            Ok(window) => NewWindowResponse::Create { window },
                            Err(e) => {
                                eprintln!("Controller-Editor: {e}");
                                NewWindowResponse::Deny
                            }
                        };
                    }
                    let label = format!("{}-{}", if aus { "aus" } else { "ui" }, UI_N.fetch_add(1, Ordering::SeqCst));
                    let mut b = WebviewWindowBuilder::new(&opener, &label, WebviewUrl::External(url))
                        .inner_size(1280.0, 820.0)
                        .window_features(features)
                        .disable_drag_drop_handler()
                        .title(if aus { "Ripple Live – Beamer 2" } else { "Ripple Live – Interface" });
                    if aus {
                        b = b.background_color(tauri::window::Color(0, 0, 0, 255));
                    }
                    match b.build() {
                        Ok(window) => {
                            #[cfg(target_os = "macos")]
                            mac::keep_drawing(&window);
                            NewWindowResponse::Create { window }
                        }
                        Err(e) => {
                            eprintln!("Interface-Fenster: {e}");
                            NewWindowResponse::Deny
                        }
                    }
                });
            #[cfg(feature = "selftest")]
            let main = main.initialization_script(include_str!("../selftest.js"));
            let main = main.build()?;
            #[cfg(target_os = "macos")]
            mac::keep_drawing(&main);
            #[cfg(not(target_os = "macos"))]
            let _ = main;
            schirm::watch(app.handle().clone());
            // Auch „Beenden“ im Dock läuft über die Warnung; der grüne Knopf legt keinen eigenen Schreibtisch mehr an
            #[cfg(target_os = "macos")]
            {
                let h = app.handle().clone();
                thread::spawn(move || {
                    thread::sleep(Duration::from_millis(600));
                    let a = h.clone();
                    let ok = lock::on_main(&h, move || {
                        if let Some(w) = a.get_webview_window("main") {
                            schirm::mac::ueberall(&w, false);
                        }
                        schirm::mac::dialoge_bewachen();
                        ende::mac::schutz(&a)
                    });
                    if ok != Some(true) {
                        protokoll::notiz("Beenden im Dock lässt sich auf diesem System nicht abfangen");
                    }
                });
            }

            // MIDI darf nie dauerhaft ausfallen: endet die Überwachung (Fehler im Treiber), startet sie neu.
            thread::spawn(move || loop {
                let h = handle.clone();
                let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(move || midi_watch(h)));
                thread::sleep(Duration::from_secs(3));
            });

            pad::watch(app.handle().clone());

            // Bildschirm während des Auftritts wach halten (macOS).
            #[cfg(target_os = "macos")]
            {
                schirm::mac::zeitkritisch();
                // Kein „App Nap“, wenn das Fenster verdeckt ist (wirkt ab dem nächsten Start).
                let _ = std::process::Command::new("defaults")
                    .args(["write", "io.github.fifthentity.ripplelive", "NSAppSleepDisabled", "-bool", "YES"])
                    .spawn();
                let _ = std::process::Command::new("caffeinate")
                    .args(["-d", "-i", "-w", &std::process::id().to_string()])
                    .spawn();
            }
            Ok(())
        })
        .on_window_event(|window, event| {
            if let WindowEvent::CloseRequested { api, .. } = event {
                let label = window.label().to_string();
                if lock::LOCKED.load(Ordering::SeqCst) {
                    api.prevent_close(); // gesperrt: Kein Fenster geht zu
                } else if label.starts_with("ui-") {
                    // Interface erst ins Hauptfenster zurückholen, dann schließen (die Web-App erledigt das).
                    api.prevent_close();
                    let _ = window.app_handle().emit_to("main", "ui-close-req", label);
                } else if label.starts_with("aus-") {
                    // Das Bild von Beamer 2 geht nur nach Rückfrage zu
                    api.prevent_close();
                    let _ = window.app_handle().emit_to("main", "aus-close-req", ());
                } else if label.starts_with(editor::VOR) {
                    // Erst räumt die Web-App auf, dann geht das Fenster zu
                    api.prevent_close();
                    let _ = window.app_handle().emit_to("main", "ed-close-req", ());
                } else if label == "main" {
                    api.prevent_close();
                    ende::request_quit(window.app_handle());
                }
            }
        })
        .build(tauri::generate_context!())
        .expect("Ripple Live konnte nicht gestartet werden")
        .run(|app, ev| {
            #[cfg(target_os = "macos")]
            if let RunEvent::Opened { urls } = &ev {
                if let Some(p) = urls.iter().find_map(|u| u.to_file_path().ok()) {
                    open_project(app, &p);
                }
            }
            if let RunEvent::ExitRequested { api, .. } = &ev {
                if lock::LOCKED.load(Ordering::SeqCst) {
                    api.prevent_exit();
                }
            }
            if let RunEvent::Exit = ev {
                if update::RESTARTING.load(Ordering::SeqCst) {
                    return;
                }
                if let Some(m) = marker(app) {
                    let _ = fs::remove_file(m);
                }
                lock::ended(app);
            }
        });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sichern_ersetzt_erst_am_ende() {
        let d = std::env::temp_dir().join(format!("ripple-test-{}", std::process::id()));
        fs::create_dir_all(&d).unwrap();
        let p = d.join("Mein Abend ü.ripple");
        fs::write(&p, b"alt").unwrap();
        let t = part_path(&p).unwrap();
        write_part(&p, &t, "neu", &[]).unwrap();
        write_part(&p, &t, "dazu", b"ne").unwrap();
        assert_eq!(fs::read(&p).unwrap(), b"alt");
        write_part(&p, &t, "dazu", b"u").unwrap();
        write_part(&p, &t, "fertig", &[]).unwrap();
        assert_eq!(fs::read(&p).unwrap(), b"neu");
        write_part(&p, &t, "neu", &[]).unwrap();
        write_part(&p, &t, "weg", &[]).unwrap();
        assert!(!t.exists());
        assert_eq!(fs::read(&p).unwrap(), b"neu");
        fs::remove_dir_all(&d).unwrap();
    }

    #[test]
    fn nur_projektdateien_lesen() {
        assert!(project_path("/a/b.ripple").is_ok() && project_path("/a/B.RIPPLE").is_ok() && project_path("/a/b.json").is_ok());
        assert!(project_path("/etc/passwd").is_err() && project_path("/a/.ripple").is_err() && project_path("/a/b.ripple/x.txt").is_err());
    }
}
