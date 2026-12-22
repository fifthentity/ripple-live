// Ripple Live – Desktop-Hülle (Tauri).
// Die Visuals selbst sind die unveränderte Web-App; hier kommt nur dazu, was der macOS-WebView fehlt:
// MIDI (natives CoreMIDI über midir), absturzsichere Aufnahme direkt in eine Datei, Speichern-Dialoge,
// das „Interface-Fenster“ als echtes zweites Fenster und „Bildschirm wach halten“.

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
    AppHandle, Emitter, Manager, State, WebviewUrl, WebviewWindowBuilder, WindowEvent,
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
    mi.ignore(Ignore::SysexAndActiveSense);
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
        eprintln!("MIDI nicht verfügbar");
        return;
    };
    let mut conns: HashMap<String, MidiInputConnection<()>> = HashMap::new();
    loop {
        let ins = input_names(&scan_in);
        let outs = output_names(&scan_out);
        conns.retain(|n, _| ins.contains(n));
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
            let mut p = st.ports.lock().unwrap();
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
    st.ports.lock().unwrap().clone()
}

#[tauri::command]
fn midi_send(st: State<MidiState>, port: String, data: Vec<u8>) {
    let _ = st.out.lock().unwrap().send((port, data));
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

    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_window_state::Builder::default().build())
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
            selftest::selftest_close_main
        ])
        .setup(|app| {
            let handle = app.handle().clone();
            let opener = app.handle().clone();
            let main = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
                .title("Ripple Live")
                // Clips und Preset-Dateien per Drag-and-drop: Tauri fängt Drops sonst ab, die Web-App sähe sie nie.
                .disable_drag_drop_handler()
                // Bild und Aufnahme laufen weiter, auch wenn das Fenster verdeckt ist (macOS 14+).
                .background_throttling(BackgroundThrottlingPolicy::Disabled)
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

            thread::spawn(move || midi_watch(handle));

            // Bildschirm während des Auftritts wach halten (macOS).
            #[cfg(target_os = "macos")]
            {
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
                    let app = window.app_handle().clone();
                    if RECORDING.swap(false, Ordering::SeqCst) {
                        // Erst die Aufnahme sauber beenden (die Web-App ruft danach app_quit), spätestens nach 6 s schließen.
                        api.prevent_close();
                        let _ = app.emit_to("main", "app-close-req", ());
                        thread::spawn(move || {
                            thread::sleep(Duration::from_secs(6));
                            app.exit(0);
                        });
                    } else {
                        app.exit(0);
                    }
                }
            }
        })
        .run(tauri::generate_context!())
        .expect("Ripple Live konnte nicht gestartet werden");
}
