// Bildschirme: Wo liegt das Bild, wo das Kontrollfenster? Fällt der Beamer aus, kommt das Kontrollfenster nach vorn.
// Ist er wieder da oder ändert er seine Auflösung, legt sich das Bild von selbst wieder darauf.
// Das Bild füllt den Bildschirm als einfaches Fenster ohne Rahmen, nicht im Vollbild von macOS: Das legt einen eigenen
// Schreibtisch an, und der wandert beim Abziehen des Beamers irgendwohin.
// Mit zwei Beamern gibt es zwei Bildfenster: „main“ (Bild 1) und „aus-…“ (Bild 2). Jedes hat seinen Bildschirm und wird für sich überwacht.
use crate::{
    lock::{self, on_main},
    protokoll::notiz,
    LIVE,
};
use serde::Serialize;
use std::{
    sync::{
        atomic::{AtomicBool, Ordering},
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
    /// Dasselbe für das Bild des zweiten Beamers, wenn er an ist
    aus_da: bool,
    aus: Option<usize>,
    aus_voll: bool,
    aus_sichtbar: bool,
    aus_klein: bool,
    aus_wartet: Option<String>,
}

#[derive(Clone, PartialEq, Debug)]
struct Ziel {
    name: String,
    eigen: bool,
}

/// Welches Bild? 0 = Bild 1, 1 = Bild 2. So sind auch die Felder darunter gezählt
const EINS: usize = 0;
const ZWEI: usize = 1;
static VOLL: [AtomicBool; 2] = [AtomicBool::new(false), AtomicBool::new(false)];
static ZIEL: [Mutex<Option<Ziel>>; 2] = [Mutex::new(None), Mutex::new(None)];
static WARTET: [Mutex<Option<String>>; 2] = [Mutex::new(None), Mutex::new(None)];
static GERADE: AtomicBool = AtomicBool::new(false);
/// Bildrahmen, wie er zuletzt gemessen wurde
static RAHMEN: [Mutex<[f64; 4]>; 2] = [Mutex::new([0.0; 4]), Mutex::new([0.0; 4])];

fn auf<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

pub fn voll() -> bool {
    VOLL[EINS].load(Ordering::SeqCst)
}

/// Füllt dieses Fenster als Bild seinen Bildschirm?
pub fn fuellt(label: &str) -> bool {
    label == "main" && voll() || label.starts_with("aus-") && VOLL[ZWEI].load(Ordering::SeqCst)
}

/// Fenster mit diesem Anfang im Namen, das neueste zuletzt
pub fn reihe(app: &AppHandle, vor: &str) -> Vec<WebviewWindow> {
    let mut l: Vec<_> = app.webview_windows().into_iter().filter(|(l, _)| l.starts_with(vor)).collect();
    l.sort_by_key(|(l, _)| l[vor.len()..].parse::<u32>().unwrap_or(0));
    l.into_iter().map(|(_, w)| w).collect()
}

pub fn ui(app: &AppHandle) -> Option<WebviewWindow> {
    reihe(app, "ui-").pop()
}

fn bild(app: &AppHandle, k: usize) -> Option<WebviewWindow> {
    if k == EINS {
        app.get_webview_window("main")
    } else {
        reihe(app, "aus-").pop()
    }
}

/// macOS rechnet über alle Bildschirme in Punkten, andere Systeme in Pixeln.
fn teiler(skala: f64) -> f64 {
    if cfg!(target_os = "macos") {
        skala.max(0.1)
    } else {
        1.0
    }
}

pub fn rahmen(w: &WebviewWindow) -> [f64; 4] {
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
    let (u, l, z) = (ui(app), schirme(&w), bild(app, ZWEI));
    let wo = |r: [f64; 4]| {
        let (x, y) = (r[0] + r[2] / 2.0, r[1] + r[3] / 2.0);
        l.iter().position(|s| s.enthaelt(x, y))
    };
    let r = rahmen(&w);
    *auf(&RAHMEN[EINS]) = r;
    let r2 = z.as_ref().map(rahmen);
    *auf(&RAHMEN[ZWEI]) = r2.unwrap_or_default();
    let vorn = |w: &WebviewWindow| w.is_focused().unwrap_or(false);
    #[allow(unused_mut)]
    let mut o = Lage {
        bild: wo(r),
        ui: u.as_ref().and_then(|u| wo(rahmen(u))),
        voll: voll() || w.is_fullscreen().unwrap_or(false),
        sichtbar: true,
        klein: w.is_minimized().unwrap_or(false),
        vorn: if vorn(&w) { "bild" } else if u.as_ref().is_some_and(vorn) { "ui" } else { "" }.into(),
        wartet: auf(&WARTET[EINS]).clone(),
        aus_da: z.is_some(),
        aus: r2.and_then(wo),
        aus_voll: z.is_some() && VOLL[ZWEI].load(Ordering::SeqCst),
        aus_sichtbar: true,
        aus_klein: z.as_ref().is_some_and(|z| z.is_minimized().unwrap_or(false)),
        aus_wartet: auf(&WARTET[ZWEI]).clone().filter(|_| z.is_some()),
        ..Default::default()
    };
    #[cfg(target_os = "macos")]
    {
        if let Some(z) = &z {
            o.aus_sichtbar = mac::sichtbar(z).0;
        }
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

/// Bild `k` auf Bildschirm `i` legen (ohne Angabe: dort, wo es liegt) und ihn füllen – oder als Fenster zeigen.
fn legen(app: &AppHandle, k: usize, i: Option<usize>, an: bool) -> Result<(), String> {
    let t = std::time::Instant::now();
    while GERADE.swap(true, Ordering::SeqCst) {
        if t.elapsed() > Duration::from_secs(5) {
            return Err("Das Bild wird gerade schon umgelegt".into());
        }
        thread::sleep(Duration::from_millis(40));
    }
    let r = legen_(app, k, i, an);
    GERADE.store(false, Ordering::SeqCst);
    r
}

fn legen_(app: &AppHandle, k: usize, i: Option<usize>, an: bool) -> Result<(), String> {
    let w = bild(app, k).ok_or("kein Bildfenster")?;
    ohne_macvoll(&w);
    let a = app.clone();
    let l = on_main(app, move || lage_(&a)).ok_or("App antwortet nicht")?;
    let liegt = if k == EINS { l.bild } else { l.aus };
    let nr = i.or(liegt).unwrap_or(0);
    let z = l.schirme.get(nr).cloned().ok_or("Diesen Bildschirm gibt es nicht mehr")?;
    let (a, b, war) = (w.clone(), z.clone(), VOLL[k].load(Ordering::SeqCst));
    let umzug = i.is_some_and(|i| liegt != Some(i));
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
            // Bild 2 als Fenster: klein und oben rechts, damit es das Kontrollfenster nicht zudeckt
            let r = if k == ZWEI && !an { [b.x + b.b * 0.62, b.y + b.h * 0.05, b.b * 0.36, b.b * 0.36 * 0.5625 + 28.0] } else { [b.x + b.b * 0.1, b.y + b.h * 0.1, (b.b * 0.8).max(720.0).min(b.b), (b.h * 0.8).max(480.0).min(b.h)] };
            setze(&a, r);
        }
    });
    if an && !direkt {
        thread::sleep(Duration::from_millis(90));
        let a = w.clone();
        on_main(app, move || fuellen(&a, true));
    }
    VOLL[k].store(an, Ordering::SeqCst);
    *auf(&WARTET[k]) = None;
    *auf(&ZIEL[k]) = an.then(|| Ziel { name: z.name.clone(), eigen: z.eigen });
    let andere = l.schirme.len() > 1;
    #[cfg(target_os = "macos")]
    {
        let a = w.clone();
        on_main(app, move || mac::ueberall(&a, an && andere));
    }
    let andere_auf = if k == EINS { l.aus.filter(|_| l.aus_voll) } else { l.bild.filter(|_| l.voll) };
    if an {
        daneben(app, &[Some(nr), andere_auf], &l.schirme);
        crate::editor::platz_machen(app);
    }
    anstoss(app, k, false);
    notiz(&format!("{} liegt auf „{}“ ({}×{}), {}", NAME[k], z.name, z.b, z.h, if an { "füllt ihn" } else { "als Fenster" }));
    let _ = andere;
    Ok(())
}

const NAME: [&str; 2] = ["Bild", "Bild 2"];

/// Legt ein Bild auf Bildschirm `i`. Liegt dort schon das andere, tauschen die beiden ihre Plätze.
fn umlegen(app: &AppHandle, k: usize, i: Option<usize>, an: bool) -> Result<(), String> {
    let a = app.clone();
    let l = on_main(app, move || lage_(&a)).ok_or("App antwortet nicht")?;
    legen(app, k, i, an)?;
    let (hier, dort, dort_voll) = if k == EINS { (l.bild.filter(|_| l.voll), l.aus, l.aus_voll) } else { (l.aus.filter(|_| l.aus_voll), l.bild, l.voll) };
    let nr = i.or(if k == EINS { l.bild } else { l.aus });
    if !an || !dort_voll || dort != nr {
        return Ok(());
    }
    match platz(hier, nr, &l.schirme) {
        Some(f) => legen(app, 1 - k, Some(f), true),
        // Kein zweiter Beamer da: Das andere Bild läuft als Fenster auf dem Laptop weiter
        None => legen(app, 1 - k, l.schirme.iter().position(|s| s.eigen), false),
    }
}

/// Wohin mit einem Bild, wenn `besetzt` schon vergeben ist? Am liebsten auf `gern`, sonst auf den ersten freien Beamer.
fn platz(gern: Option<usize>, besetzt: Option<usize>, l: &[Schirm]) -> Option<usize> {
    gern.filter(|g| Some(*g) != besetzt && *g < l.len()).or_else(|| l.iter().enumerate().position(|(i, s)| !s.eigen && Some(i) != besetzt))
}

/// Das Kontrollfenster gehört nie auf einen Bildschirm mit Bild, solange es einen anderen gibt.
fn daneben(app: &AppHandle, bilder: &[Option<usize>], l: &[Schirm]) {
    let Some(u) = ui(app) else { return };
    let besetzt: Vec<Schirm> = bilder.iter().flatten().filter_map(|i| l.get(*i).cloned()).collect();
    let frei = l.iter().enumerate().filter(|(i, _)| !bilder.contains(&Some(*i))).map(|(_, s)| s);
    let ziel = frei.clone().find(|s| s.eigen).or_else(|| frei.clone().next()).cloned();
    on_main(app, move || {
        let r = rahmen(&u);
        if let Some(s) = ziel.filter(|_| besetzt.iter().any(|a| a.enthaelt(r[0] + r[2] / 2.0, r[1] + r[3] / 2.0))) {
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

/// Welche Bildschirme füllt gerade ein Bild?
fn gefuellt(l: &Lage) -> [Option<usize>; 2] {
    [l.bild.filter(|_| l.voll), l.aus.filter(|_| l.aus_voll)]
}

/// Das Fenster, an dem Dialoge hängen: das Kontrollfenster, ohne ein solches das Bildfenster.
/// Liegt das Kontrollfenster auf einem Beamer, den ein Bild füllt, kommt es vorher herüber. Auf einem Beamer geht nie ein Dialog auf.
pub fn bedienung(app: &AppHandle) -> Result<WebviewWindow, String> {
    let a = app.clone();
    let l = on_main(app, move || lage_(&a)).unwrap_or_default();
    let b = beamer(&l);
    if let Some(u) = ui(app) {
        daneben(app, &b, &l.schirme);
        return Ok(u);
    }
    if b[EINS].is_some() && l.schirme.len() > 1 {
        return Err("Bitte zuerst das Kontrollfenster öffnen (Taste W)".into());
    }
    app.get_webview_window("main").ok_or_else(|| "kein Fenster".into())
}

/// Beamer, die gerade ein Bild füllt. Der eigene Bildschirm des Rechners zählt nicht dazu.
fn beamer(l: &Lage) -> [Option<usize>; 2] {
    gefuellt(l).map(|i| i.filter(|i| l.schirme.get(*i).is_some_and(|s| !s.eigen)))
}

/// Ein Dialog ohne Fenster (Dateiauswahl der Web-Ansicht) ginge auf einem Beamer auf: Wohin stattdessen?
/// `bilder` sind die Rahmen der Bilder, die ihren Bildschirm füllen. Ergebnis: linke obere Ecke.
#[cfg_attr(not(target_os = "macos"), allow(dead_code))]
fn ausweichen(r: [f64; 4], bilder: &[[f64; 4]], schirme: &[Schirm]) -> Option<[f64; 2]> {
    let auf = |r: &[f64; 4]| schirme.iter().position(|s| s.enthaelt(r[0] + r[2] / 2.0, r[1] + r[3] / 2.0));
    let besetzt: Vec<usize> = bilder.iter().filter_map(auf).filter(|i| !schirme[*i].eigen).collect();
    if !besetzt.contains(&auf(&r)?) {
        return None;
    }
    let frei = schirme.iter().enumerate().filter(|(i, _)| !besetzt.contains(i)).map(|(_, s)| s);
    let s = frei.clone().find(|s| s.eigen).or_else(|| frei.clone().next())?;
    Some([s.x + ((s.b - r[2]) / 2.0).max(0.0), s.y + ((s.h - r[3]) / 3.0).max(0.0)])
}

/// Liegt dieses Bedienfenster auf einem Bild, obwohl ein anderer Bildschirm frei wäre? Nur auf dem Haupt-Thread.
pub fn verdeckt_bild(app: &AppHandle, w: &WebviewWindow) -> bool {
    let (l, r) = (lage_(app), rahmen(w));
    let g = gefuellt(&l);
    let liegt = l.schirme.iter().position(|s| s.enthaelt(r[0] + r[2] / 2.0, r[1] + r[3] / 2.0));
    g.contains(&liegt) && liegt.is_some() && (0..l.schirme.len()).any(|i| !g.contains(&Some(i)))
}

/// Ein Bedienfenster hinlegen: wo es zuletzt lag, sonst mitten auf den Bildschirm des Kontrollfensters, nie auf ein Bild, solange ein anderer Bildschirm frei ist. Nur auf dem Haupt-Thread.
pub fn hinlegen(app: &AppHandle, w: &WebviewWindow, lag: Option<[f64; 4]>) {
    let l = lage_(app);
    if let Some(r) = hinlegen_(&l, rahmen(w), lag) {
        setze(w, r);
    }
}

fn hinlegen_(l: &Lage, jetzt: [f64; 4], lag: Option<[f64; 4]>) -> Option<[f64; 4]> {
    let g = gefuellt(l);
    let frei = |i: &usize| !g.contains(&Some(*i));
    let alt = lag.and_then(|r| l.schirme.iter().position(|s| s.enthaelt(r[0] + r[2] / 2.0, r[1] + r[3] / 2.0))).filter(frei);
    let i = alt
        .or(l.ui.filter(frei))
        .or_else(|| l.schirme.iter().position(|s| s.eigen).filter(frei))
        .or_else(|| (0..l.schirme.len()).find(frei))
        .or(l.bild)
        .unwrap_or(0);
    let s = l.schirme.get(i)?;
    let r = lag.unwrap_or(jetzt);
    let (b, h) = (r[2].min(s.b - 20.0), r[3].min(s.h - 60.0));
    let (x, y) = if alt.is_some() { (r[0], r[1]) } else { (s.x + (s.b - b) / 2.0, s.y + (s.h - h) / 2.0) };
    Some([x.clamp(s.x, s.x + s.b - b), y.clamp(s.y, s.y + s.h - h), b, h])
}

/// Beim Sperren: Bild und Kontrollfenster auf verschiedene Bildschirme bringen.
pub fn trennen(app: &AppHandle) {
    let a = app.clone();
    if let Some(l) = on_main(app, move || lage_(&a)) {
        if l.bild.is_some() && l.schirme.len() > 1 {
            daneben(app, &[l.bild, l.aus.filter(|_| l.aus_voll)], &l.schirme);
        }
    }
}

#[tauri::command(async)]
pub fn bild_auf(app: AppHandle, schirm: Option<usize>, voll: bool) -> Result<(), String> {
    if lock::LOCKED.load(Ordering::SeqCst) {
        return Err("gesperrt".into());
    }
    umlegen(&app, EINS, schirm, voll)
}

// ---------- Zweiter Beamer ----------

/// Die Web-App öffnet gleich das Fenster für Beamer 2: Das nächste neue Fenster ist dann kein Kontrollfenster.
static KOMMT: Mutex<Option<std::time::Instant>> = Mutex::new(None);

#[tauri::command]
pub fn aus_an(an: bool) {
    *auf(&KOMMT) = an.then(std::time::Instant::now);
}

pub fn aus_kommt() -> bool {
    auf(&KOMMT).take().is_some_and(|t| t.elapsed() < Duration::from_secs(8))
}

/// Bild 2 läuft: Ältere Fenster von Beamer 2 (von vor einem Absturz des Web-Teils) gehören zu keiner Seite mehr.
#[tauri::command(async)]
pub fn aus_da(app: AppHandle) {
    let mut l = reihe(&app, "aus-");
    l.pop();
    for w in l {
        let _ = w.destroy();
    }
}

#[tauri::command(async)]
pub fn aus_weg(app: AppHandle) {
    VOLL[ZWEI].store(false, Ordering::SeqCst);
    *auf(&ZIEL[ZWEI]) = None;
    *auf(&WARTET[ZWEI]) = None;
    for w in reihe(&app, "aus-") {
        let _ = w.destroy();
    }
    notiz("Bild 2 ist aus");
}

/// Bild 2 auf einen Bildschirm legen. Ohne Angabe: auf den gemerkten (`name`), sonst auf den ersten Beamer, auf dem nicht schon Bild 1 liegt.
/// Antwort: Name des Bildschirms, oder leer, wenn keiner frei ist (dann bleibt es ein Fenster auf dem Laptop).
#[tauri::command(async)]
pub fn aus_auf(app: AppHandle, schirm: Option<usize>, voll: bool, name: Option<String>) -> Result<String, String> {
    if lock::LOCKED.load(Ordering::SeqCst) {
        return Err("gesperrt".into());
    }
    let a = app.clone();
    let l = on_main(&app, move || lage_(&a)).ok_or("App antwortet nicht")?;
    if !l.aus_da {
        return Err("Beamer 2 ist aus".into());
    }
    let eins = l.bild.filter(|_| l.voll);
    let i = schirm.or_else(|| {
        let gern = name.and_then(|n| l.schirme.iter().position(|s| s.name == n)).or(l.aus.filter(|i| l.aus_voll || !l.schirme[*i].eigen));
        platz(gern, eins, &l.schirme)
    });
    match i {
        Some(i) => {
            umlegen(&app, ZWEI, Some(i), voll)?;
            Ok(l.schirme.get(i).map(|s| s.name.clone()).unwrap_or_default())
        }
        None => {
            legen(&app, ZWEI, l.schirme.iter().position(|s| s.eigen), false)?;
            daneben(&app, &[eins], &l.schirme);
            Ok(String::new())
        }
    }
}

#[tauri::command(async)]
pub fn aus_anstoss(app: AppHandle, stark: bool) {
    notiz(if stark { "Bild 2: Bildtakt kräftig angestoßen" } else { "Bild 2: Bildtakt angestoßen" });
    anstoss(&app, ZWEI, stark);
}

/// Macht WebKit klar, dass sich der Bildschirm geändert hat: Es fordert dann seinen Bildtakt neu an. `stark`: dazu die Größe kurz um einen Punkt ändern.
/// Das jeweils andere Bild bleibt dabei unberührt.
fn anstoss(app: &AppHandle, k: usize, stark: bool) {
    #[cfg(target_os = "macos")]
    {
        let a = app.clone();
        on_main(app, move || {
            for (l, w) in a.webview_windows() {
                if l.starts_with("aus-") == (k == ZWEI) && !l.starts_with(crate::editor::VOR) {
                    mac::anstoss(&w, stark);
                }
            }
        });
    }
    #[cfg(not(target_os = "macos"))]
    let _ = (app, k, stark);
}

#[tauri::command(async)]
pub fn bild_anstoss(app: AppHandle, stark: bool) {
    notiz(if stark { "Bildtakt kräftig angestoßen" } else { "Bildtakt angestoßen" });
    anstoss(&app, EINS, stark);
}

/// „Bild zurückholen“: egal wo es steckt, wieder sichtbar machen und neu auf seinen Bildschirm legen.
#[tauri::command(async)]
pub fn zurueckholen(app: AppHandle) -> Result<(), String> {
    notiz("„Bild zurückholen“ gedrückt");
    let a = app.clone();
    let l = on_main(&app, move || lage_(&a)).ok_or("App antwortet nicht")?;
    #[cfg(target_os = "macos")]
    on_main(&app, mac::zeigen);
    let ziel = auf(&ZIEL[EINS]).clone();
    let zwei = auf(&ZIEL[ZWEI]).clone().and_then(|z| finde(&z, &l.schirme)).filter(|_| l.aus_voll);
    // Gewünschter Bildschirm, sonst der erste, der nicht der Laptop ist, sonst wo es liegt
    let i = ziel.and_then(|z| finde(&z, &l.schirme)).or_else(|| (l.ui.is_some() || voll()).then(|| platz(None, zwei, &l.schirme)).flatten()).or(l.bild).unwrap_or(0);
    let an = voll() || l.schirme.get(i).is_some_and(|s| !s.eigen);
    legen(&app, EINS, Some(i), an)?;
    anstoss(&app, EINS, true);
    if let Some(z) = zwei {
        legen(&app, ZWEI, Some(z), true)?;
        anstoss(&app, ZWEI, true);
    }
    Ok(())
}

/// Bringt „bild“, „ui“ oder „ed“ (Controller-Editor) nach vorn.
#[tauri::command(async)]
pub fn vorn(app: AppHandle, was: String) {
    if lock::LOCKED.load(Ordering::SeqCst) {
        return;
    }
    if was != "ed" {
        return holen(&app, was == "bild");
    }
    if let Some(w) = crate::editor::fenster(&app) {
        on_main(&app, move || {
            let _ = w.unminimize();
            let _ = w.show();
            let _ = w.set_focus();
        });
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
    if !VOLL[EINS].swap(false, Ordering::SeqCst) {
        return;
    }
    *auf(&ZIEL[EINS]) = None;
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
    if l.aus_da {
        t += &format!(" | Bild 2 auf {}{}{}{}", wo(l.aus), if l.aus_voll { " (füllt)" } else { "" }, if l.aus_sichtbar { "" } else { ", nicht sichtbar" }, if l.aus_klein { ", im Dock" } else { "" });
        if let Some(n) = &l.aus_wartet {
            t += &format!(", wartet auf „{n}“");
        }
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
        let (mut alt, mut stumm) = (Lage::default(), 0u32);
        let mut w = [Wacht::default(), Wacht::default()];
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
            // Jedes Bild für sich: Fällt ein Beamer aus, bleibt der andere unberührt
            for (k, w) in w.iter_mut().enumerate() {
                w.schau(&app, k, &l);
            }
        }
    });
}

/// Was sich der Beobachter je Bild merkt.
struct Wacht {
    gleich: u32,
    letzt: Tun,
    /// Womit das letzte Neulegen begann. Sieht es danach genauso aus, liegt das Bild so gut, wie es hier geht
    vor: Option<(Schirm, [f64; 4])>,
    fehl: u32,
}

impl Default for Wacht {
    fn default() -> Self {
        Wacht { gleich: 0, letzt: Tun::Nichts, vor: None, fehl: 0 }
    }
}

impl Wacht {
    fn schau(&mut self, app: &AppHandle, k: usize, l: &Lage) {
        if !VOLL[k].load(Ordering::SeqCst) || k == ZWEI && !l.aus_da || GERADE.load(Ordering::SeqCst) {
            self.gleich = 0;
            return;
        }
        let ziel = auf(&ZIEL[k]).clone();
        let wartet = auf(&WARTET[k]).is_some();
        // Wer die App im laufenden Betrieb von Hand ausblendet, meint das ernst, außer im Live-Modus
        let mut m = l.clone();
        if k == ZWEI {
            m.klein = l.aus_klein;
        }
        if !LIVE.load(Ordering::SeqCst) && !lock::LOCKED.load(Ordering::SeqCst) {
            (m.klein, m.versteckt) = (false, false);
        }
        let r = *auf(&RAHMEN[k]);
        let mut t = plan(ziel.as_ref(), wartet, &m, r);
        if let (Tun::Legen(i), false, Some((s, q))) = (t, wartet || m.klein || m.versteckt, &self.vor) {
            if *s == l.schirme[i] && (0..4).all(|k| (q[k] - r[k]).abs() < 2.0) {
                t = Tun::Nichts;
            }
        }
        self.gleich = if t == self.letzt { self.gleich + 1 } else { 0 };
        self.letzt = t;
        match t {
            Tun::Nichts => self.fehl = 0,
            Tun::Weg => {
                // Ein neuer Ausfall zählt nicht zu den Fehlversuchen davor (Wackelkontakt am Kabel)
                self.fehl = 0;
                self.vor = None;
                let n = ziel.map(|z| z.name).unwrap_or_default();
                notiz(&format!("Bildschirm „{n}“ ist weg: {} läuft weiter und wartet auf ihn", NAME[k]));
                *auf(&WARTET[k]) = Some(n);
                if !lock::LOCKED.load(Ordering::SeqCst) {
                    holen(app, false);
                }
            }
            // Erst nach zwei ruhigen Sekunden: Beim Einstecken ordnet macOS mehrmals um
            Tun::Legen(i) if faellig(self.fehl, self.gleich) => {
                self.fehl += 1;
                notiz(&format!("{} wird neu auf „{}“ gelegt (lag bei {:.0},{:.0} {:.0}×{:.0})", NAME[k], l.schirme[i].name, r[0], r[1], r[2], r[3]));
                self.vor = Some((l.schirme[i].clone(), r));
                #[cfg(target_os = "macos")]
                on_main(app, mac::zeigen);
                if let Err(e) = legen(app, k, Some(i), true) {
                    notiz(&format!("Neu legen ging nicht: {e}"));
                }
                anstoss(app, k, true);
                self.gleich = 0;
            }
            Tun::Legen(_) => {}
        }
    }
}

#[cfg(target_os = "macos")]
pub mod mac {
    use super::Schirm;
    use block2::RcBlock;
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

    /// Dateiauswahl der Web-Ansicht („Clip importieren“, Bilder, Fotos): macOS öffnet sie ohne Fenster dahinter, meist auf dem Bildschirm
    /// des vordersten Fensters. Wäre das ein Beamer, rückt sie sofort auf den freien Bildschirm. Einmal beim Start, nur auf dem Haupt-Thread.
    pub fn dialoge_bewachen() {
        let _ = exception::catch(AssertUnwindSafe(|| unsafe {
            let b = RcBlock::new(|n: *mut AnyObject| {
                let _ = exception::catch(AssertUnwindSafe(|| {
                    let w: *mut AnyObject = msg_send![n, object];
                    herueber(w);
                }));
            });
            let c: *mut AnyObject = msg_send![class!(NSNotificationCenter), defaultCenter];
            let k: *mut AnyObject = msg_send![class!(NSString), stringWithUTF8String: c"NSWindowDidBecomeKeyNotification".as_ptr()];
            let nichts: *mut AnyObject = std::ptr::null_mut();
            let o: *mut AnyObject = msg_send![c, addObserverForName: k, object: nichts, queue: nichts, usingBlock: &*b];
            let _: *mut AnyObject = msg_send![o, retain];
        }));
    }

    unsafe fn herueber(w: *mut AnyObject) {
        if w.is_null() {
            return;
        }
        let dialog: bool = msg_send![w, isKindOfClass: class!(NSSavePanel)];
        let eltern: *mut AnyObject = msg_send![w, sheetParent];
        if !dialog || !eltern.is_null() {
            return;
        }
        let bilder: Vec<[f64; 4]> = [super::EINS, super::ZWEI].into_iter().filter(|k| super::VOLL[*k].load(super::Ordering::SeqCst)).map(|k| *super::auf(&super::RAHMEN[k])).collect();
        let a = alle();
        let hoch = a.first().map_or(0.0, |q| q.0.h);
        let eingebaut = a.iter().any(|q| q.2);
        let l: Vec<Schirm> = a.iter().enumerate().map(|(i, (r, n, e))| Schirm { name: n.clone(), x: r.x, y: r.y, b: r.b, h: r.h, skala: 1.0, eigen: if eingebaut { *e } else { i == 0 } }).collect();
        let r: Rect = msg_send![w, frame];
        if let Some([x, y]) = super::ausweichen([r.x, hoch - r.y - r.h, r.b, r.h], &bilder, &l) {
            let _: () = msg_send![w, setFrame: Rect { x, y: hoch - y - r.h, ..r }, display: true];
        }
    }

    /// Welche Dialoge zum Laden oder Sichern sind gerade offen? Fenster, an dem sie hängen (leer = frei), und Rahmen. `zu` bricht sie ab.
    #[cfg(feature = "selftest")]
    pub fn dialoge(fenster: &[(String, WebviewWindow)], zu: bool) -> Vec<(String, [f64; 4])> {
        exception::catch(AssertUnwindSafe(|| unsafe {
            let hoch = alle().first().map_or(0.0, |q| q.0.h);
            let a: *mut AnyObject = msg_send![class!(NSApplication), sharedApplication];
            let l: *mut AnyObject = msg_send![a, windows];
            let n: usize = msg_send![l, count];
            let mut o = Vec::new();
            for i in 0..n {
                let w: *mut AnyObject = msg_send![l, objectAtIndex: i];
                let (dialog, da): (bool, bool) = (msg_send![w, isKindOfClass: class!(NSSavePanel)], msg_send![w, isVisible]);
                if !dialog || !da {
                    continue;
                }
                let p: *mut AnyObject = msg_send![w, sheetParent];
                let an = fenster.iter().find(|(_, f)| !p.is_null() && ns(f) == Some(p)).map_or(if p.is_null() { "" } else { "?" }.into(), |(l, _)| l.clone());
                let r: Rect = msg_send![w, frame];
                o.push((an, [r.x, hoch - r.y - r.h, r.b, r.h]));
                if zu {
                    let nichts: *mut AnyObject = std::ptr::null_mut();
                    let _: () = msg_send![w, cancel: nichts];
                }
            }
            o
        }))
        .unwrap_or_default()
    }

    /// Eine freie Dateiauswahl, wie sie die Web-Ansicht öffnet, absichtlich mitten auf diesen Rahmen gelegt.
    #[cfg(feature = "selftest")]
    pub fn freier_dialog(r: [f64; 4]) -> bool {
        exception::catch(AssertUnwindSafe(|| unsafe {
            let hoch = alle().first().map_or(0.0, |q| q.0.h);
            let p: *mut AnyObject = msg_send![class!(NSOpenPanel), openPanel];
            if p.is_null() {
                return false;
            }
            let _: () = msg_send![p, setFrame: Rect { x: r[0] + 200.0, y: hoch - r[1] - r[3] + 200.0, b: 800.0, h: 450.0 }, display: false];
            let b = RcBlock::new(|_: isize| {});
            let _: () = msg_send![p, beginWithCompletionHandler: &*b];
            let _: () = msg_send![p, setFrame: Rect { x: r[0] + 200.0, y: hoch - r[1] - r[3] + 200.0, b: 800.0, h: 450.0 }, display: true];
            let c: *mut AnyObject = msg_send![class!(NSNotificationCenter), defaultCenter];
            let k: *mut AnyObject = msg_send![class!(NSString), stringWithUTF8String: c"NSWindowDidBecomeKeyNotification".as_ptr()];
            let _: () = msg_send![c, postNotificationName: k, object: p];
            true
        }))
        .unwrap_or(false)
    }

    /// Ein Fenster über einem anderen halten: Es geht mit ihm nach vorn, nach hinten und auf andere Bildschirme. Ohne `eltern` steht es wieder für sich.
    pub fn kind(w: &WebviewWindow, eltern: Option<&WebviewWindow>) {
        let Some(k) = ns(w) else { return };
        let p = eltern.and_then(ns);
        unsafe {
            let alt: *mut AnyObject = msg_send![k, parentWindow];
            if !alt.is_null() {
                let _: () = msg_send![alt, removeChildWindow: k];
            }
            if let Some(p) = p {
                // 1 = NSWindowAbove
                let _: () = msg_send![p, addChildWindow: k, ordered: 1isize];
            }
        }
    }

    #[cfg(feature = "selftest")]
    pub fn hat_eltern(w: &WebviewWindow) -> bool {
        ns(w).is_some_and(|k| unsafe {
            let p: *mut AnyObject = msg_send![k, parentWindow];
            !p.is_null()
        })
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

    /// Die Show ist zeitkritisch: macOS darf Zeitgeber nicht bündeln und die App nicht dösen lassen.
    pub fn zeitkritisch() {
        #[cfg(feature = "selftest")]
        if std::env::var_os("RIPPLE_DOESEN").is_some() {
            return; // Vergleichsmessung ohne diese Einstellung
        }
        let _ = exception::catch(AssertUnwindSafe(|| unsafe {
            let p: *mut AnyObject = msg_send![class!(NSProcessInfo), processInfo];
            let r: *mut AnyObject = msg_send![class!(NSString), stringWithUTF8String: c"Live-Bild auf dem Beamer".as_ptr()];
            // NSActivityUserInitiated | NSActivityLatencyCritical
            let a: *mut AnyObject = msg_send![p, beginActivityWithOptions: 0xFF_00FF_FFFFu64, reason: r];
            let _: *mut AnyObject = msg_send![a, retain];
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
    fn editor_liegt_nie_auf_dem_bild() {
        let laptop = s("Laptop", 0.0, 1512.0, 982.0, true);
        let beamer = s("Beamer", 1512.0, 1920.0, 1080.0, false);
        let mut l = Lage { schirme: vec![laptop, beamer], bild: Some(1), voll: true, ui: Some(0), ..Default::default() };
        let neu = [2000.0, 100.0, 1000.0, 600.0];
        // Er ginge auf dem Beamer auf: Er kommt mitten auf den Laptop
        assert_eq!(hinlegen_(&l, neu, None), Some([256.0, 191.0, 1000.0, 600.0]));
        assert_eq!(hinlegen_(&l, neu, Some(neu)), Some([256.0, 191.0, 1000.0, 600.0]));
        // Lag er zuletzt frei, bleibt er genau dort, nur nie über den Rand hinaus
        assert_eq!(hinlegen_(&l, neu, Some([20.0, 40.0, 900.0, 500.0])), Some([20.0, 40.0, 900.0, 500.0]));
        assert_eq!(hinlegen_(&l, neu, Some([700.0, 300.0, 1000.0, 600.0])), Some([512.0, 300.0, 1000.0, 600.0]));
        // Nur der Laptop da, das Bild füllt ihn: Dann eben darüber
        l.schirme.pop();
        (l.bild, l.ui) = (Some(0), None);
        assert_eq!(hinlegen_(&l, neu, None), Some([256.0, 191.0, 1000.0, 600.0]));
        assert_eq!(hinlegen_(&Lage::default(), neu, None), None);
    }

    #[test]
    fn dialoge_nie_auf_dem_beamer() {
        let l = [s("Laptop", 0.0, 1512.0, 982.0, true), s("A", 1512.0, 1920.0, 1080.0, false), s("B", 3432.0, 1920.0, 1080.0, false)];
        let (a, b) = ([1512.0, 0.0, 1920.0, 1080.0], [3432.0, 0.0, 1920.0, 1080.0]);
        let auf_a = [2000.0, 200.0, 800.0, 450.0];
        // Auf dem Beamer: herüber auf den Laptop
        assert_eq!(ausweichen(auf_a, &[a], &l), Some([356.0, 532.0 / 3.0]));
        assert_eq!(ausweichen([4000.0, 200.0, 800.0, 450.0], &[a, b], &l), Some([356.0, 532.0 / 3.0]));
        // Ohne Bild darauf, auf dem Laptop oder wenn das Bild nur den Laptop füllt: bleibt, wo er ist
        assert_eq!(ausweichen(auf_a, &[], &l), None);
        assert_eq!(ausweichen(auf_a, &[b], &l), None);
        assert_eq!(ausweichen([100.0, 100.0, 800.0, 450.0], &[a, b], &l), None);
        assert_eq!(ausweichen([100.0, 100.0, 800.0, 450.0], &[[0.0, 0.0, 1512.0, 982.0]], &l), None);
        // Nur ein Beamer und sonst nichts: kein anderer Platz
        assert_eq!(ausweichen(auf_a, &[a], &l[1..2]), None);
        let voll = Lage { schirme: l.to_vec(), bild: Some(1), voll: true, aus: Some(0), aus_voll: true, ..Default::default() };
        assert_eq!(beamer(&voll), [Some(1), None]);
        assert_eq!(beamer(&Lage { voll: false, ..voll }), [None, None]);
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
    fn zwei_beamer_nie_auf_demselben() {
        let l = [s("Laptop", 0.0, 1512.0, 982.0, true), s("A", 1512.0, 1920.0, 1080.0, false), s("B", 3432.0, 1920.0, 1080.0, false)];
        // Bild 1 auf A: Bild 2 kommt auf B, auch wenn A gewünscht war
        assert_eq!(platz(None, Some(1), &l), Some(2));
        assert_eq!(platz(Some(1), Some(1), &l), Some(2));
        assert_eq!(platz(Some(2), Some(1), &l), Some(2));
        // Tauschen: Bild 2 geht dorthin, wo Bild 1 lag
        assert_eq!(platz(Some(1), Some(2), &l), Some(1));
        // Nur ein Beamer, und der ist belegt: kein Platz, nie auf den Laptop
        assert_eq!(platz(None, Some(1), &l[..2]), None);
        assert_eq!(platz(None, None, &l), Some(1));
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
