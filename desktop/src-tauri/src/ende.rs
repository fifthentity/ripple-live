// Beenden: nie aus Versehen. Jeder Weg (⌘Q, Menü, roter Knopf, Dock) landet hier, und die Web-App zeigt eine große Warnung.
// Antwortet sie nicht, fragt macOS. Ohne ein klares „Beenden“ läuft das Bild weiter.
use crate::{lock, protokoll::notiz, schirm, LIVE, RECORDING};
use std::{
    sync::atomic::{AtomicBool, AtomicU32, Ordering},
    thread,
    time::Duration,
};
use tauri::{AppHandle, Emitter};
use tauri_plugin_dialog::{DialogExt, MessageDialogButtons, MessageDialogKind};

static FRAGE: AtomicU32 = AtomicU32::new(0);
static GESEHEN: AtomicBool = AtomicBool::new(false);
static OFFEN: AtomicBool = AtomicBool::new(false);

/// Einziger Weg zum Beenden: immer erst fragen, gesperrt gar nicht.
pub fn request_quit(app: &AppHandle) {
    if lock::LOCKED.load(Ordering::SeqCst) {
        return notiz("Beenden versucht, aber gesperrt");
    }
    let nr = FRAGE.fetch_add(1, Ordering::SeqCst) + 1;
    GESEHEN.store(false, Ordering::SeqCst);
    notiz("Beenden angefragt: Warnung wird gezeigt");
    let _ = app.emit_to("main", "quit-ask", ());
    let a = app.clone();
    thread::spawn(move || {
        schirm::frage_vorn(&a);
        thread::sleep(Duration::from_millis(1800));
        if GESEHEN.load(Ordering::SeqCst) || FRAGE.load(Ordering::SeqCst) != nr || OFFEN.swap(true, Ordering::SeqCst) {
            return;
        }
        notiz("Oberfläche antwortet nicht: Nachfrage über macOS");
        let b = a.clone();
        // Der vorgewählte Knopf ist immer „Abbrechen“
        let mac = cfg!(target_os = "macos");
        let knoepfe = if mac { ("Abbrechen", "Beenden") } else { ("Beenden", "Abbrechen") };
        let mut d = a
            .dialog()
            .message("Das Bild geht sofort aus, auch auf dem Beamer.\n\nDie Oberfläche antwortet gerade nicht. Das Bild kann trotzdem noch laufen.")
            .title("RIPPLE LIVE WIRKLICH BEENDEN?")
            .kind(MessageDialogKind::Error)
            .buttons(MessageDialogButtons::OkCancelCustom(knoepfe.0.into(), knoepfe.1.into()));
        // Die Nachfrage steht am Kontrollfenster, nicht auf dem Bild
        if let Some(u) = schirm::ui(&a) {
            d = d.parent(&u);
        }
        d.show(move |erster| {
            OFFEN.store(false, Ordering::SeqCst);
            if erster != mac {
                finish_quit(&b);
            }
        });
    });
}

/// Die Web-App zeigt die Warnung.
#[tauri::command]
pub fn ende_gesehen() {
    GESEHEN.store(true, Ordering::SeqCst);
}

/// „Abbrechen“.
#[tauri::command]
pub fn ende_nein() {
    GESEHEN.store(true, Ordering::SeqCst);
    FRAGE.fetch_add(1, Ordering::SeqCst);
    notiz("Nicht beendet: Es geht weiter");
}

/// „Beenden“ wurde lange genug gehalten.
#[tauri::command(async)]
pub fn ende_ja(app: AppHandle) {
    if !lock::LOCKED.load(Ordering::SeqCst) {
        finish_quit(&app);
    }
}

pub fn finish_quit(app: &AppHandle) {
    notiz(if LIVE.load(Ordering::SeqCst) { "Beendet (mitten im Live-Modus, bestätigt)" } else { "Beendet (bestätigt)" });
    if !RECORDING.swap(false, Ordering::SeqCst) {
        return schluss(app);
    }
    // Erst die Aufnahme sauber beenden (die Web-App ruft danach app_quit), spätestens nach 6 s schließen.
    let _ = app.emit_to("main", "app-close-req", ());
    let app = app.clone();
    thread::spawn(move || {
        thread::sleep(Duration::from_secs(6));
        schluss(&app);
    });
}

/// Beendet die App, nachdem die Web-App eine laufende Aufnahme sauber abgeschlossen hat.
#[tauri::command(async)]
pub fn app_quit(app: AppHandle) {
    schluss(&app);
}

fn schluss(app: &AppHandle) {
    schirm::aufraeumen(app);
    app.exit(0);
}

/// „Beenden“ im Dock und beim Abmelden geht in macOS an allen Knöpfen vorbei. Hier wird es abgefangen.
#[cfg(target_os = "macos")]
pub mod mac {
    use super::*;
    use objc2::{
        class, ffi, msg_send,
        runtime::{AnyClass, AnyObject, Imp, Sel},
        sel,
    };
    use std::sync::OnceLock;

    static APP: OnceLock<AppHandle> = OnceLock::new();

    /// Gehört das Ende zum Abmelden, Neustarten oder Ausschalten des Macs? Dann steht der Grund in der Nachricht ('why?').
    unsafe fn vom_system() -> bool {
        let m: *mut AnyObject = msg_send![class!(NSAppleEventManager), sharedAppleEventManager];
        if m.is_null() {
            return false;
        }
        let e: *mut AnyObject = msg_send![m, currentAppleEvent];
        if e.is_null() {
            return false;
        }
        let w: *mut AnyObject = msg_send![e, attributeDescriptorForKeyword: u32::from_be_bytes(*b"why?")];
        !w.is_null()
    }

    /// 0 = weiterlaufen, 1 = beenden
    unsafe extern "C-unwind" fn soll_enden(_: &AnyObject, _: Sel, _: *mut AnyObject) -> usize {
        let Some(app) = APP.get() else { return 1 };
        if crate::update::RESTARTING.load(Ordering::SeqCst) {
            return 1;
        }
        let show = LIVE.load(Ordering::SeqCst) || lock::LOCKED.load(Ordering::SeqCst);
        if vom_system() && !show {
            notiz("Mac wird abgemeldet oder ausgeschaltet: App endet");
            return 1;
        }
        request_quit(app);
        0
    }

    /// Auf dem Haupt-Thread aufrufen. Meldet, ob der Schutz sitzt.
    pub fn schutz(app: &AppHandle) -> bool {
        let _ = APP.set(app.clone());
        unsafe {
            let a: *mut AnyObject = msg_send![class!(NSApplication), sharedApplication];
            let d: *mut AnyObject = msg_send![a, delegate];
            if d.is_null() {
                return false;
            }
            let c: *const AnyClass = (*d).class();
            let s = sel!(applicationShouldTerminate:);
            let f: unsafe extern "C-unwind" fn(&AnyObject, Sel, *mut AnyObject) -> usize = soll_enden;
            let f: Imp = std::mem::transmute(f);
            if !ffi::class_addMethod(c as *mut AnyClass, s, f, c"Q@:@".as_ptr()).as_bool() {
                return false;
            }
            // NSApplication merkt sich beim Setzen, was sein Helfer kann: also einmal neu setzen
            let _: () = msg_send![a, setDelegate: std::ptr::null_mut::<AnyObject>()];
            let _: () = msg_send![a, setDelegate: d];
            msg_send![d, respondsToSelector: s]
        }
    }
}
