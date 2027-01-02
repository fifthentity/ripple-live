//! Render-Dateien: Was die KI aus einem Video gemacht hat (Tiefe, Bewegung, gemalte Bilder), liegt neben dem Video.
//!
//! „Flug.mp4“ bekommt „Flug.mp4.ripple-render“, so wie Ableton „Kick.wav.asd“ anlegt. Lädt man das Video wieder, in einem
//! anderen Projekt oder auf einem anderen Rechner, ist alles sofort da. Zu welchem Video sie gehört, steht ganz vorn in
//! der Datei (sein Ausweis), nicht im Namen: Eine Datei zu einem anderen Video wird nie verwendet.
//!
//! Geschrieben wird nur diese eine Datei neben einem vorhandenen Video, erst als Zwischendatei, dann in einem Zug.

use std::{
    fs,
    io::Read,
    path::{Path, PathBuf},
};

use serde::Serialize;
use tauri::ipc::{InvokeBody, Request, Response};

use crate::clips::{video, Ausweis};

const ENDUNG: &str = "ripple-render";

#[derive(Serialize, Debug, PartialEq)]
pub struct Fund {
    pfad: String,
    groesse: u64,
}

fn neben(video: &Path) -> Result<PathBuf, String> {
    let name = video.file_name().ok_or("Kein Dateiname")?.to_string_lossy();
    Ok(video.with_file_name(format!("{name}.{ENDUNG}")))
}

fn ist_render(p: &Path) -> bool {
    p.extension().is_some_and(|e| e == ENDUNG)
}

/// Der Ausweis steht unkomprimiert in den ersten Zeilen.
fn gehoert(p: &Path, a: &Ausweis) -> bool {
    let mut b = Vec::new();
    let ok = fs::File::open(p).and_then(|f| f.take(1024).read_to_end(&mut b)).is_ok();
    ok && String::from_utf8_lossy(&b).contains(&a.text())
}

/// Erst unter dem Namen des Videos, dann im selben Ordner: Wurde das Video umbenannt, heißt seine Render-Datei noch wie früher.
fn finde(video: &Path, a: &Ausweis) -> Option<PathBuf> {
    let p = neben(video).ok()?;
    if gehoert(&p, a) {
        return Some(p);
    }
    let l = fs::read_dir(video.parent()?).ok()?.flatten().take(4000).map(|e| e.path());
    l.filter(|p| ist_render(p)).find(|p| gehoert(p, a))
}

#[tauri::command(async)]
pub fn render_finden(pfad: String, ausweis: Ausweis) -> Result<Option<Fund>, String> {
    let Some(p) = finde(&video(&pfad)?, &ausweis) else {
        return Ok(None);
    };
    let groesse = fs::metadata(&p).map_err(|e| e.to_string())?.len();
    Ok(Some(Fund { pfad: p.to_string_lossy().into_owned(), groesse }))
}

#[tauri::command(async)]
pub fn render_lesen(pfad: String, start: u64, len: u64) -> Result<Response, String> {
    let p = PathBuf::from(pfad);
    if !p.is_absolute() || !ist_render(&p) {
        return Err("Das ist keine Render-Datei".into());
    }
    super::lies_stueck(&p, start, len).map(Response::new)
}

/// In Stücken schreiben, wie eine Projektdatei: neu → dazu … → fertig (oder weg).
#[tauri::command]
pub async fn render_teil(request: Request<'_>) -> Result<(), String> {
    let v = video(&super::header(&request, "x-path")?)?;
    let step = super::header(&request, "x-step")?;
    if !v.is_file() {
        return Err("Das Video ist nicht mehr da".into());
    }
    let p = neben(&v)?;
    let bytes: &[u8] = match request.body() {
        InvokeBody::Raw(b) => b,
        _ => &[],
    };
    super::write_part(&p, &super::part_path(&p)?, &step, bytes).map_err(|e| e.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn findet_nur_die_eigene_render_datei() {
        let d = std::env::temp_dir().join(format!("ripple-neben-{}", std::process::id()));
        fs::create_dir_all(&d).unwrap();
        let v = d.join("Flug ü.mp4");
        fs::write(&v, b"video").unwrap();
        let (a, b) = (Ausweis::neu(5, 1, 2), Ausweis::neu(5, 1, 3));
        assert_eq!(finde(&v, &a), None);
        let r = neben(&v).unwrap();
        assert!(r.to_string_lossy().ends_with("Flug ü.mp4.ripple-render"));
        fs::write(&r, format!("PK..{{\"video\":{}}}", a.text())).unwrap();
        assert_eq!(finde(&v, &a), Some(r.clone()));
        // gleicher Name, aber ein anderes Video
        assert_eq!(finde(&v, &b), None);
        // umbenannt: wird im Ordner noch gefunden
        let w = d.join("Nacht.mp4");
        fs::rename(&v, &w).unwrap();
        assert_eq!(finde(&w, &a), Some(r));
        // geschrieben wird nur neben ein Video
        assert!(video("/tmp/x.ripple").is_err());
        fs::remove_dir_all(&d).unwrap();
    }

    #[test]
    fn ausweis_wie_in_der_web_app() {
        assert_eq!(Ausweis::neu(7, 8, 9).text(), r#"{"groesse":7,"kopf":8,"ende":9}"#);
    }
}
