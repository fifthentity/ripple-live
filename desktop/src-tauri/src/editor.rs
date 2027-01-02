//! Controller-Editor: ein eigenes Fenster neben dem Live-Modus. Seinen Inhalt zeichnet die Web-App.
//! Er ist weder Bild noch Kontrollfenster (Name „ed-…“) und liegt nie auf einem Bildschirm, den ein Bild füllt, solange ein anderer frei ist.
use crate::{
    lock::{self, on_main},
    schirm,
};
use std::{
    sync::{
        atomic::{AtomicU32, Ordering},
        Mutex,
    },
    time::{Duration, Instant},
};
use tauri::{AppHandle, WebviewWindow};

pub const VOR: &str = "ed-";
static NR: AtomicU32 = AtomicU32::new(0);
/// Die Web-App öffnet gleich den Editor: Das nächste neue Fenster ist dann kein Kontrollfenster.
static KOMMT: Mutex<Option<Instant>> = Mutex::new(None);
/// Wo er zuletzt lag. Gilt, bis die App endet.
static LAG: Mutex<Option<[f64; 4]>> = Mutex::new(None);

#[tauri::command]
pub fn ed_an(an: bool) {
    *KOMMT.lock().unwrap() = an.then(Instant::now);
}

pub fn kommt() -> bool {
    KOMMT.lock().unwrap().take().is_some_and(|t| t.elapsed() < Duration::from_secs(8))
}

pub fn name() -> String {
    format!("{VOR}{}", NR.fetch_add(1, Ordering::SeqCst))
}

pub fn fenster(app: &AppHandle) -> Option<WebviewWindow> {
    schirm::reihe(app, VOR).pop()
}

/// Über dem Kontrollfenster halten (`an`) oder darunter lassen, solange dort eine Frage offen ist. Nur auf dem Haupt-Thread.
fn halten(app: &AppHandle, an: bool) {
    let (Some(w), u) = (fenster(app), schirm::ui(app)) else { return };
    let u = u.filter(|u| !an || u.is_visible().unwrap_or(false) && !u.is_minimized().unwrap_or(false));
    #[cfg(target_os = "macos")]
    schirm::mac::kind(&w, u.as_ref().filter(|_| an));
    #[cfg(not(target_os = "macos"))]
    let _ = &w;
    if let Some(u) = u.filter(|_| !an) {
        let _ = u.set_focus();
    }
}

/// Das Fenster ist da: auf den Bildschirm des Kontrollfensters legen und darüber halten.
#[tauri::command(async)]
pub fn ed_da(app: AppHandle) {
    let mut l = schirm::reihe(&app, VOR);
    let Some(w) = l.pop() else { return };
    for alt in l {
        let _ = alt.destroy();
    }
    let a = app.clone();
    on_main(&app, move || {
        let lag = *LAG.lock().unwrap();
        schirm::hinlegen(&a, &w, lag);
        halten(&a, true);
        let _ = w.set_focus();
    });
}

#[tauri::command(async)]
pub fn ed_oben(app: AppHandle, an: bool) {
    if lock::LOCKED.load(Ordering::SeqCst) {
        return;
    }
    let a = app.clone();
    on_main(&app, move || halten(&a, an));
}

/// Vom Kontrollfenster trennen, bevor dieses verschwindet: Sonst nähme es den Editor mit.
pub fn loesen(app: &AppHandle) {
    if fenster(app).is_none() {
        return;
    }
    let a = app.clone();
    on_main(app, move || {
        if let Some(w) = fenster(&a) {
            #[cfg(target_os = "macos")]
            schirm::mac::kind(&w, None);
            *LAG.lock().unwrap() = Some(schirm::rahmen(&w));
        }
    });
}

pub fn weg(app: &AppHandle) {
    loesen(app);
    for w in schirm::reihe(app, VOR) {
        let _ = w.destroy();
    }
}

#[tauri::command(async)]
pub fn ed_zu(app: AppHandle) {
    weg(&app);
}

/// Ein Bild hat gerade einen Bildschirm gefüllt: Liegt der Editor dort, zieht er um.
pub fn platz_machen(app: &AppHandle) {
    let a = app.clone();
    if fenster(app).is_some() {
        on_main(app, move || {
            if let Some(w) = fenster(&a) {
                if schirm::verdeckt_bild(&a, &w) {
                    let r = schirm::rahmen(&w);
                    schirm::hinlegen(&a, &w, Some(r));
                }
            }
        });
    }
}
