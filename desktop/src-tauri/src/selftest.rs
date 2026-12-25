// Selbsttest (nur mit --features selftest, läuft in der CI auf einem echten Mac).
// Ergebnisse landen in $RIPPLE_SELFTEST_DIR.
use std::{fs, path::PathBuf, sync::atomic::Ordering, thread, time::Duration};
use tauri::{ipc::{InvokeBody, Request}, AppHandle, Manager};

fn dir() -> PathBuf {
    let d = PathBuf::from(std::env::var("RIPPLE_SELFTEST_DIR").unwrap_or_else(|_| "/tmp/ripple-selftest".into()));
    let _ = fs::create_dir_all(&d);
    d
}

#[tauri::command]
pub async fn selftest_save(request: Request<'_>) -> Result<(), String> {
    let name = request.headers().get("x-name").and_then(|v| v.to_str().ok()).ok_or("Name fehlt")?.to_string();
    let InvokeBody::Raw(b) = request.body() else { return Err("Keine Daten".into()) };
    fs::write(dir().join(name), b).map_err(|e| e.to_string())
}

/// Stand einer noch laufenden Aufnahme kopieren = das, was nach einem Absturz übrig wäre.
#[tauri::command(async)]
pub fn selftest_partial(app: AppHandle, name: String) -> Result<(), String> {
    fs::copy(super::rec_path(&app, &name)?, dir().join("absturz.mp4")).map(|_| ()).map_err(|e| e.to_string())
}

/// Virtuelles MIDI-Gerät anstecken, einen Regler schicken, wieder abziehen.
#[tauri::command(async)]
pub fn selftest_midi() -> Result<(), String> {
    #[cfg(unix)]
    {
        use midir::os::unix::VirtualOutput;
        let mut c = midir::MidiOutput::new("Selbsttest")
            .map_err(|e| e.to_string())?
            .create_virtual("Selbsttest-Controller")
            .map_err(|e| e.to_string())?;
        thread::sleep(Duration::from_secs(4));
        for v in [10u8, 64, 127] {
            c.send(&[0xB0, 21, v]).map_err(|e| e.to_string())?;
            thread::sleep(Duration::from_millis(50));
        }
        thread::sleep(Duration::from_secs(1));
    }
    Ok(())
}

#[tauri::command]
pub fn selftest_windows(app: AppHandle) -> Vec<String> {
    app.webview_windows().keys().cloned().collect()
}

/// Wie ein Klick auf den roten Schließen-Knopf.
#[tauri::command]
pub fn selftest_close_ui(app: AppHandle) {
    for (l, w) in app.webview_windows() {
        if l.starts_with("ui-") {
            let _ = w.close();
        }
    }
}

/// Kontrollfenster genau über das Hauptfenster legen (Prüfung: läuft das Bild verdeckt weiter?).
#[tauri::command]
pub fn selftest_cover(app: AppHandle) -> bool {
    let ws = app.webview_windows();
    let (Some(m), Some((_, u))) = (ws.get("main"), ws.iter().find(|(l, _)| l.starts_with("ui-"))) else { return false };
    let (Ok(p), Ok(z)) = (m.outer_position(), m.outer_size()) else { return false };
    u.set_position(tauri::PhysicalPosition::new(p.x - 6, p.y - 6)).is_ok()
        && u.set_size(tauri::PhysicalSize::new(z.width + 24, z.height + 40)).is_ok()
        && u.set_focus().is_ok()
}

#[tauri::command]
pub fn selftest_close_main(app: AppHandle) {
    if let Some(w) = app.get_webview_window("main") {
        let _ = w.close();
    }
}

/// Den Web-Prozess hart beenden – so sieht ein Absturz mitten in der Show aus.
#[tauri::command(async)]
pub fn selftest_kill_web() {
    let _ = std::process::Command::new("pkill").args(["-9", "-f", "com.apple.WebKit.WebContent"]).status();
}

/// Welcher Durchlauf? Leer = großer Selbsttest, „update“ = Update-Probe.
#[tauri::command]
pub fn selftest_mode() -> String {
    std::env::var("RIPPLE_SELFTEST_MODE").unwrap_or_default()
}

/// Liegt in der gerade laufenden App die Marke der „neuen“ Version?
#[tauri::command]
pub fn selftest_marke(app: AppHandle) -> bool {
    app.path().resource_dir().is_ok_and(|d| d.join("neu.txt").exists())
}

/// ⌘Q, „Beenden“ im Menü und im Dock.
#[tauri::command]
pub fn selftest_quit(app: AppHandle) {
    super::request_quit(&app);
}

/// Was macOS selbst über die Sperre sagt: Dock, Menü und Programmwechsel, Fenster, Mauszeiger.
#[tauri::command]
pub async fn selftest_lock(app: AppHandle) -> serde_json::Value {
    let windows: Vec<_> = app
        .webview_windows()
        .iter()
        .map(|(l, w)| {
            let (z, p) = (w.outer_size().unwrap_or_default(), w.outer_position().unwrap_or_default());
            serde_json::json!({ "name": l, "groesse": [z.width, z.height], "lage": [p.x, p.y], "vollbild": w.is_fullscreen().unwrap_or(false), "vorne": w.is_focused().unwrap_or(false) })
        })
        .collect();
    let screen = app.get_webview_window("main").and_then(|w| w.current_monitor().ok().flatten()).map(|m| [m.size().width, m.size().height]);
    #[cfg(target_os = "macos")]
    let system = super::lock::on_main(&app, || {
        let o = super::lock::mac::options();
        serde_json::json!({ "schalter": o, "alles": o & super::lock::mac::CLOSED == super::lock::mac::CLOSED, "zeiger_weg": super::lock::mac::HIDDEN.load(Ordering::SeqCst), "zeiger_sichtbar": mac::visible(), "maus": mac::mouse() })
    });
    #[cfg(not(target_os = "macos"))]
    let system: Option<serde_json::Value> = None;
    serde_json::json!({ "zu": super::lock::LOCKED.load(Ordering::SeqCst), "fenster": windows, "bildschirm": screen, "system": system })
}

/// Liest der Weg über GameController richtig? Geprüft mit einem nachgebildeten Controller.
#[tauri::command]
pub async fn selftest_pad(app: AppHandle) -> String {
    #[cfg(target_os = "macos")]
    return super::lock::on_main(&app, super::pad::mac::probe).unwrap_or_else(|| "keine Antwort".into());
    #[cfg(not(target_os = "macos"))]
    {
        let _ = app;
        "nur Mac".into()
    }
}

/// Mauszeiger auf eine Stelle eines Fensters setzen (0–1, von oben links).
#[tauri::command]
pub async fn selftest_mouse(app: AppHandle, label: String, x: f64, y: f64) -> bool {
    let ws = app.webview_windows();
    let Some((_, w)) = ws.iter().find(|(l, _)| l.starts_with(&label)) else { return false };
    let (Ok(p), Ok(z), Ok(f)) = (w.outer_position(), w.outer_size(), w.scale_factor()) else { return false };
    let (x, y) = ((p.x as f64 + z.width as f64 * x) / f, (p.y as f64 + z.height as f64 * y) / f);
    #[cfg(target_os = "macos")]
    return mac::warp(x, y);
    #[cfg(not(target_os = "macos"))]
    {
        let _ = (x, y);
        false
    }
}

/// Nachgebautes Launchpad Mini MK3: hört zu, was die App schickt, drückt eine Taste und zieht sich wieder ab.
#[tauri::command(async)]
pub fn selftest_launchpad(pad: u8) -> Result<Vec<Vec<u8>>, String> {
    #[cfg(unix)]
    {
        use midir::os::unix::{VirtualInput, VirtualOutput};
        use std::sync::{Arc, Mutex};
        let got = Arc::new(Mutex::new(Vec::new()));
        let g = got.clone();
        let mut mi = midir::MidiInput::new("Selbsttest").map_err(|e| e.to_string())?;
        mi.ignore(midir::Ignore::None);
        let _hears = mi.create_virtual("Selbsttest LPMiniMK3 MIDI In", move |_, m, _| g.lock().unwrap().push(m.to_vec()), ()).map_err(|e| e.to_string())?;
        let mut out = midir::MidiOutput::new("Selbsttest")
            .map_err(|e| e.to_string())?
            .create_virtual("Selbsttest LPMiniMK3 MIDI Out")
            .map_err(|e| e.to_string())?;
        thread::sleep(Duration::from_secs(6));
        for v in [127u8, 0] {
            out.send(&[0x90, pad, v]).map_err(|e| e.to_string())?;
            thread::sleep(Duration::from_millis(120));
        }
        thread::sleep(Duration::from_secs(3));
        let l = got.lock().unwrap().clone();
        Ok(l)
    }
    #[cfg(not(unix))]
    {
        let _ = pad;
        Ok(Vec::new())
    }
}

#[cfg(target_os = "macos")]
mod mac {
    use objc2::{
        class,
        encode::{Encode, Encoding},
        msg_send,
    };

    #[repr(C)]
    #[derive(Clone, Copy)]
    struct Point {
        x: f64,
        y: f64,
    }
    unsafe impl Encode for Point {
        const ENCODING: Encoding = Encoding::Struct("CGPoint", &[f64::ENCODING, f64::ENCODING]);
    }

    pub fn mouse() -> [f64; 2] {
        let p: Point = unsafe { msg_send![class!(NSEvent), mouseLocation] };
        [p.x, p.y]
    }

    pub fn warp(x: f64, y: f64) -> bool {
        unsafe {
            let f = libc::dlsym(libc::RTLD_DEFAULT, c"CGWarpMouseCursorPosition".as_ptr());
            if f.is_null() {
                return false;
            }
            let f: extern "C" fn(Point) -> i32 = std::mem::transmute(f);
            f(Point { x, y }) == 0
        }
    }

    /// Zeigt macOS den Mauszeiger gerade an? (-1 = lässt sich hier nicht fragen)
    pub fn visible() -> i32 {
        unsafe {
            let f = libc::dlsym(libc::RTLD_DEFAULT, c"CGCursorIsVisible".as_ptr());
            if f.is_null() {
                return -1;
            }
            let f: extern "C" fn() -> i32 = std::mem::transmute(f);
            f()
        }
    }
}
