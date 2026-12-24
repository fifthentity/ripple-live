// Selbsttest (nur mit --features selftest, läuft in der CI auf einem echten Mac).
// Ergebnisse landen in $RIPPLE_SELFTEST_DIR.
use std::{fs, path::PathBuf, thread, time::Duration};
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
