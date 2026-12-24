// Ripple Live – Desktop-Hülle (Tauri).
// Die Visuals selbst sind die unveränderte Web-App; hier kommt nur dazu, was der macOS-WebView fehlt:
// MIDI (natives CoreMIDI über midir), absturzsichere Aufnahme direkt in eine Datei, Speichern-Dialoge,
// das „Interface-Fenster“ als echtes zweites Fenster, „Bildschirm wach halten“ und Updates.

use std::{
    collections::HashMap,
    fs::{self, OpenOptions},
    io::Write,
    path::PathBuf,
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
    ipc::{InvokeBody, Request},
    utils::config::BackgroundThrottlingPolicy,
    webview::NewWindowResponse,
    AppHandle, Emitter, Manager, RunEvent, State, WebviewUrl, WebviewWindowBuilder, WindowEvent,
};

use tauri_plugin_dialog::{DialogExt, MessageDialogButtons};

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

/// Schreibt Bytes an einen Pfad, den der Nutzer im Speichern-Dialog gewählt hat (Preset-Export).
#[tauri::command]
async fn save_bytes(request: Request<'_>) -> Result<(), String> {
    let path = request
        .headers()
        .get("x-path")
        .and_then(|v| v.to_str().ok())
        .map(pct_decode)
        .ok_or("Pfad fehlt")?;
    let InvokeBody::Raw(bytes) = request.body() else {
        return Err("Keine Daten".into());
    };
    fs::write(path, bytes).map_err(|e| e.to_string())
}

#[cfg(feature = "selftest")]
mod selftest;
mod update;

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
    for (label, w) in app.webview_windows() {
        if label.starts_with("ui-") {
            let _ = w.destroy();
        }
    }
}

// ---------- Live-Sicherheit ----------

/// Live-Sperre der Web-App an? Dann fragt Beenden nach.
static LIVE: AtomicBool = AtomicBool::new(false);
static ASKING: AtomicBool = AtomicBool::new(false);
/// Beim letzten Mal abgestürzt (Merker-Datei war noch da)?
static CRASHED: AtomicBool = AtomicBool::new(false);
static LOADS: AtomicU32 = AtomicU32::new(0);

fn marker(app: &AppHandle) -> Option<PathBuf> {
    let d = app.path().app_data_dir().ok()?;
    fs::create_dir_all(&d).ok()?;
    Some(d.join("laeuft"))
}

/// true nach einem Absturz – oder wenn die Seite im laufenden Betrieb neu geladen wurde.
#[tauri::command]
fn was_crash() -> bool {
    LOADS.fetch_add(1, Ordering::SeqCst) > 0 || CRASHED.load(Ordering::SeqCst)
}

#[tauri::command]
fn set_live(on: bool) {
    LIVE.store(on, Ordering::SeqCst);
}

/// Einziger Weg zum Beenden (⌘Q und roter Knopf): bei aktiver Live-Sperre erst nachfragen.
fn request_quit(app: &AppHandle) {
    if !LIVE.load(Ordering::SeqCst) {
        return finish_quit(app);
    }
    if ASKING.swap(true, Ordering::SeqCst) {
        return;
    }
    let a = app.clone();
    app.dialog()
        .message("Die Live-Sperre ist an. Ripple Live wirklich beenden?")
        .title("Ripple Live")
        .buttons(MessageDialogButtons::OkCancelCustom("Beenden".into(), "Weiterspielen".into()))
        .show(move |yes| {
            ASKING.store(false, Ordering::SeqCst);
            if yes {
                finish_quit(&a);
            }
        });
}

fn finish_quit(app: &AppHandle) {
    if !RECORDING.swap(false, Ordering::SeqCst) {
        return app.exit(0);
    }
    // Erst die Aufnahme sauber beenden (die Web-App ruft danach app_quit), spätestens nach 6 s schließen.
    let _ = app.emit_to("main", "app-close-req", ());
    let app = app.clone();
    thread::spawn(move || {
        thread::sleep(Duration::from_secs(6));
        app.exit(0);
    });
}

/// Eigenes Menü: kein ⌘W (schloss das Bild mitten in der Show), ⌘Q läuft über request_quit.
#[cfg(target_os = "macos")]
fn build_menu(app: &AppHandle) -> tauri::Result<()> {
    use tauri::menu::{MenuBuilder, MenuItemBuilder, SubmenuBuilder};
    let quit = MenuItemBuilder::with_id("quit", "Ripple Live beenden").accelerator("CmdOrCtrl+Q").build(app)?;
    let main = SubmenuBuilder::new(app, "Ripple Live").about(None).separator().hide().hide_others().separator().item(&quit).build()?;
    let edit = SubmenuBuilder::new(app, "Bearbeiten").undo().redo().separator().cut().copy().paste().select_all().build()?;
    let window = SubmenuBuilder::new(app, "Fenster").minimize().fullscreen().build()?;
    app.set_menu(MenuBuilder::new(app).items(&[&main, &edit, &window]).build()?)?;
    Ok(())
}

/// Beendet die App, nachdem die Web-App eine laufende Aufnahme sauber abgeschlossen hat.
#[tauri::command]
fn app_quit(app: AppHandle) {
    app.exit(0);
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
            ui_destroy(w.app_handle().clone());
            let _ = w.reload();
        }
    });
    builder
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_window_state::Builder::default().build())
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
            save_bytes,
            ui_window_mode,
            ui_destroy,
            app_quit,
            disk_free,
            was_crash,
            set_live,
            update::app_version,
            update::update_check,
            update::update_install,
            update::update_restart,
            #[cfg(feature = "selftest")]
            selftest::selftest_save,
            #[cfg(feature = "selftest")]
            selftest::selftest_partial,
            #[cfg(feature = "selftest")]
            selftest::selftest_midi,
            #[cfg(feature = "selftest")]
            selftest::selftest_windows,
            #[cfg(feature = "selftest")]
            selftest::selftest_close_ui,
            #[cfg(feature = "selftest")]
            selftest::selftest_close_main,
            #[cfg(feature = "selftest")]
            selftest::selftest_kill_web,
            #[cfg(feature = "selftest")]
            selftest::selftest_mode,
            #[cfg(feature = "selftest")]
            selftest::selftest_marke
        ])
        .on_menu_event(|app, ev| {
            if ev.id().as_ref() == "quit" {
                request_quit(app);
            }
        })
        .setup(|app| {
            if let Some(m) = marker(app.handle()) {
                CRASHED.store(m.exists(), Ordering::SeqCst);
                let _ = fs::write(m, b"1");
            }
            #[cfg(target_os = "macos")]
            build_menu(app.handle())?;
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
                    let label = format!("ui-{}", UI_N.fetch_add(1, Ordering::SeqCst));
                    let b = WebviewWindowBuilder::new(&opener, &label, WebviewUrl::External(url))
                        .inner_size(1280.0, 820.0)
                        .window_features(features)
                        .disable_drag_drop_handler()
                        .title("Ripple Live – Interface");
                    match b.build() {
                        Ok(window) => NewWindowResponse::Create { window },
                        Err(e) => {
                            eprintln!("Interface-Fenster: {e}");
                            NewWindowResponse::Deny
                        }
                    }
                });
            #[cfg(feature = "selftest")]
            let main = main.initialization_script(include_str!("../selftest.js"));
            main.build()?;

            // MIDI darf nie dauerhaft ausfallen: endet die Überwachung (Fehler im Treiber), startet sie neu.
            thread::spawn(move || loop {
                let h = handle.clone();
                let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(move || midi_watch(h)));
                thread::sleep(Duration::from_secs(3));
            });

            // Bildschirm während des Auftritts wach halten (macOS).
            #[cfg(target_os = "macos")]
            {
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
                if label.starts_with("ui-") {
                    // Interface erst ins Hauptfenster zurückholen, dann schließen (die Web-App erledigt das).
                    api.prevent_close();
                    let _ = window.app_handle().emit_to("main", "ui-close-req", label);
                } else if label == "main" {
                    api.prevent_close();
                    request_quit(window.app_handle());
                }
            }
        })
        .build(tauri::generate_context!())
        .expect("Ripple Live konnte nicht gestartet werden")
        .run(|app, ev| {
            if let RunEvent::Exit = ev {
                if update::RESTARTING.load(Ordering::SeqCst) {
                    return;
                }
                if let Some(m) = marker(app) {
                    let _ = fs::remove_file(m);
                }
            }
        });
}
