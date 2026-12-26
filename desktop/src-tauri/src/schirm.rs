// Bildschirme: Wo liegt das Bild, wo das Kontrollfenster? Fällt der Beamer aus, kommt das Kontrollfenster nach vorn.
// Ist er wieder da oder ändert er seine Auflösung, legt sich das Bild von selbst wieder darauf.
// Das Bild füllt den Bildschirm als einfaches Fenster ohne Rahmen, nicht im Vollbild von macOS: Das legt einen eigenen
// Schreibtisch an, und der wandert beim Abziehen des Beamers irgendwohin.
use crate::{
    lock::{self, on_main},
    protokoll::notiz,
    LIVE,
};
use serde::Serialize;
use std::{
    sync::{
        atomic::{AtomicBool, AtomicU32, Ordering},
        Mutex, MutexGuard,
    },
    thread,
    time::Duration,
};
use tauri::{AppHandle, Emitter, Manager, WebviewWindow};

/// Ein Bildschirm. Maße in Punkten, wie macOS sie über alle Bildschirme zählt.
#[derive(Serialize, Clone, PartialEq, Default, Debug)]
pub struct Schirm {
    name: String,
    x: f64,
    y: f64,
    b: f64,
    h: f64,
    skala: f64,
    /// Der eingebaute Bildschirm des Laptops
    eigen: bool,
}

impl Schirm {
    fn deckt(&self, r: [f64; 4]) -> bool {
        (self.x - r[0]).abs() < 2.0 && (self.y - r[1]).abs() < 2.0 && (self.b - r[2]).abs() < 2.0 && (self.h - r[3]).abs() < 2.0
    }
    fn enthaelt(&self, x: f64, y: f64) -> bool {
        x >= self.x && y >= self.y && x < self.x + self.b && y < self.y + self.h
    }
}

#[derive(Serialize, Clone, PartialEq, Default, Debug)]
pub struct Lage {
    schirme: Vec<Schirm>,
    /// Bildschirm, auf dem das Bild liegt
    bild: Option<usize>,
    ui: Option<usize>,
    /// Das Bild füllt den Bildschirm
    voll: bool,
    /// macOS zeigt das Bild wirklich (nicht verdeckt, nicht im Dock, nicht auf einem anderen Schreibtisch)
    sichtbar: bool,
    klein: bool,
    versteckt: bool,
    vorn: String,
    gespiegelt: bool,
    schlaeft: bool,
    /// Auf diesen Bildschirm wartet das Bild gerade
    wartet: Option<String>,
}

#[derive(Clone, PartialEq, Debug)]
struct Ziel {
    name: String,
    eigen: bool,
}

static VOLL: AtomicBool = AtomicBool::new(false);
static ZIEL: Mutex<Option<Ziel>> = Mutex::new(None);
static WARTET: Mutex<Option<String>> = Mutex::new(None);
static GERADE: AtomicBool = AtomicBool::new(false);
/// Bildrahmen, wie er zuletzt gemessen wurde
static RAHMEN: Mutex<[f64; 4]> = Mutex::new([0.0; 4]);

fn auf<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

pub fn voll() -> bool {
    VOLL.load(Ordering::SeqCst)
}

fn ui(app: &AppHandle) -> Option<WebviewWindow> {
    let mut l: Vec<_> = app.webview_windows().into_iter().filter(|(l, _)| l.starts_with("ui-")).collect();
    l.sort_by_key(|(l, _)| l[3..].parse::<u32>().unwrap_or(0));
    l.pop().map(|(_, w)| w)
}

/// macOS rechnet über alle Bildschirme in Punkten, andere Systeme in Pixeln.
fn teiler(skala: f64) -> f64 {
    if cfg!(target_os = "macos") {
        skala.max(0.1)
    } else {
        1.0
    }
}

fn rahmen(w: &WebviewWindow) -> [f64; 4] {
    let t = teiler(w.scale_factor().unwrap_or(1.0));
    let (p, z) = (w.outer_position().unwrap_or_default(), w.outer_size().unwrap_or_default());
    [p.x as f64 / t, p.y as f64 / t, z.width as f64 / t, z.height as f64 / t]
}

fn setze(w: &WebviewWindow, r: [f64; 4]) {
    if cfg!(target_os = "macos") {
        let _ = w.set_position(tauri::LogicalPosition::new(r[0], r[1]));
        let _ = w.set_size(tauri::LogicalSize::new(r[2], r[3]));
        let _ = w.set_position(tauri::LogicalPosition::new(r[0], r[1]));
    } else {
        let _ = w.set_position(tauri::PhysicalPosition::new(r[0] as i32, r[1] as i32));
        let _ = w.set_size(tauri::PhysicalSize::new(r[2] as u32, r[3] as u32));
    }
}

fn schirme(w: &WebviewWindow) -> Vec<Schirm> {
    let erster = w.primary_monitor().ok().flatten().map(|m| *m.position());
    #[allow(unused_mut)]
    let mut l: Vec<Schirm> = w
        .available_monitors()
        .unwrap_or_default()
        .iter()
        .enumerate()
        .map(|(i, m)| {
            let (t, p, z) = (teiler(m.scale_factor()), m.position(), m.size());
            Schirm {
                name: m.name().cloned().unwrap_or_else(|| format!("Bildschirm {}", i + 1)),
                x: p.x as f64 / t,
                y: p.y as f64 / t,
                b: z.width as f64 / t,
                h: z.height as f64 / t,
                skala: m.scale_factor(),
                eigen: Some(*p) == erster,
            }
        })
        .collect();
    #[cfg(target_os = "macos")]
    mac::namen(&mut l);
    l
}

/// Nur auf dem Haupt-Thread.
fn lage_(app: &AppHandle) -> Lage {
    let Some(w) = app.get_webview_window("main") else { return Lage::default() };
    let (u, l) = (ui(app), schirme(&w));
    let wo = |r: [f64; 4]| {
        let (x, y) = (r[0] + r[2] / 2.0, r[1] + r[3] / 2.0);
        l.iter().position(|s| s.enthaelt(x, y))
    };
    let r = rahmen(&w);
    *auf(&RAHMEN) = r;
    let vorn = |w: &WebviewWindow| w.is_focused().unwrap_or(false);
    #[allow(unused_mut)]
    let mut o = Lage {
        bild: wo(r),
        ui: u.as_ref().and_then(|u| wo(rahmen(u))),
        voll: voll() || w.is_fullscreen().unwrap_or(false),
        sichtbar: true,
        klein: w.is_minimized().unwrap_or(false),
        vorn: if vorn(&w) { "bild" } else if u.as_ref().is_some_and(vorn) { "ui" } else { "" }.into(),
        wartet: auf(&WARTET).clone(),
        ..Default::default()
    };
    #[cfg(target_os = "macos")]
    {
        (o.sichtbar, o.versteckt) = mac::sichtbar(&w);
        (o.gespiegelt, o.schlaeft) = mac::anzeigen();
    }
    o.schirme = l;
    o
}

#[tauri::command(async)]
pub fn lage(app: AppHandle) -> Lage {
    let a = app.clone();
    on_main(&app, move || lage_(&a)).unwrap_or_default()
}

/// Natives Vollbild (grüner Knopf in alten Ständen) verlassen und warten, bis macOS damit fertig ist.
fn ohne_macvoll(w: &WebviewWindow) {
    if !w.is_fullscreen().unwrap_or(false) {
        return;
    }
    let _ = w.set_fullscreen(false);
    for _ in 0..30 {
        thread::sleep(Duration::from_millis(100));
        if !w.is_fullscreen().unwrap_or(false) {
            break;
        }
    }
    thread::sleep(Duration::from_millis(700));
}

/// Rahmenloses Vollbild auf dem Bildschirm, auf dem das Fenster gerade liegt. Nur auf dem Haupt-Thread.
fn fuellen(w: &WebviewWindow, an: bool) {
    let _ = w.set_simple_fullscreen(an);
}

/// Bild auf Bildschirm `i` legen (ohne Angabe: dort, wo es liegt) und ihn füllen – oder als Fenster zeigen.
fn legen(app: &AppHandle, i: Option<usize>, an: bool) -> Result<(), String> {
    let t = std::time::Instant::now();
    while GERADE.swap(true, Ordering::SeqCst) {
        if t.elapsed() > Duration::from_secs(5) {
            return Err("Das Bild wird gerade schon umgelegt".into());
        }
        thread::sleep(Duration::from_millis(40));
    }
    let r = legen_(app, i, an);
    GERADE.store(false, Ordering::SeqCst);
    r
}

fn legen_(app: &AppHandle, i: Option<usize>, an: bool) -> Result<(), String> {
    let w = app.get_webview_window("main").ok_or("kein Bildfenster")?;
    ohne_macvoll(&w);
    let a = app.clone();
    let l = on_main(app, move || lage_(&a)).ok_or("App antwortet nicht")?;
    let nr = i.or(l.bild).unwrap_or(0);
    let z = l.schirme.get(nr).cloned().ok_or("Diesen Bildschirm gibt es nicht mehr")?;
    let (a, b, war) = (w.clone(), z.clone(), voll());
    let umzug = i.is_some_and(|i| l.bild != Some(i));
    // Schon bildschirmfüllend: nur den Rahmen setzen, dann blitzt kein Fensterrahmen auf
    let direkt = cfg!(target_os = "macos") && war && an;
    on_main(app, move || {
        let _ = a.unminimize();
        let _ = a.show();
        if direkt {
            #[cfg(target_os = "macos")]
            mac::rahmen_setzen(&a, [b.x, b.y, b.b, b.h]);
            return;
        }
        if war {
            #[cfg(target_os = "macos")]
            mac::ueberall(&a, false);
            fuellen(&a, false);
        }
        if umzug || an && !b.enthaelt(rahmen(&a)[0] + 1.0, rahmen(&a)[1] + 1.0) {
            setze(&a, [b.x + b.b * 0.1, b.y + b.h * 0.1, (b.b * 0.8).max(720.0).min(b.b), (b.h * 0.8).max(480.0).min(b.h)]);
        }
    });
    if an && !direkt {
        thread::sleep(Duration::from_millis(90));
        let a = w.clone();
        on_main(app, move || fuellen(&a, true));
    }
    VOLL.store(an, Ordering::SeqCst);
    *auf(&WARTET) = None;
    *auf(&ZIEL) = an.then(|| Ziel { name: z.name.clone(), eigen: z.eigen });
    let andere = l.schirme.len() > 1;
    #[cfg(target_os = "macos")]
    {
        let a = w.clone();
        on_main(app, move || mac::ueberall(&a, an && andere));
    }
    if an {
        daneben(app, nr, &l.schirme);
    }
    anstoss(app, false);
    notiz(&format!("Bild liegt auf „{}“ ({}×{}), {}", z.name, z.b, z.h, if an { "füllt ihn" } else { "als Fenster" }));
    let _ = andere;
    Ok(())
}

/// Das Kontrollfenster gehört nie auf den Bildschirm mit dem Bild, solange es einen anderen gibt.
fn daneben(app: &AppHandle, bild: usize, l: &[Schirm]) {
    let Some(u) = ui(app) else { return };
    let a = l.get(bild).cloned().unwrap_or_default();
    let frei = l.iter().enumerate().filter(|(i, _)| *i != bild).map(|(_, s)| s);
    let ziel = frei.clone().find(|s| s.eigen).or_else(|| frei.clone().next()).cloned();
    on_main(app, move || {
        let r = rahmen(&u);
        if let Some(s) = ziel.filter(|_| a.enthaelt(r[0] + r[2] / 2.0, r[1] + r[3] / 2.0)) {
            if !u.is_fullscreen().unwrap_or(false) {
                let (b, h) = (r[2].min(s.b), r[3].min(s.h));
                setze(&u, [s.x + (s.b - b) / 2.0, s.y + (s.h - h) / 2.0, b, h]);
            }
        }
        let _ = u.unminimize();
        let _ = u.show();
        let _ = u.set_focus();
    });
}

/// Beim Sperren: Bild und Kontrollfenster auf verschiedene Bildschirme bringen.
pub fn trennen(app: &AppHandle) {
    let a = app.clone();
    if let Some(l) = on_main(app, move || lage_(&a)) {
        if let (Some(b), true) = (l.bild, l.schirme.len() > 1) {
            daneben(app, b, &l.schirme);
        }
    }
}

#[tauri::command(async)]
pub fn bild_auf(app: AppHandle, schirm: Option<usize>, voll: bool) -> Result<(), String> {
    if lock::LOCKED.load(Ordering::SeqCst) {
        return Err("gesperrt".into());
    }
    legen(&app, schirm, voll)
}

/// Macht WebKit klar, dass sich der Bildschirm geändert hat: Es fordert dann seinen Bildtakt neu an. `stark`: dazu die Größe kurz um einen Punkt ändern.
fn anstoss(app: &AppHandle, stark: bool) {
    #[cfg(target_os = "macos")]
    {
        let a = app.clone();
        on_main(app, move || {
            for (_, w) in a.webview_windows() {
                mac::anstoss(&w, stark);
            }
        });
    }
    #[cfg(not(target_os = "macos"))]
    let _ = (app, stark);
}

#[tauri::command(async)]
pub fn bild_anstoss(app: AppHandle, stark: bool) {
    notiz(if stark { "Bildtakt kräftig angestoßen" } else { "Bildtakt angestoßen" });
    anstoss(&app, stark);
}

/// „Bild zurückholen“: egal wo es steckt, wieder sichtbar machen und neu auf seinen Bildschirm legen.
#[tauri::command(async)]
pub fn zurueckholen(app: AppHandle) -> Result<(), String> {
    notiz("„Bild zurückholen“ gedrückt");
    let a = app.clone();
    let l = on_main(&app, move || lage_(&a)).ok_or("App antwortet nicht")?;
    #[cfg(target_os = "macos")]
    on_main(&app, mac::zeigen);
    let ziel = auf(&ZIEL).clone();
    // Gewünschter Bildschirm, sonst der erste, der nicht der Laptop ist, sonst wo es liegt
    let i = ziel.and_then(|z| finde(&z, &l.schirme)).or_else(|| (l.ui.is_some() || voll()).then(|| l.schirme.iter().position(|s| !s.eigen)).flatten()).or(l.bild).unwrap_or(0);
    let an = voll() || l.schirme.get(i).is_some_and(|s| !s.eigen);
    legen(&app, Some(i), an)?;
    anstoss(&app, true);
    Ok(())
}

/// Bringt „bild“ oder „ui“ nach vorn.
#[tauri::command(async)]
pub fn vorn(app: AppHandle, was: String) {
    if !lock::LOCKED.load(Ordering::SeqCst) {
        holen(&app, was == "bild");
    }
}

fn holen(app: &AppHandle, bild: bool) {
    let w = if bild { app.get_webview_window("main") } else { ui(app) };
    let Some(w) = w else { return };
    on_main(app, move || {
        let _ = w.unminimize();
        let _ = w.show();
        let _ = w.set_focus();
    });
}

/// Am Laptop allein: wechselt sofort zwischen Bild und Kontrollfenster. Antwort: was jetzt vorn ist, „getrennt“ (zwei Bildschirme) oder „allein“ (kein Kontrollfenster).
#[tauri::command(async)]
pub fn wechseln(app: AppHandle) -> &'static str {
    if lock::LOCKED.load(Ordering::SeqCst) {
        return "gesperrt";
    }
    let a = app.clone();
    let Some(l) = on_main(&app, move || lage_(&a)) else { return "" };
    if ui(&app).is_none() {
        return "allein";
    }
    if l.bild != l.ui && l.schirme.len() > 1 {
        holen(&app, false);
        return "getrennt";
    }
    let bild = l.vorn != "bild";
    holen(&app, bild);
    if bild {
        "bild"
    } else {
        "ui"
    }
}

/// Die Warnung vor dem Beenden steht im Kontrollfenster; ohne Kontrollfenster im Bildfenster.
pub fn frage_vorn(app: &AppHandle) {
    holen(app, ui(app).is_none());
}

/// Vor dem Ende: normaler Fensterrahmen, damit die App beim nächsten Mal nicht ohne Titelleiste startet.
pub fn aufraeumen(app: &AppHandle) {
    if !VOLL.swap(false, Ordering::SeqCst) {
        return;
    }
    *auf(&ZIEL) = None;
    if let Some(w) = app.get_webview_window("main") {
        on_main(app, move || fuellen(&w, false));
    }
}

fn finde(z: &Ziel, l: &[Schirm]) -> Option<usize> {
    l.iter().position(|s| s.name == z.name && s.eigen == z.eigen).or_else(|| l.iter().position(|s| s.name == z.name))
}

/// Was hat sich geändert? Kurz und lesbar fürs Protokoll.
fn beschreibe(l: &Lage) -> String {
    let s: Vec<_> = l.schirme.iter().map(|s| format!("{}{} {}×{} @{} ({},{})", s.name, if s.eigen { " [eigener]" } else { "" }, s.b, s.h, s.skala, s.x, s.y)).collect();
    let wo = |i: Option<usize>| i.map_or("–".into(), |i| (i + 1).to_string());
    let mut t = format!("Bildschirme: {} | Bild auf {}{} | Kontrollfenster auf {}", s.join(", "), wo(l.bild), if l.voll { " (füllt)" } else { "" }, wo(l.ui));
    for (an, n) in [(!l.sichtbar, "Bild nicht sichtbar"), (l.klein, "Bild im Dock"), (l.versteckt, "App ausgeblendet"), (l.gespiegelt, "gespiegelt"), (l.schlaeft, "ein Bildschirm schläft")] {
        if an {
            t += " | ";
            t += n;
        }
    }
    if let Some(n) = &l.wartet {
        t += &format!(" | wartet auf „{n}“");
    }
    t
}

/// Was der Beobachter tun soll. Getrennt vom Ausführen, damit es sich prüfen lässt.
#[derive(Debug, PartialEq, Clone, Copy)]
enum Tun {
    Nichts,
    /// Der Bildschirm ist weg: Kontrollfenster nach vorn
    Weg,
    /// Wieder da oder verändert: Bild neu darauf legen
    Legen(usize),
}

fn plan(ziel: Option<&Ziel>, wartet: bool, l: &Lage, r: [f64; 4]) -> Tun {
    let Some(z) = ziel else { return Tun::Nichts };
    if l.schirme.is_empty() {
        return Tun::Nichts;
    }
    match finde(z, &l.schirme) {
        None if wartet => Tun::Nichts,
        None => Tun::Weg,
        Some(i) if wartet || l.klein || l.versteckt || !l.schirme[i].deckt(r) => Tun::Legen(i),
        _ => Tun::Nichts,
    }
}

/// Neu legen nach zwei ruhigen Sekunden. Klappt es sechsmal nicht, nur noch alle zehn Sekunden versuchen, aber nie aufgeben.
fn faellig(fehl: u32, gleich: u32) -> bool {
    gleich >= if fehl > 5 { 9 } else { 1 }
}

/// Jede Sekunde: Stimmt noch alles? Änderungen gehen ins Protokoll und an die Web-App.
pub fn watch(app: AppHandle) {
    thread::spawn(move || {
        let (mut alt, mut stumm, mut gleich, mut letzt) = (Lage::default(), 0u32, 0u32, Tun::Nichts);
        // Womit das letzte Neulegen begann. Sieht es danach genauso aus, liegt das Bild so gut, wie es hier geht
        let mut vor: Option<(Schirm, [f64; 4])> = None;
        static FEHL: AtomicU32 = AtomicU32::new(0);
        loop {
            thread::sleep(Duration::from_millis(1000));
            let a = app.clone();
            let Some(l) = on_main(&app, move || lage_(&a)) else {
                stumm += 1;
                if stumm == 2 {
                    notiz("Haupt-Thread antwortet seit über 6 s nicht");
                }
                continue;
            };
            if stumm > 1 {
                notiz(&format!("Haupt-Thread antwortet wieder (nach etwa {} s)", stumm * 4));
            }
            stumm = 0;
            if l != alt {
                let (mut x, mut y) = (l.clone(), alt.clone());
                x.vorn.clear();
                y.vorn.clear();
                if x != y {
                    notiz(&beschreibe(&l));
                }
                let _ = app.emit_to("main", "lage", &l);
                alt = l.clone();
            }
            if !voll() || GERADE.load(Ordering::SeqCst) {
                gleich = 0;
                continue;
            }
            let ziel = auf(&ZIEL).clone();
            // Wer die App im laufenden Betrieb von Hand ausblendet, meint das ernst, außer im Live-Modus
            let mut m = l.clone();
            if !LIVE.load(Ordering::SeqCst) && !lock::LOCKED.load(Ordering::SeqCst) {
                (m.klein, m.versteckt) = (false, false);
            }
            let r = *auf(&RAHMEN);
            let mut t = plan(ziel.as_ref(), l.wartet.is_some(), &m, r);
            if let (Tun::Legen(i), false, Some((s, q))) = (t, l.wartet.is_some() || m.klein || m.versteckt, &vor) {
                if *s == l.schirme[i] && (0..4).all(|k| (q[k] - r[k]).abs() < 2.0) {
                    t = Tun::Nichts;
                }
            }
            gleich = if t == letzt { gleich + 1 } else { 0 };
            letzt = t;
            match t {
                Tun::Nichts => FEHL.store(0, Ordering::SeqCst),
                Tun::Weg => {
                    // Ein neuer Ausfall zählt nicht zu den Fehlversuchen davor (Wackelkontakt am Kabel)
                    FEHL.store(0, Ordering::SeqCst);
                    vor = None;
                    let n = ziel.map(|z| z.name).unwrap_or_default();
                    notiz(&format!("Bildschirm „{n}“ ist weg: Bild läuft weiter und wartet auf ihn"));
                    *auf(&WARTET) = Some(n);
                    if !lock::LOCKED.load(Ordering::SeqCst) {
                        holen(&app, false);
                    }
                }
                // Erst nach zwei ruhigen Sekunden: Beim Einstecken ordnet macOS mehrmals um
                Tun::Legen(i) if faellig(FEHL.load(Ordering::SeqCst), gleich) => {
                    FEHL.fetch_add(1, Ordering::SeqCst);
                    notiz(&format!("Bild wird neu auf „{}“ gelegt (lag bei {:.0},{:.0} {:.0}×{:.0})", l.schirme[i].name, r[0], r[1], r[2], r[3]));
                    vor = Some((l.schirme[i].clone(), r));
                    #[cfg(target_os = "macos")]
                    on_main(&app, mac::zeigen);
                    if let Err(e) = legen(&app, Some(i), true) {
                        notiz(&format!("Neu legen ging nicht: {e}"));
                    }
                    anstoss(&app, true);
                    gleich = 0;
                }
                Tun::Legen(_) => {}
            }
        }
    });
}

#[cfg(target_os = "macos")]
pub mod mac {
    use super::Schirm;
    use objc2::{
        class,
        encode::{Encode, Encoding},
        exception, msg_send,
        runtime::AnyObject,
        sel,
    };
    use std::{ffi::CStr, panic::AssertUnwindSafe};
    use tauri::WebviewWindow;

    #[repr(C)]
    #[derive(Clone, Copy, Default, Debug)]
    pub struct Rect {
        x: f64,
        y: f64,
        b: f64,
        h: f64,
    }
    const PAAR: [Encoding; 2] = [f64::ENCODING, f64::ENCODING];
    unsafe impl Encode for Rect {
        const ENCODING: Encoding = Encoding::Struct("CGRect", &[Encoding::Struct("CGPoint", &PAAR), Encoding::Struct("CGSize", &PAAR)]);
    }

    #[link(name = "CoreGraphics", kind = "framework")]
    extern "C" {
        fn CGGetOnlineDisplayList(max: u32, ids: *mut u32, n: *mut u32) -> i32;
        fn CGDisplayIsInMirrorSet(id: u32) -> u32;
        fn CGDisplayIsAsleep(id: u32) -> u32;
        fn CGDisplayIsBuiltin(id: u32) -> u32;
    }

    /// Wird ein Bildschirm gespiegelt? Schläft einer?
    pub fn anzeigen() -> (bool, bool) {
        let (mut ids, mut n) = ([0u32; 16], 0u32);
        unsafe {
            if CGGetOnlineDisplayList(16, ids.as_mut_ptr(), &mut n) != 0 {
                return (false, false);
            }
            let l = &ids[..(n as usize).min(16)];
            (l.iter().any(|i| CGDisplayIsInMirrorSet(*i) != 0), l.iter().any(|i| CGDisplayIsAsleep(*i) != 0))
        }
    }

    fn ns(w: &WebviewWindow) -> Option<*mut AnyObject> {
        w.ns_window().ok().map(|p| p as *mut AnyObject).filter(|p| !p.is_null())
    }

    /// Alle Bildschirme mit Rahmen (von oben gezählt), Name und „eingebaut“.
    fn alle() -> Vec<(Rect, String, bool)> {
        unsafe {
            let l: *mut AnyObject = msg_send![class!(NSScreen), screens];
            let n: usize = if l.is_null() { 0 } else { msg_send![l, count] };
            let mut o = Vec::new();
            let mut hoch = 0.0;
            for i in 0..n {
                let s: *mut AnyObject = msg_send![l, objectAtIndex: i];
                let mut r: Rect = msg_send![s, frame];
                if i == 0 {
                    hoch = r.h;
                }
                r.y = hoch - r.y - r.h;
                let mut name = String::new();
                let kann: bool = msg_send![s, respondsToSelector: sel!(localizedName)];
                if kann {
                    let t: *mut AnyObject = msg_send![s, localizedName];
                    let c: *const std::ffi::c_char = if t.is_null() { std::ptr::null() } else { msg_send![t, UTF8String] };
                    if !c.is_null() {
                        name = CStr::from_ptr(c).to_string_lossy().into_owned();
                    }
                }
                let d: *mut AnyObject = msg_send![s, deviceDescription];
                let k: *mut AnyObject = msg_send![class!(NSString), stringWithUTF8String: c"NSScreenNumber".as_ptr()];
                let z: *mut AnyObject = if d.is_null() { std::ptr::null_mut() } else { msg_send![d, objectForKey: k] };
                let id: u32 = if z.is_null() { 0 } else { msg_send![z, unsignedIntValue] };
                o.push((r, name, id != 0 && CGDisplayIsBuiltin(id) != 0));
            }
            o
        }
    }

    /// Lesbare Namen („Farb-LCD“, „EPSON PJ“). Zwei gleiche bekommen eine Nummer.
    pub fn namen(l: &mut [Schirm]) {
        let a = alle();
        let eingebaut = a.iter().any(|q| q.2);
        for s in l.iter_mut() {
            if let Some((_, n, e)) = a.iter().find(|(r, ..)| (r.x - s.x).abs() < 2.0 && (r.y - s.y).abs() < 2.0) {
                if !n.is_empty() {
                    s.name = n.clone();
                }
                if eingebaut {
                    s.eigen = *e;
                }
            }
        }
        for i in 1..l.len() {
            let n = l[..i].iter().filter(|s| s.name == l[i].name).count();
            if n > 0 {
                l[i].name = format!("{} ({})", l[i].name, n + 1);
            }
        }
    }

    /// (macOS zeigt das Fenster, App ausgeblendet)
    pub fn sichtbar(w: &WebviewWindow) -> (bool, bool) {
        let Some(n) = ns(w) else { return (true, false) };
        unsafe {
            let o: usize = msg_send![n, occlusionState];
            let a: *mut AnyObject = msg_send![class!(NSApplication), sharedApplication];
            (o & 2 != 0, msg_send![a, isHidden])
        }
    }

    pub fn zeigen() {
        unsafe {
            let a: *mut AnyObject = msg_send![class!(NSApplication), sharedApplication];
            let weg: bool = msg_send![a, isHidden];
            if weg {
                let _: () = msg_send![a, unhideWithoutActivation];
            }
        }
    }

    /// Rahmen direkt setzen (von oben gezählt).
    pub fn rahmen_setzen(w: &WebviewWindow, r: [f64; 4]) {
        let Some(n) = ns(w) else { return };
        let hoch = alle().first().map_or(0.0, |q| q.0.h);
        let r = Rect { x: r[0], y: hoch - r[1] - r[3], b: r[2], h: r[3] };
        let _ = exception::catch(AssertUnwindSafe(|| unsafe {
            let _: () = msg_send![n, setFrame: r, display: true];
            let _: () = msg_send![n, orderFrontRegardless];
        }));
    }

    /// Bild auf dem Beamer: bleibt stehen, auch wenn am Laptop der Schreibtisch gewechselt wird. Sonst: kein macOS-Vollbild über den grünen Knopf.
    pub fn ueberall(w: &WebviewWindow, an: bool) {
        let Some(n) = ns(w) else { return };
        let b: usize = if an { 1 | 1 << 4 | 1 << 8 } else { 1 << 9 };
        let _ = exception::catch(AssertUnwindSafe(|| unsafe {
            let _: () = msg_send![n, setCollectionBehavior: b];
        }));
    }

    pub fn anstoss(w: &WebviewWindow, stark: bool) {
        let Some(n) = ns(w) else { return };
        let _ = exception::catch(AssertUnwindSafe(|| unsafe {
            if stark {
                let r: Rect = msg_send![n, frame];
                let _: () = msg_send![n, setFrame: Rect { h: r.h - 1.0, ..r }, display: true];
                let _: () = msg_send![n, setFrame: r, display: true];
            }
            let c: *mut AnyObject = msg_send![class!(NSNotificationCenter), defaultCenter];
            let k: *mut AnyObject = msg_send![class!(NSString), stringWithUTF8String: c"NSWindowDidChangeScreenNotification".as_ptr()];
            let _: () = msg_send![c, postNotificationName: k, object: n];
        }));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn s(name: &str, x: f64, b: f64, h: f64, eigen: bool) -> Schirm {
        Schirm { name: name.into(), x, y: 0.0, b, h, skala: 1.0, eigen }
    }

    #[test]
    fn beamer_weg_und_wieder_da() {
        let z = Ziel { name: "Beamer".into(), eigen: false };
        let laptop = s("Laptop", 0.0, 1512.0, 982.0, true);
        let beamer = s("Beamer", 1512.0, 1920.0, 1080.0, false);
        let voll = [1512.0, 0.0, 1920.0, 1080.0];
        let mut l = Lage { schirme: vec![laptop.clone(), beamer.clone()], bild: Some(1), ..Default::default() };
        assert_eq!(plan(Some(&z), false, &l, voll), Tun::Nichts);
        assert_eq!(plan(None, false, &l, [0.0; 4]), Tun::Nichts);
        // Kabel ab: einmal melden, dann warten
        l.schirme.pop();
        assert_eq!(plan(Some(&z), false, &l, voll), Tun::Weg);
        assert_eq!(plan(Some(&z), true, &l, voll), Tun::Nichts);
        // Ein anderer Bildschirm zählt nicht
        l.schirme.push(s("Fernseher", 1512.0, 1280.0, 720.0, false));
        assert_eq!(plan(Some(&z), true, &l, voll), Tun::Nichts);
        // Wieder da, an anderer Stelle und mit anderer Auflösung
        l.schirme.push(s("Beamer", -1280.0, 1280.0, 720.0, false));
        assert_eq!(plan(Some(&z), true, &l, voll), Tun::Legen(2));
        assert_eq!(plan(Some(&z), false, &l, voll), Tun::Legen(2));
        assert_eq!(plan(Some(&z), false, &l, [-1280.0, 0.0, 1280.0, 720.0]), Tun::Nichts);
        // Alle Bildschirme kurz weg (macOS ordnet um): abwarten
        l.schirme.clear();
        assert_eq!(plan(Some(&z), false, &l, voll), Tun::Nichts);
    }

    #[test]
    fn gibt_nie_auf() {
        assert!(!faellig(0, 0) && faellig(0, 1) && faellig(5, 1));
        assert!(!faellig(6, 8) && faellig(6, 9) && faellig(500, 9));
    }

    #[test]
    fn im_dock_oder_ausgeblendet() {
        let z = Ziel { name: "Beamer".into(), eigen: false };
        let l = Lage { schirme: vec![s("Beamer", 0.0, 1920.0, 1080.0, false)], klein: true, ..Default::default() };
        assert_eq!(plan(Some(&z), false, &l, [0.0, 0.0, 1920.0, 1080.0]), Tun::Legen(0));
    }
}
