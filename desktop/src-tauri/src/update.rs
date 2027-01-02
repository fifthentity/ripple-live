// Updates: sucht auf GitHub nach einer neueren Version, prüft die Signatur und tauscht die App aus.
// Installiert wird nur auf Klick und nie während einer Show. Bis zum Neustart läuft die alte Version unverändert weiter.
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Mutex,
};

use serde::Serialize;
use tauri::{AppHandle, Emitter, State};
use tauri_plugin_updater::{Update, UpdaterExt};

#[derive(Default)]
pub struct Found(Mutex<Option<Update>>);

#[derive(Serialize)]
pub struct Info {
    version: String,
    notes: String,
}

#[derive(Serialize, Clone)]
struct Progress {
    done: u64,
    total: Option<u64>,
}

static BUSY: AtomicBool = AtomicBool::new(false);
/// Neustart nach einem Update: Merker-Datei liegen lassen, dann stellt die Web-App alles wieder her.
pub static RESTARTING: AtomicBool = AtomicBool::new(false);

// Meldungen mit „!“ am Anfang zeigt die Oberfläche wörtlich an.
pub fn show_running() -> Result<(), String> {
    if super::LIVE.load(Ordering::SeqCst) || super::RECORDING.load(Ordering::SeqCst) {
        return Err("!Im Live-Modus und bei laufender Aufnahme gibt es keine Updates.".into());
    }
    Ok(())
}

/// Aus dem .dmg heraus gestartet oder von macOS an einen Schutzort verschoben: Dort lässt sich nichts austauschen.
fn wrong_place() -> bool {
    std::env::current_exe().is_ok_and(|p| {
        let p = p.to_string_lossy();
        p.starts_with("/Volumes/") || p.contains("/AppTranslocation/")
    })
}

fn updater(app: &AppHandle) -> Result<tauri_plugin_updater::Updater, String> {
    let b = app.updater_builder().timeout(std::time::Duration::from_secs(600));
    // Nur im Selbsttest (CI): eigener Server und eigener Schlüssel.
    #[cfg(feature = "selftest")]
    let b = match (std::env::var("RIPPLE_UPDATE_URL"), std::env::var("RIPPLE_UPDATE_PUBKEY")) {
        (Ok(u), Ok(k)) => b
            .endpoints(vec![u.parse().map_err(|_| "Adresse ungültig")?])
            .map_err(|e| e.to_string())?
            .pubkey(k),
        _ => b,
    };
    b.build().map_err(|e| e.to_string())
}

#[tauri::command]
pub fn app_version(app: AppHandle) -> String {
    app.package_info().version.to_string()
}

#[tauri::command]
pub async fn update_check(app: AppHandle, found: State<'_, Found>) -> Result<Option<Info>, String> {
    show_running()?;
    let u = updater(&app)?.check().await.map_err(|e| e.to_string())?;
    let info = u.as_ref().map(|u| Info {
        version: u.version.clone(),
        notes: u.body.clone().unwrap_or_default().chars().take(300).collect(),
    });
    *found.0.lock().unwrap_or_else(|e| e.into_inner()) = u;
    Ok(info)
}

#[tauri::command]
pub async fn update_install(app: AppHandle, found: State<'_, Found>) -> Result<(), String> {
    show_running()?;
    if wrong_place() {
        return Err("!Bitte zuerst „Ripple Live“ in den Ordner „Programme“ ziehen und von dort starten.".into());
    }
    let u = found.0.lock().unwrap_or_else(|e| e.into_inner()).clone().ok_or("!Erst nach Updates suchen.")?;
    if BUSY.swap(true, Ordering::SeqCst) {
        return Err("!Das Update wird schon geladen.".into());
    }
    let r = fetch_and_swap(&app, u).await;
    BUSY.store(false, Ordering::SeqCst);
    r
}

async fn fetch_and_swap(app: &AppHandle, u: Update) -> Result<(), String> {
    let (mut done, mut told) = (0u64, 0u64);
    // download() prüft am Ende die Signatur; erst danach wird etwas angefasst.
    let bytes = u
        .download(
            |n, total| {
                done += n as u64;
                if done - told > 250_000 || total == Some(done) {
                    told = done;
                    let _ = app.emit_to("main", "update-progress", Progress { done, total });
                }
            },
            || {},
        )
        .await
        .map_err(|e| e.to_string())?;
    // Während des Ladens kann die Show begonnen haben: dann nichts austauschen.
    show_running()?;
    tauri::async_runtime::spawn_blocking(move || u.install(bytes))
        .await
        .map_err(|e| e.to_string())?
        .map_err(|e| e.to_string())
}

#[tauri::command]
pub fn update_restart(app: AppHandle) -> Result<(), String> {
    show_running()?;
    RESTARTING.store(true, Ordering::SeqCst);
    app.request_restart();
    Ok(())
}
