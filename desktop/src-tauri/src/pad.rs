// Ripple Live – Gamepad (Xbox One und verwandte) über GameController.framework.
// Der WebView meldet Gamepads nur im vordersten Fenster. Beim Auftritt ist aber mal das Bild, mal das Interface vorn:
// Deshalb liest hier das System mit, unabhängig davon, welches Fenster den Fokus hat. Die Web-App bekommt nur Änderungen.

use serde::Serialize;
use tauri::AppHandle;

/// Reihenfolge wie bei der Gamepad-Schnittstelle im Browser: A B X Y LB RB LT RT Ansicht Menü L3 R3 hoch runter links rechts Xbox.
/// Achsen: links x, y, rechts x, y (nach unten positiv).
#[derive(Serialize, Clone, PartialEq, Default, Debug)]
pub struct Pad {
    pub n: String,
    pub b: Vec<f32>,
    pub a: Vec<f32>,
}

/// Der aktuelle Stand; leerer Name = keiner verbunden. `null` heißt: Dieses System liest hier nichts, dann fragt die Web-App selbst.
#[tauri::command]
pub fn gamepad() -> Option<Pad> {
    #[cfg(target_os = "macos")]
    return mac::last();
    #[cfg(not(target_os = "macos"))]
    None
}

/// Suche und Abfrage starten.
pub fn watch(app: AppHandle) {
    #[cfg(target_os = "macos")]
    mac::watch(app);
    #[cfg(not(target_os = "macos"))]
    let _ = app;
}

#[cfg(target_os = "macos")]
pub mod mac {
    use super::Pad;
    use objc2::{
        exception, msg_send,
        rc::{autoreleasepool, Retained},
        runtime::{AnyClass, AnyObject, Bool},
        sel,
    };
    use std::{
        ffi::CStr,
        os::raw::c_char,
        panic::AssertUnwindSafe,
        sync::{
            atomic::{AtomicBool, Ordering},
            Mutex,
        },
        thread,
        time::{Duration, Instant},
    };
    use tauri::{AppHandle, Emitter};

    #[link(name = "GameController", kind = "framework")]
    extern "C" {}

    /// Bedienelemente eines Controllers. GameController erlaubt das Lesen der Werte von jedem Thread aus.
    struct Teile {
        name: String,
        b: Vec<Option<Retained<AnyObject>>>,
        a: Vec<(Option<Retained<AnyObject>>, f32)>,
    }
    unsafe impl Send for Teile {}

    static JETZT: Mutex<Option<Teile>> = Mutex::new(None);
    static STAND: Mutex<Option<Pad>> = Mutex::new(None);
    static SUCHT: AtomicBool = AtomicBool::new(false);

    pub fn last() -> Option<Pad> {
        STAND.lock().unwrap_or_else(|e| e.into_inner()).clone()
    }

    fn klasse() -> Option<&'static AnyClass> {
        AnyClass::get(c"GCController")
    }

    /// Eigenschaft lesen, die es je nach Controller und macOS-Version nicht gibt.
    fn teil(o: &AnyObject, s: objc2::runtime::Sel) -> Option<Retained<AnyObject>> {
        unsafe {
            let da: Bool = msg_send![o, respondsToSelector: s];
            if !da.as_bool() {
                return None;
            }
            msg_send![o, performSelector: s]
        }
    }

    fn name(c: &AnyObject) -> String {
        unsafe {
            let n: Option<Retained<AnyObject>> = msg_send![c, vendorName];
            let Some(n) = n else { return "Gamepad".into() };
            let p: *const c_char = msg_send![&*n, UTF8String];
            if p.is_null() {
                "Gamepad".into()
            } else {
                CStr::from_ptr(p).to_string_lossy().into_owned()
            }
        }
    }

    fn teile(c: &AnyObject) -> Option<Teile> {
        let g = teil(c, sel!(extendedGamepad))?;
        let d = teil(&g, sel!(dpad));
        let l = teil(&g, sel!(leftThumbstick));
        let r = teil(&g, sel!(rightThumbstick));
        let von = |o: &Option<Retained<AnyObject>>, s| o.as_ref().and_then(|o| teil(o, s));
        Some(Teile {
            name: name(c),
            b: vec![
                teil(&g, sel!(buttonA)),
                teil(&g, sel!(buttonB)),
                teil(&g, sel!(buttonX)),
                teil(&g, sel!(buttonY)),
                teil(&g, sel!(leftShoulder)),
                teil(&g, sel!(rightShoulder)),
                teil(&g, sel!(leftTrigger)),
                teil(&g, sel!(rightTrigger)),
                teil(&g, sel!(buttonOptions)),
                teil(&g, sel!(buttonMenu)),
                teil(&g, sel!(leftThumbstickButton)),
                teil(&g, sel!(rightThumbstickButton)),
                von(&d, sel!(up)),
                von(&d, sel!(down)),
                von(&d, sel!(left)),
                von(&d, sel!(right)),
            ],
            a: vec![(von(&l, sel!(xAxis)), 1.0), (von(&l, sel!(yAxis)), -1.0), (von(&r, sel!(xAxis)), 1.0), (von(&r, sel!(yAxis)), -1.0)],
        })
    }

    fn lies(t: &Teile) -> Pad {
        let w = |o: &Option<Retained<AnyObject>>| -> f32 {
            o.as_ref().map_or(0.0, |o| {
                let v: f32 = unsafe { msg_send![&**o, value] };
                if v.is_finite() {
                    (v * 1000.0).round() / 1000.0
                } else {
                    0.0
                }
            })
        };
        Pad { n: t.name.clone(), b: t.b.iter().map(&w).collect(), a: t.a.iter().map(|(o, s)| w(o) * s).collect() }
    }

    /// Auf dem Hauptthread: Welcher Controller ist da? Der erste mit zwei Sticks gilt.
    fn suche() {
        let neu = exception::catch(AssertUnwindSafe(|| unsafe {
            let k = klasse()?;
            let l: Option<Retained<AnyObject>> = msg_send![k, controllers];
            let l = l?;
            let n: usize = msg_send![&*l, count];
            if n == 0 {
                return None;
            }
            // Erst jetzt, mit verbundenem Controller: Davor kann dieser Schalter auf manchen Systemen abstürzen (bekannt aus SDL).
            let an: Bool = msg_send![k, respondsToSelector: sel!(setShouldMonitorBackgroundEvents:)];
            if an.as_bool() {
                let _: () = msg_send![k, setShouldMonitorBackgroundEvents: Bool::YES];
            }
            (0..n).find_map(|i| {
                let c: Option<Retained<AnyObject>> = msg_send![&*l, objectAtIndex: i];
                teile(&*c?)
            })
        }))
        .unwrap_or(None);
        *JETZT.lock().unwrap_or_else(|e| e.into_inner()) = neu;
    }

    pub fn watch(app: AppHandle) {
        if klasse().is_none() {
            return;
        }
        *STAND.lock().unwrap() = Some(Pad::default());
        thread::spawn(move || {
            let mut zuletzt: Option<Instant> = None;
            loop {
                if zuletzt.is_none_or(|t| t.elapsed() > Duration::from_millis(1000)) && !SUCHT.swap(true, Ordering::SeqCst) {
                    zuletzt = Some(Instant::now());
                    let ok = app.run_on_main_thread(|| {
                        autoreleasepool(|_| suche());
                        SUCHT.store(false, Ordering::SeqCst);
                    });
                    if ok.is_err() {
                        return; // die App wird beendet
                    }
                }
                let p = autoreleasepool(|_| {
                    let j = JETZT.lock().unwrap_or_else(|e| e.into_inner());
                    exception::catch(AssertUnwindSafe(|| j.as_ref().map(lies))).unwrap_or(None)
                })
                .unwrap_or_default();
                let da = !p.n.is_empty();
                let neu = {
                    let mut s = STAND.lock().unwrap_or_else(|e| e.into_inner());
                    let n = s.as_ref() != Some(&p);
                    if n {
                        *s = Some(p.clone());
                    }
                    n
                };
                if neu {
                    let _ = app.emit("gamepad", p);
                }
                // Rund 120-mal pro Sekunde, ohne Controller reicht viermal
                thread::sleep(Duration::from_millis(if da { 8 } else { 250 }));
            }
        });
    }

    /// Nur für den Selbsttest: ein nachgebildeter Controller, durch denselben Weg gelesen wie ein echter.
    #[cfg(feature = "selftest")]
    pub fn probe() -> String {
        let r = exception::catch(AssertUnwindSafe(|| unsafe {
            let k = klasse()?;
            let da: Bool = msg_send![k, respondsToSelector: sel!(controllerWithExtendedGamepad)];
            if !da.as_bool() {
                return None;
            }
            let c: Option<Retained<AnyObject>> = msg_send![k, controllerWithExtendedGamepad];
            let c = c?;
            let t = teile(&c)?;
            let setze = |i: usize, x: f32| {
                if let Some(o) = &t.b[i] {
                    let _: () = msg_send![&**o, setValue: x];
                }
            };
            setze(0, 1.0);
            setze(7, 0.5);
            let g = teil(&c, sel!(extendedGamepad))?;
            let s = teil(&g, sel!(rightThumbstick))?;
            let _: () = msg_send![&*s, setValueForXAxis: 0.25f32, yAxis: 0.75f32];
            Some((lies(&t), t.b.iter().filter(|x| x.is_some()).count()))
        }));
        match r {
            Ok(Some((p, n))) => serde_json::json!({ "teile": n, "b": p.b, "a": p.a }).to_string(),
            Ok(None) => "fehlt".into(),
            Err(_) => "ausnahme".into(),
        }
    }
}
