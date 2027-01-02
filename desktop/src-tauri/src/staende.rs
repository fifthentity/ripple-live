//! Frühere Stände: Alle 5 Minuten legt die App eine Kopie des Projekts ab, ohne das Projekt selbst anzufassen.
//!
//! Neben „Show.ripple“ entsteht der Ordner „Show Sicherungen“ mit „Show 2026-12-31 23-55.ripple“ und so weiter. Es bleiben
//! die letzten zehn. Ein Projekt, das noch nie gesichert wurde oder dessen Ordner gerade nicht erreichbar ist, bekommt
//! seine Kopien im Ordner der App.
//!
//! Gelöscht wird nur, was genau so heißt, wie diese Datei hier Kopien benennt. Alles andere im Ordner bleibt unberührt.

use std::{
    fs,
    path::{Path, PathBuf},
    time::UNIX_EPOCH,
};

use serde::Serialize;
use tauri::{
    ipc::{InvokeBody, Request},
    AppHandle, Manager,
};

const ORDNER: &str = "Sicherungen";
const HALTEN: usize = 10;
const OHNE: &str = "Ohne Namen";

#[derive(Serialize, Debug, PartialEq)]
pub struct Stand {
    pfad: String,
    name: String,
    /// „2026-12-31 23-55“, Ortszeit
    zeit: String,
    geaendert: u64,
    groesse: u64,
    /// Das Projekt, zu dem die Kopie gehört, falls es daneben liegt
    projekt: Option<String>,
}

/// Name des Projekts ohne Endung. Nur .ripple zählt als Projekt.
fn stamm(projekt: &str) -> Option<(PathBuf, String)> {
    let p = PathBuf::from(projekt);
    let ripple = p.extension().is_some_and(|e| e.eq_ignore_ascii_case("ripple"));
    let s = p.file_stem()?.to_string_lossy().into_owned();
    (ripple && p.is_absolute() && !s.is_empty()).then_some((p, s))
}

fn neben(projekt: &str) -> Option<(PathBuf, String)> {
    let (p, s) = stamm(projekt)?;
    Some((p.parent()?.join(format!("{s} {ORDNER}")), s))
}

fn app_ordner(app: &AppHandle) -> Result<PathBuf, String> {
    app.path().app_data_dir().map(|d| d.join(ORDNER)).map_err(|e| e.to_string())
}

/// Genau „JJJJ-MM-TT HH-MM“
fn ist_zeit(z: &str) -> bool {
    z.len() == 16 && z.bytes().enumerate().all(|(i, b)| match i {
        4 | 7 | 13 => b == b'-',
        10 => b == b' ',
        _ => b.is_ascii_digit(),
    })
}

/// Zeit aus „<Stamm> <Zeit>.ripple“, sonst nichts
fn zeit_aus<'a>(datei: &'a str, stamm: &str) -> Option<&'a str> {
    datei.strip_prefix(stamm)?.strip_prefix(' ')?.strip_suffix(".ripple").filter(|z| ist_zeit(z))
}

/// Alle Kopien eines Projekts in einem Ordner, die neueste zuerst
fn kopien(ordner: &Path, stamm: &str) -> Vec<(String, PathBuf)> {
    let Ok(l) = fs::read_dir(ordner) else { return Vec::new() };
    let mut v: Vec<_> = l
        .flatten()
        .filter(|e| e.file_type().is_ok_and(|t| t.is_file()))
        .filter_map(|e| Some((zeit_aus(&e.file_name().to_string_lossy(), stamm)?.to_string(), e.path())))
        .collect();
    v.sort_by(|a, b| b.0.cmp(&a.0));
    v
}

/// Nur die letzten zehn bleiben. Halbfertige Reste eines Absturzes verschwinden mit.
fn aufraeumen(ordner: &Path, stamm: &str) {
    for (_, p) in kopien(ordner, stamm).into_iter().skip(HALTEN) {
        let _ = fs::remove_file(p);
    }
    let Ok(l) = fs::read_dir(ordner) else { return };
    for e in l.flatten() {
        let n = e.file_name().to_string_lossy().into_owned();
        if n.strip_prefix('.').and_then(|n| n.strip_suffix(".teil")).is_some_and(|n| zeit_aus(n, stamm).is_some()) {
            let _ = fs::remove_file(e.path());
        }
    }
}

fn schreibe(ordner: &Path, stamm: &str, zeit: &str, step: &str, bytes: &[u8]) -> Result<PathBuf, String> {
    if !ist_zeit(zeit) {
        return Err("Keine Zeit".into());
    }
    let p = ordner.join(format!("{stamm} {zeit}.ripple"));
    let t = crate::part_path(&p)?;
    if step == "neu" && !ordner.is_dir() {
        // Nur dieser eine Ordner entsteht. Fehlt schon der Ordner darüber, ist das Laufwerk weg
        fs::create_dir(ordner).map_err(|e| e.to_string())?;
    }
    crate::write_part(&p, &t, step, bytes).map_err(|e| e.to_string())?;
    if step == "fertig" {
        aufraeumen(ordner, stamm);
    }
    Ok(p)
}

/// Schreibt eine Kopie in Stücken: neu → dazu … → fertig (oder weg). Antwort: ihr Ort
#[tauri::command]
pub async fn stand_teil(app: AppHandle, request: Request<'_>) -> Result<String, String> {
    let (projekt, zeit, step) = (crate::header(&request, "x-projekt")?, crate::header(&request, "x-zeit")?, crate::header(&request, "x-step")?);
    let bytes: &[u8] = match request.body() {
        InvokeBody::Raw(b) => b,
        _ => &[],
    };
    let daneben = crate::header(&request, "x-ort")? == "neben";
    let (ordner, s) = match neben(&projekt) {
        Some(q) if daneben => q,
        q => {
            let o = app_ordner(&app)?;
            fs::create_dir_all(&o).map_err(|e| e.to_string())?;
            (o, q.map_or(OHNE.to_string(), |q| q.1))
        }
    };
    schreibe(&ordner, &s, &zeit, &step, bytes).map(|p| p.to_string_lossy().into_owned())
}

/// Darf die App neben dem Projekt schreiben? Fragt macOS dabei nach dem Zugriff auf den Ordner, dann jetzt und nicht mitten in der Show.
#[tauri::command(async)]
pub fn stand_frei(projekt: String) -> bool {
    let Some((o, _)) = neben(&projekt) else { return false };
    let Some(d) = o.parent() else { return false };
    if fs::read_dir(d).is_err() {
        return false;
    }
    let probe = d.join(format!(".ripple-live-{}.probe", std::process::id()));
    let ok = fs::write(&probe, b"").is_ok();
    let _ = fs::remove_file(&probe);
    ok
}

/// Alle Kopien zu diesem Projekt, dazu die aus der Zeit, bevor es einen Namen hatte. Die neueste zuerst.
#[tauri::command(async)]
pub fn staende(app: AppHandle, projekt: String) -> Vec<Stand> {
    let n = neben(&projekt);
    let da = stamm(&projekt).map(|q| q.0).filter(|p| p.is_file()).map(|p| p.to_string_lossy().into_owned());
    let mut v = Vec::new();
    let mut dazu = |o: &Path, s: &str, projekt: Option<String>| {
        for (zeit, p) in kopien(o, s) {
            let Ok(m) = fs::metadata(&p) else { continue };
            let geaendert = m.modified().ok().and_then(|t| t.duration_since(UNIX_EPOCH).ok()).map_or(0, |d| d.as_millis() as u64);
            v.push(Stand { pfad: p.to_string_lossy().into_owned(), name: s.to_string(), zeit, geaendert, groesse: m.len(), projekt: projekt.clone() });
        }
    };
    if let Some((o, s)) = &n {
        dazu(o, s, da.clone());
    }
    if let Ok(o) = app_ordner(&app) {
        if let Some((_, s)) = &n {
            dazu(&o, s, da);
        }
        dazu(&o, OHNE, None);
    }
    v.sort_by(|a, b| b.zeit.cmp(&a.zeit));
    v
}

/// Eine Kopie, die im Finder doppelt angeklickt wurde: Zu welchem Projekt gehört sie?
#[tauri::command(async)]
pub fn stand_projekt(pfad: String) -> Option<String> {
    let p = PathBuf::from(pfad);
    let o = p.parent()?;
    let s = o.file_name()?.to_string_lossy().strip_suffix(ORDNER)?.strip_suffix(' ')?.to_string();
    zeit_aus(&p.file_name()?.to_string_lossy(), &s)?;
    let q = o.parent()?.join(format!("{s}.ripple"));
    q.is_file().then(|| q.to_string_lossy().into_owned())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn nur_die_letzten_zehn_und_nichts_fremdes() {
        let d = std::env::temp_dir().join(format!("ripple-staende-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        let pr = d.join("Show.ripple");
        fs::write(&pr, b"original").unwrap();
        let (o, s) = neben(&pr.to_string_lossy()).unwrap();
        assert_eq!(o, d.join("Show Sicherungen"));
        for i in 0..14 {
            let z = format!("2026-12-31 23-{i:02}");
            let p = schreibe(&o, &s, &z, "neu", &[]).unwrap();
            assert!(!p.exists());
            schreibe(&o, &s, &z, "dazu", b"abc").unwrap();
            schreibe(&o, &s, &z, "fertig", &[]).unwrap();
            assert_eq!(fs::read(&p).unwrap(), b"abc");
            if i == 0 {
                for n in ["Show.ripple", "Show 2026.ripple", "Show 2 2020-01-01 00-00.ripple", "Notiz.txt", "Show 2020-01-01 00-00.txt"] {
                    fs::write(o.join(n), b"fremd").unwrap();
                }
                fs::write(o.join(".Show 2020-01-01 00-00.ripple.teil"), b"rest").unwrap();
            }
        }
        let k = kopien(&o, &s);
        assert_eq!(k.len(), HALTEN);
        assert_eq!(k[0].0, "2026-12-31 23-13");
        assert_eq!(k[9].0, "2026-12-31 23-04");
        for n in ["Show.ripple", "Show 2026.ripple", "Show 2 2020-01-01 00-00.ripple", "Notiz.txt", "Show 2020-01-01 00-00.txt"] {
            assert!(o.join(n).exists(), "{n} ist weg");
        }
        assert!(!o.join(".Show 2020-01-01 00-00.ripple.teil").exists());
        assert_eq!(fs::read(&pr).unwrap(), b"original");
        assert_eq!(stand_projekt(k[0].1.to_string_lossy().into_owned()), Some(pr.to_string_lossy().into_owned()));
        assert_eq!(stand_projekt(pr.to_string_lossy().into_owned()), None);
        assert!(stand_frei(pr.to_string_lossy().into_owned()));
        assert!(!stand_frei(d.join("gibt es nicht/Show.ripple").to_string_lossy().into_owned()));
        fs::remove_dir_all(&d).unwrap();
    }

    #[test]
    fn namen_und_zeiten() {
        assert!(ist_zeit("2026-12-31 23-59") && !ist_zeit("2026-12-31 23:59") && !ist_zeit("../../../../etc/x") && !ist_zeit(""));
        assert!(neben("Show.ripple").is_none() && neben("/a/Show.txt").is_none() && neben("").is_none());
        let d = std::env::temp_dir();
        assert!(schreibe(&d, "x", "../../boese", "neu", &[]).is_err());
        assert!(schreibe(&d.join("fehlt-ganz/drin"), "x", "2026-12-31 23-59", "neu", &[]).is_err());
    }
}
