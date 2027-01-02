//! Laden und Sichern: Die Dialoge des Systems hängen am Kontrollfenster, nie am Bild auf dem Beamer.
//! Das Dialog-Plugin nähme immer das Fenster, aus dem der Aufruf kommt. Das ist hier das Bildfenster.
use crate::schirm;
use serde::Deserialize;
use tauri::AppHandle;
use tauri_plugin_dialog::DialogExt;

#[derive(Deserialize)]
pub struct Filter {
    name: String,
    extensions: Vec<String>,
}

/// Fragt nach einem Ort zum Sichern oder nach Dateien zum Öffnen. Leer = abgebrochen.
#[tauri::command(async)]
pub fn datei_dialog(app: AppHandle, sichern: bool, mehrere: bool, name: Option<String>, filter: Vec<Filter>) -> Result<Vec<String>, String> {
    let w = schirm::bedienung(&app)?;
    let mut d = app.dialog().file();
    if cfg!(any(windows, target_os = "macos")) {
        d = d.set_parent(&w);
    }
    if let Some(n) = name.filter(|n| !n.is_empty()) {
        d = d.set_file_name(n);
    }
    for f in &filter {
        d = d.add_filter(&f.name, &f.extensions.iter().map(String::as_str).collect::<Vec<_>>());
    }
    let l = if sichern {
        d.blocking_save_file().into_iter().collect()
    } else if mehrere {
        d.blocking_pick_files().unwrap_or_default()
    } else {
        d.blocking_pick_file().into_iter().collect()
    };
    Ok(l.into_iter().filter_map(|p| p.simplified().into_path().ok()).map(|p| p.to_string_lossy().into_owned()).collect())
}
