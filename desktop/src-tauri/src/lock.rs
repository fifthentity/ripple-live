// Sperre: Die Oberfläche ist zu, das Bild läuft weiter – für den Laptop, der allein im Club steht.
// Geöffnet wird mit dem Code der Web-App, mit Touch ID oder mit dem Mac-Passwort. Die letzten beiden fragt macOS
// selbst ab; Ripple Live erfährt nur „ja“ oder „nein“, nie einen Fingerabdruck oder ein Passwort.
use serde::Serialize;
use std::{
    fs,
    path::PathBuf,
    sync::{
        atomic::{AtomicBool, AtomicU32, Ordering},
        mpsc, Mutex,
    },
    thread,
    time::{Duration, Instant, SystemTime, UNIX_EPOCH},
};
use tauri::{AppHandle, Manager};
use tauri_plugin_window_state::AppHandleExt;

use crate::{lage_merken, protokoll::notiz, schirm};

/// Gesperrt: Beenden, Fenster schließen, Dock, Menü und Programmwechsel sind aus.
pub static LOCKED: AtomicBool = AtomicBool::new(false);
/// 0 = Mauszeiger normal, 1 = über dem Ausgabebild unsichtbar, 2 = überall unsichtbar.
static POINTER: AtomicU32 = AtomicU32::new(0);
/// Letztes Lebenszeichen der Web-App (nur gesperrt von Bedeutung).
static PULSE: Mutex<Option<Instant>> = Mutex::new(None);
/// Fenster, die erst die Sperre bildschirmfüllend gemacht hat.
static COVERED: Mutex<Vec<String>> = Mutex::new(Vec::new());

pub fn on_main<T: Send + 'static>(app: &AppHandle, f: impl FnOnce() -> T + Send + 'static) -> Option<T> {
    let (tx, rx) = mpsc::channel();
    app.run_on_main_thread(move || {
        let _ = tx.send(f());
    })
    .ok()?;
    rx.recv_timeout(Duration::from_secs(3)).ok()
}

// ---------- Sperren und entsperren ----------

#[derive(Serialize, Clone, Copy, Default)]
pub struct Screens {
    anzahl: usize,
    vollbild: bool,
}

#[tauri::command]
pub async fn screens(app: AppHandle) -> Screens {
    let Some(w) = app.get_webview_window("main") else { return Screens::default() };
    Screens { anzahl: w.available_monitors().map_or(1, |m| m.len()), vollbild: schirm::voll() || w.is_fullscreen().unwrap_or(false) }
}

#[tauri::command]
pub async fn set_locked(app: AppHandle, on: bool) {
    *PULSE.lock().unwrap() = Some(Instant::now());
    // Auch ein zweites „Sperren“ zählt: Nach einem Absturz der Web-App gibt es ein neues Interface-Fenster, das noch abgedeckt werden muss.
    let was = LOCKED.swap(on, Ordering::SeqCst);
    if !on && !was {
        return;
    }
    if on != was {
        notiz(if on { "Gesperrt" } else { "Entsperrt" });
    }
    show_mark(&app);
    if on {
        super::editor::weg(&app); // gesperrt gibt es keine Bedienung
    }
    let mut ws: Vec<_> = app.webview_windows().into_iter().filter(|(l, _)| !l.starts_with(super::editor::VOR)).collect();
    ws.sort_by_key(|(l, _)| if l.starts_with("ui-") { 2 } else { (l != "main") as u8 }); // erst die Bilder, dann das Interface: Es liegt oben und bekommt die Tasten
    if on {
        // Nach einem Absturz kommen die Fenster genau hier wieder.
        let a = app.clone();
        if !was {
            on_main(&app, move || a.save_window_state(lage_merken()).is_ok());
        }
        #[cfg(target_os = "macos")]
        on_main(&app, mac::remember);
        schirm::trennen(&app);
        for (l, w) in &ws {
            // Füllt das Bild seinen Bildschirm schon, bleibt es nach dem Entsperren so
            let known = COVERED.lock().unwrap().contains(l) || schirm::fuellt(l);
            if !known && !w.is_fullscreen().unwrap_or(false) && w.set_simple_fullscreen(true).is_ok() {
                COVERED.lock().unwrap().push(l.clone());
            }
        }
        if let Some((_, w)) = ws.last() {
            let _ = w.set_focus();
        }
        #[cfg(target_os = "macos")]
        {
            on_main(&app, || mac::kiosk(true));
            let _ = super::build_menu(&app, true);
        }
    } else {
        let c: Vec<_> = COVERED.lock().unwrap().drain(..).collect();
        for l in c.iter().rev() {
            if let Some(w) = app.get_webview_window(l) {
                let _ = w.set_simple_fullscreen(false);
            }
        }
        #[cfg(target_os = "macos")]
        {
            on_main(&app, || mac::kiosk(false));
            let _ = super::build_menu(&app, false);
        }
    }
}

/// Die Seite lädt gerade neu: Bis zum ersten Lebenszeichen wird nicht gezählt.
pub fn ruhe() {
    *PULSE.lock().unwrap() = LOCKED.load(Ordering::SeqCst).then(Instant::now);
}

/// Lebenszeichen der Web-App.
#[tauri::command]
pub fn pulse() {
    *PULSE.lock().unwrap() = Some(Instant::now());
}

#[tauri::command]
pub fn pointer(mode: u32) {
    POINTER.store(mode, Ordering::SeqCst);
}

/// Wie lange die gesperrte Web-App schweigen darf, bevor sie neu geladen wird.
fn patience() -> Duration {
    let s = std::env::var("RIPPLE_GEDULD").ok().and_then(|s| s.parse().ok());
    Duration::from_secs(if cfg!(feature = "selftest") { s.unwrap_or(30) } else { 30 })
}

/// Läuft im Hintergrund mit: hält die Sperre fest, versteckt den Zeiger und holt eine hängende Web-App zurück.
pub fn watch(app: AppHandle) {
    let a = app.clone();
    thread::spawn(move || loop {
        thread::sleep(Duration::from_secs(2));
        let zu = LOCKED.load(Ordering::SeqCst);
        #[cfg(target_os = "macos")]
        if zu {
            on_main(&a, || LOCKED.load(Ordering::SeqCst).then(|| mac::kiosk(true)));
        }
        let still = PULSE.lock().unwrap().is_some_and(|t| t.elapsed() > patience());
        // Hängt nicht der Web-Teil, sondern die ganze App (Dialog, macOS beschäftigt), hilft ein Neustart des Web-Teils nicht
        if still && on_main(&a, || ()).is_some() {
            *PULSE.lock().unwrap() = zu.then(Instant::now);
            notiz("Kein Lebenszeichen vom Web-Teil: Er wird neu gestartet");
            restart_web(&a);
        }
    });
    #[cfg(target_os = "macos")]
    thread::spawn(move || loop {
        let m = POINTER.load(Ordering::SeqCst);
        if m == 0 && !mac::HIDDEN.load(Ordering::SeqCst) {
            thread::sleep(Duration::from_millis(250));
            continue;
        }
        thread::sleep(Duration::from_millis(50));
        let b = app.clone();
        on_main(&app, move || mac::pointer_tick(&b, m));
    });
    #[cfg(not(target_os = "macos"))]
    let _ = app;
}

/// Eine hängende Seite lässt sich nicht einfach neu laden. Ihren Prozess beenden – den Rest erledigt derselbe Weg wie nach einem Absturz.
fn restart_web(app: &AppHandle) {
    #[cfg(target_os = "macos")]
    {
        let a = app.clone();
        if on_main(app, move || mac::end_web(&a)) == Some(true) {
            return;
        }
    }
    if let Some(w) = app.get_webview_window("main") {
        let _ = w.reload();
    }
}

// ---------- Nach einem Absturz von selbst wieder da ----------

fn file(app: &AppHandle, name: &str) -> Option<PathBuf> {
    let d = app.path().app_data_dir().ok()?;
    fs::create_dir_all(&d).ok()?;
    Some(d.join(name))
}

fn now() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs())
}

/// Zeitpunkte der letzten Abstürze; älter als zehn Minuten zählt nicht mehr.
fn recent(text: &str, now: u64) -> Vec<u64> {
    text.lines().filter_map(|l| l.trim().parse().ok()).filter(|t| now.saturating_sub(*t) < 600).collect()
}

static TIRED: AtomicBool = AtomicBool::new(false);

/// Beim Start: War das ein Absturz, wird er gezählt. Nach dem dritten in zehn Minuten öffnet sich die App nicht mehr von selbst.
pub fn started(app: &AppHandle, crashed: bool) {
    if let Some(f) = file(app, "show") {
        let _ = fs::remove_file(f);
    }
    if !crashed {
        return;
    }
    if let Some(f) = file(app, "abstuerze") {
        let mut l = recent(&fs::read_to_string(&f).unwrap_or_default(), now());
        l.push(now());
        TIRED.store(l.len() >= 3, Ordering::SeqCst);
        let _ = fs::write(f, l.iter().map(|t| t.to_string()).collect::<Vec<_>>().join("\n"));
    }
}

/// Merker „es läuft eine Show“: Live-Modus oder Sperre. Nur solange er da ist, öffnet der Helfer die App nach einem Absturz wieder.
pub fn show_mark(app: &AppHandle) {
    let Some(f) = file(app, "show") else { return };
    if !(super::LIVE.load(Ordering::SeqCst) || LOCKED.load(Ordering::SeqCst)) {
        let _ = fs::remove_file(f);
        return;
    }
    let _ = fs::write(&f, b"1");
    #[cfg(target_os = "macos")]
    if !TIRED.load(Ordering::SeqCst) {
        guard(&f);
    }
}

pub fn ended(app: &AppHandle) {
    if let Some(f) = file(app, "show") {
        let _ = fs::remove_file(f);
    }
}

/// Kleiner Helfer außerhalb der App: wartet, bis sie weg ist, und öffnet sie wieder, falls dann noch eine Show lief.
#[cfg(target_os = "macos")]
fn guard(show: &std::path::Path) {
    static ON: AtomicBool = AtomicBool::new(false);
    // Im großen Selbsttest wäre er im Weg; geprüft wird er dort in einem eigenen Durchlauf.
    let off = cfg!(feature = "selftest") && !std::env::var("RIPPLE_SELFTEST_MODE").is_ok_and(|m| m.starts_with("helfer"));
    if off || ON.swap(true, Ordering::SeqCst) {
        return;
    }
    let Ok(exe) = std::env::current_exe() else { return };
    // …/Ripple Live.app/Contents/MacOS/ripple-live → …/Ripple Live.app
    let Some(bundle) = exe.ancestors().nth(3).filter(|p| p.extension().is_some_and(|e| e == "app")) else { return };
    let _ = std::process::Command::new("/bin/sh")
        .args(["-c", r#"while kill -0 "$1" 2>/dev/null; do sleep 2; done; sleep 1; [ -f "$2" ] && open "$3""#, "sh"])
        .arg(std::process::id().to_string())
        .arg(show)
        .arg(bundle)
        .spawn();
}

// ---------- Touch ID, Mac-Passwort, Netzteil ----------

/// Was dieser Mac kann: Finger auf dem Sensor, Passwort des angemeldeten Benutzers.
#[derive(Serialize, Clone, Copy, Default)]
pub struct BioInfo {
    touch: bool,
    pass: bool,
}

#[tauri::command]
pub async fn bio_info() -> BioInfo {
    #[cfg(target_os = "macos")]
    return BioInfo { touch: mac::bio_can(1), pass: mac::bio_can(2) };
    #[cfg(not(target_os = "macos"))]
    BioInfo::default()
}

/// Lässt macOS fragen: `kind` 1 = Touch ID, 2 = Touch ID oder Mac-Passwort. Antwort „ja“, „falsch“, „abbruch“, „zu“ (Sensor gesperrt) oder „fehler …“.
#[tauri::command(async)]
pub fn bio_ask(kind: u8, reason: String) -> String {
    #[cfg(target_os = "macos")]
    return mac::bio_ask(kind.clamp(1, 2), &reason);
    #[cfg(not(target_os = "macos"))]
    {
        let _ = (kind, reason);
        "fehler nur auf dem Mac".into()
    }
}

#[tauri::command]
pub fn bio_cancel() {
    #[cfg(target_os = "macos")]
    mac::bio_cancel();
}

#[derive(Serialize, Clone, Copy, Default, Debug, PartialEq)]
pub struct Battery {
    /// Gibt es überhaupt einen Akku?
    da: bool,
    netz: bool,
    akku: i64,
}

/// Ausgabe von `pmset -g batt` lesen.
fn parse_battery(t: &str) -> Battery {
    let p = t.split('%').next().filter(|_| t.contains('%')).map(|a| a.rsplit(|c: char| !c.is_ascii_digit()).next().unwrap_or(""));
    Battery { da: t.contains("InternalBattery"), netz: t.contains("'AC Power'"), akku: p.and_then(|a| a.parse().ok()).unwrap_or(0) }
}

#[tauri::command]
pub async fn battery() -> Battery {
    if cfg!(not(target_os = "macos")) {
        return Battery::default();
    }
    let out = std::process::Command::new("/usr/bin/pmset").args(["-g", "batt"]).output();
    out.map(|o| parse_battery(&String::from_utf8_lossy(&o.stdout))).unwrap_or_default()
}

#[cfg(target_os = "macos")]
pub mod mac {
    use block2::RcBlock;
    use objc2::{
        class,
        encode::{Encode, Encoding},
        exception, msg_send,
        rc::Retained,
        runtime::{AnyObject, Bool},
        sel,
    };
    use std::{
        ffi::{c_void, CString},
        panic::AssertUnwindSafe,
        sync::{
            atomic::{AtomicBool, Ordering},
            mpsc, Mutex, Once,
        },
        time::Duration,
    };
    use tauri::{AppHandle, Manager};

    #[link(name = "LocalAuthentication", kind = "framework")]
    extern "C" {}
    #[link(name = "CoreFoundation", kind = "framework")]
    extern "C" {
        static kCFBooleanTrue: *const c_void;
    }

    // ----- Dock, Menü, Programmwechsel -----
    const HIDE: usize = 1 << 1 | 1 << 3; // Dock und Menüleiste ganz weg
    const AUTO: usize = 1 | 1 << 2; // … oder nur ausgeblendet
    /// Apple-Menü, Programmwechsel, Sofort beenden, Abmelden, Ausblenden: alles aus.
    pub const CLOSED: usize = 1 << 4 | 1 << 5 | 1 << 6 | 1 << 7 | 1 << 8;
    const FULL: usize = 1 << 10; // eigenes Vollbild von macOS
    static BEFORE: Mutex<Option<usize>> = Mutex::new(None);

    fn ns_app() -> *mut AnyObject {
        unsafe { msg_send![class!(NSApplication), sharedApplication] }
    }

    pub fn options() -> usize {
        unsafe { msg_send![ns_app(), presentationOptions] }
    }

    /// macOS wirft eine Ausnahme, wenn eine Zusammenstellung nicht erlaubt ist. Sie darf die App nie mitreißen.
    fn set(o: usize) -> bool {
        exception::catch(AssertUnwindSafe(|| unsafe {
            let _: () = msg_send![ns_app(), setPresentationOptions: o];
        }))
        .is_ok()
    }

    /// Stand vor der Sperre merken.
    pub fn remember() {
        BEFORE.lock().unwrap().get_or_insert(options());
    }

    pub fn kiosk(on: bool) -> usize {
        let now = options();
        if on {
            if now & CLOSED != CLOSED {
                BEFORE.lock().unwrap().get_or_insert(now);
                // Im Vollbild von macOS müssen dessen eigene Schalter stehen bleiben.
                let first = if now & FULL != 0 { now | CLOSED } else { HIDE | CLOSED };
                let _ = set(first) || set(now & !HIDE | AUTO | CLOSED);
            }
        } else if let Some(b) = BEFORE.lock().unwrap().take() {
            let _ = set(b) || set(0);
        }
        options()
    }

    // ----- Mauszeiger -----
    pub static HIDDEN: AtomicBool = AtomicBool::new(false);

    #[repr(C)]
    #[derive(Clone, Copy)]
    struct Point {
        x: f64,
        y: f64,
    }
    unsafe impl Encode for Point {
        const ENCODING: Encoding = Encoding::Struct("CGPoint", &[f64::ENCODING, f64::ENCODING]);
    }

    /// Ohne diesen Schalter bliebe der Zeiger sichtbar, solange ein anderes Programm vorne ist. Fehlt er, passiert nichts.
    fn also_in_background() {
        static ONCE: Once = Once::new();
        ONCE.call_once(|| unsafe {
            let c = libc::dlsym(libc::RTLD_DEFAULT, c"_CGSDefaultConnection".as_ptr());
            let s = libc::dlsym(libc::RTLD_DEFAULT, c"CGSSetConnectionProperty".as_ptr());
            if c.is_null() || s.is_null() {
                return;
            }
            let c: extern "C" fn() -> i32 = std::mem::transmute(c);
            let s: extern "C" fn(i32, i32, *const c_void, *const c_void) -> i32 = std::mem::transmute(s);
            let key = text("SetsCursorInBackground");
            s(c(), c(), &*key as *const AnyObject as *const c_void, kCFBooleanTrue);
        });
    }

    /// Alle 50 ms: Steht der Zeiger über dem Bild? Dann weg damit, sonst wieder her. (WebKit versteckt ihn nur im aktiven Fenster,
    /// und aktiv ist beim Auftritt das Interface.)
    pub fn pointer_tick(app: &AppHandle, mode: u32) {
        let over = |l: &str| unsafe {
            let Some(w) = app.get_webview_window(l).and_then(|w| w.ns_window().ok()) else { return false };
            let w = w as *mut AnyObject;
            let p: Point = msg_send![class!(NSEvent), mouseLocation];
            let top: isize = msg_send![class!(NSWindow), windowNumberAtPoint: p, belowWindowWithWindowNumber: 0isize];
            let nr: isize = msg_send![w, windowNumber];
            if top != nr {
                return false;
            }
            // Die Titelleiste bleibt bedienbar
            let q: Point = msg_send![w, convertPointFromScreen: p];
            let v: *mut AnyObject = msg_send![w, contentView];
            !v.is_null() && {
                let hit: *mut AnyObject = msg_send![v, hitTest: q];
                !hit.is_null()
            }
        };
        let want = match mode {
            0 => false,
            1 => app.webview_windows().keys().any(|l| !l.starts_with("ui-") && !l.starts_with(crate::editor::VOR) && over(l)),
            _ => app.webview_windows().keys().any(|l| over(l)),
        };
        if want != HIDDEN.load(Ordering::SeqCst) {
            HIDDEN.store(want, Ordering::SeqCst);
            also_in_background();
            // Beide zählen mit: immer genau einmal verstecken und einmal zeigen.
            unsafe {
                if want {
                    let _: () = msg_send![class!(NSCursor), hide];
                } else {
                    let _: () = msg_send![class!(NSCursor), unhide];
                }
            }
        }
    }

    // ----- Web-Prozess -----
    /// Prozess der Seite im Hauptfenster beenden (WebKit meldet das, dann lädt die App sie neu).
    pub fn end_web(app: &AppHandle) -> bool {
        let Some(w) = app.get_webview_window("main") else { return false };
        let (tx, rx) = mpsc::channel();
        let asked = w.with_webview(move |v| unsafe {
            let k = v.inner() as *mut AnyObject;
            let mut pid = 0i32;
            if !k.is_null() {
                let ok: bool = msg_send![k, respondsToSelector: sel!(_webProcessIdentifier)];
                if ok {
                    pid = msg_send![k, _webProcessIdentifier];
                }
            }
            let _ = tx.send(pid);
        });
        // Wir sind auf dem Haupt-Thread: Die Antwort ist schon da.
        match asked.ok().and_then(|_| rx.recv_timeout(Duration::from_millis(200)).ok()) {
            Some(pid) if pid > 1 => unsafe { libc::kill(pid, libc::SIGKILL) == 0 },
            _ => false,
        }
    }

    // ----- Touch ID und Mac-Passwort -----
    fn text(s: &str) -> Retained<AnyObject> {
        let c = CString::new(s.replace('\0', "")).unwrap_or_default();
        unsafe { msg_send![class!(NSString), stringWithUTF8String: c.as_ptr()] }
    }

    fn context() -> Retained<AnyObject> {
        unsafe { msg_send![class!(LAContext), new] }
    }

    pub fn bio_can(policy: isize) -> bool {
        unsafe { msg_send![&*context(), canEvaluatePolicy: policy, error: std::ptr::null_mut::<*mut AnyObject>()] }
    }

    struct Ask(Retained<AnyObject>);
    // LAContext darf von jedem Thread aus benutzt werden.
    unsafe impl Send for Ask {}
    static RUNNING: Mutex<Option<Ask>> = Mutex::new(None);

    pub fn bio_cancel() {
        if let Some(a) = RUNNING.lock().unwrap().take() {
            unsafe {
                let _: () = msg_send![&*a.0, invalidate];
            }
        }
    }

    pub fn bio_ask(kind: u8, reason: &str) -> String {
        bio_cancel();
        let c = context();
        let (tx, rx) = mpsc::channel::<(bool, isize)>();
        unsafe {
            // Kein eigener „Passwort“-Knopf im Touch-ID-Fenster: Dafür ist der Code da.
            let _: () = msg_send![&*c, setLocalizedFallbackTitle: &*text("")];
            if kind == 1 {
                let _: () = msg_send![&*c, setLocalizedCancelTitle: &*text("Code eingeben")];
            }
            *RUNNING.lock().unwrap() = Some(Ask(c.clone()));
            let done = RcBlock::new(move |ok: Bool, err: *mut AnyObject| {
                let code: isize = if err.is_null() { 0 } else { msg_send![err, code] };
                let _ = tx.send((ok.as_bool(), code));
            });
            let _: () = msg_send![&*c, evaluatePolicy: kind as isize, localizedReason: &*text(reason), reply: &*done];
        }
        let r = rx.recv_timeout(Duration::from_secs(90));
        bio_cancel();
        match r {
            Ok((true, _)) => "ja".into(),
            Ok((_, -1)) => "falsch".into(),
            Ok((_, -2 | -3 | -4 | -9)) | Err(_) => "abbruch".into(),
            Ok((_, -8)) => "zu".into(),
            Ok((_, n)) => format!("fehler {n}"),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn akku() {
        let t = "Now drawing from 'Battery Power'\n -InternalBattery-0 (id=4325475)\t62%; discharging; 3:01 remaining present: true\n";
        assert_eq!(parse_battery(t), Battery { da: true, netz: false, akku: 62 });
        let t = "Now drawing from 'AC Power'\n -InternalBattery-0 (id=4325475)\t100%; charged; 0:00 remaining present: true\n";
        assert_eq!(parse_battery(t), Battery { da: true, netz: true, akku: 100 });
        assert_eq!(parse_battery("Now drawing from 'AC Power'\n"), Battery { da: false, netz: true, akku: 0 });
        assert_eq!(parse_battery(""), Battery::default());
    }

    #[test]
    fn abstuerze_zaehlen() {
        assert_eq!(recent("100\n650\nmist\n 699 \n", 700), vec![650, 699]);
        assert!(recent("", 5).is_empty());
    }
}
