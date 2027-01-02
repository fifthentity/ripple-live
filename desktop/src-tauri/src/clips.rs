//! Videos bleiben, wo sie sind: Ein Projekt merkt sich nur ihren Ort.
//!
//! Die Web-App bekommt beim Ziehen oder Laden zwar die Datei, aber nie ihren Ort. Hier wird er herausgefunden:
//! zuerst dort, wo die Datei gerade herkam, dann über Spotlight. Erkannt wird ein Video an seinem „Ausweis“
//! (Größe, dazu Prüfsummen vom Anfang und vom Ende), nicht am Namen: Umbenennen oder Verschieben schadet nicht,
//! und eine fremde Datei mit gleichem Namen wird nie verwechselt.
//!
//! Gesucht wird nur, wenn die Web-App fragt: nach dem Laden, beim Sichern und beim Öffnen. Nie während der Show.

use std::{
    fs,
    io::{Read, Seek, SeekFrom},
    path::{Path, PathBuf},
};

use serde::{Deserialize, Serialize};
use tauri::{ipc::Response, AppHandle};

/// So viel vom Anfang und vom Ende geht in den Ausweis ein.
const RAND: u64 = 65_536;

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct Ausweis {
    groesse: u64,
    kopf: u32,
    ende: u32,
}

impl Ausweis {
    /// So steht er vorn in einer Render-Datei.
    pub fn text(&self) -> String {
        serde_json::to_string(self).unwrap_or_default()
    }

    #[cfg(test)]
    pub fn neu(groesse: u64, kopf: u32, ende: u32) -> Self {
        Self { groesse, kopf, ende }
    }
}

#[derive(Deserialize, Clone, Debug)]
pub struct Gesucht {
    #[serde(default)]
    pfad: String,
    #[serde(default)]
    name: String,
    #[serde(flatten)]
    a: Ausweis,
}

fn ist_video(p: &Path) -> bool {
    p.extension()
        .and_then(|e| e.to_str())
        .map(str::to_ascii_lowercase)
        .is_some_and(|e| matches!(e.as_str(), "mp4" | "m4v" | "mov" | "webm" | "mkv"))
}

/// Dieselbe Prüfsumme wie in einer ZIP-Datei (und in der Web-App).
fn crc32(b: &[u8]) -> u32 {
    !b.iter().fold(!0u32, |mut c, x| {
        c ^= u32::from(*x);
        for _ in 0..8 {
            c = if c & 1 != 0 { 0xEDB8_8320 ^ (c >> 1) } else { c >> 1 };
        }
        c
    })
}

fn ausweis(p: &Path) -> std::io::Result<Ausweis> {
    let mut f = fs::File::open(p)?;
    let groesse = f.metadata()?.len();
    let mut b = Vec::new();
    f.by_ref().take(RAND).read_to_end(&mut b)?;
    let kopf = crc32(&b);
    b.clear();
    f.seek(SeekFrom::Start(groesse.saturating_sub(RAND)))?;
    f.take(RAND).read_to_end(&mut b)?;
    Ok(Ausweis { groesse, kopf, ende: crc32(&b) })
}

/// Ist das genau dieses Video? Die Größe entscheidet fast immer schon, dann wird gar nicht erst gelesen.
fn passt(p: &Path, a: &Ausweis) -> bool {
    ist_video(p) && fs::metadata(p).is_ok_and(|m| m.is_file() && m.len() == a.groesse) && ausweis(p).is_ok_and(|x| x == *a)
}

/// Einen Ordner durchsehen, `tief` Ebenen weit und höchstens `rest` Einträge.
fn im_ordner(d: &Path, a: &Ausweis, tief: u32, rest: &mut u32) -> Option<PathBuf> {
    let mut unter = Vec::new();
    for e in fs::read_dir(d).ok()?.flatten() {
        *rest = rest.checked_sub(1)?;
        let p = e.path();
        if e.file_name().to_string_lossy().starts_with('.') {
            continue;
        }
        if e.file_type().is_ok_and(|t| t.is_dir()) {
            if tief > 0 {
                unter.push(p);
            }
        } else if passt(&p, a) {
            return Some(p);
        }
    }
    unter.iter().find_map(|u| im_ordner(u, a, tief - 1, rest))
}

/// Erst der bekannte Ort, dann das eben Gezogene, dann die Ordner, aus denen zuletzt etwas kam.
fn nahe(g: &Gesucht, gezogen: &[PathBuf], orte: &[PathBuf]) -> Option<PathBuf> {
    let p = PathBuf::from(&g.pfad);
    if p.is_absolute() && passt(&p, &g.a) {
        return Some(p);
    }
    for z in gezogen {
        if passt(z, &g.a) {
            return Some(z.clone());
        }
        if z.is_dir() {
            if let Some(p) = im_ordner(z, &g.a, 4, &mut 4000) {
                return Some(p);
            }
        }
    }
    let name = Path::new(&g.name).file_name();
    if let Some(p) = name.and_then(|n| orte.iter().map(|o| o.join(n)).find(|p| passt(p, &g.a))) {
        return Some(p);
    }
    orte.iter().find_map(|o| im_ordner(o, &g.a, 0, &mut 4000))
}

/// Spotlight kennt die Größe jeder Datei. Eine Frage für alle, höchstens fünf Sekunden, dann geht es ohne weiter.
#[cfg(target_os = "macos")]
fn spotlight(l: &[&Ausweis]) -> Vec<PathBuf> {
    use std::{
        process::{Command, Stdio},
        sync::mpsc,
        thread,
        time::Duration,
    };
    let frage: Vec<String> = l.iter().filter(|a| a.groesse > 0).map(|a| format!("kMDItemFSSize == {}", a.groesse)).collect();
    if frage.is_empty() {
        return Vec::new();
    }
    let Ok(mut c) = Command::new("/usr/bin/mdfind")
        .arg(frage.join(" || "))
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
    else {
        return Vec::new();
    };
    let (tx, rx) = mpsc::channel();
    if let Some(mut aus) = c.stdout.take() {
        thread::spawn(move || {
            let mut b = Vec::new();
            let _ = aus.read_to_end(&mut b);
            let _ = tx.send(String::from_utf8_lossy(&b).into_owned());
        });
    }
    let s = rx.recv_timeout(Duration::from_secs(5)).unwrap_or_default();
    let _ = c.kill();
    let _ = c.wait();
    s.lines().map(PathBuf::from).filter(|p| ist_video(p)).take(400).collect()
}

#[cfg(not(target_os = "macos"))]
fn spotlight(_: &[&Ausweis]) -> Vec<PathBuf> {
    Vec::new()
}

#[cfg(target_os = "macos")]
fn herkunft(app: &AppHandle) -> (Vec<PathBuf>, Vec<PathBuf>) {
    (mac::gezogen(app), mac::zuletzt_geoeffnet())
}

#[cfg(not(target_os = "macos"))]
fn herkunft(_: &AppHandle) -> (Vec<PathBuf>, Vec<PathBuf>) {
    (Vec::new(), Vec::new())
}

/// Wo liegen diese Videos? Für jedes der Ort oder nichts.
#[tauri::command(async)]
pub fn clip_orte(app: AppHandle, liste: Vec<Gesucht>, orte: Vec<String>) -> Vec<Option<String>> {
    let (gezogen, zuletzt) = herkunft(&app);
    let mut o: Vec<PathBuf> = Vec::new();
    for p in zuletzt.into_iter().chain(orte.into_iter().map(PathBuf::from)) {
        if p.is_absolute() && !o.contains(&p) {
            o.push(p);
        }
    }
    let mut l: Vec<Option<PathBuf>> = liste.iter().map(|g| nahe(g, &gezogen, &o)).collect();
    let offen: Vec<&Ausweis> = liste.iter().zip(&l).filter(|(_, p)| p.is_none()).map(|(g, _)| &g.a).collect();
    if !offen.is_empty() {
        let s = spotlight(&offen);
        for (g, p) in liste.iter().zip(l.iter_mut()).filter(|(_, p)| p.is_none()) {
            *p = s.iter().find(|q| passt(q, &g.a)).cloned();
        }
    }
    l.into_iter().map(|p| p.map(|p| p.to_string_lossy().into_owned())).collect()
}

pub fn video(pfad: &str) -> Result<PathBuf, String> {
    let p = PathBuf::from(pfad);
    if p.is_absolute() && ist_video(&p) {
        Ok(p)
    } else {
        Err("Das ist kein Video".into())
    }
}

#[tauri::command(async)]
pub fn clip_ausweis(pfad: String) -> Result<Ausweis, String> {
    ausweis(&video(&pfad)?).map_err(|e| e.to_string())
}

#[tauri::command(async)]
pub fn clip_lesen(pfad: String, start: u64, len: u64) -> Result<Response, String> {
    super::lies_stueck(&video(&pfad)?, start, len).map(Response::new)
}

#[cfg(target_os = "macos")]
pub mod mac {
    use objc2::{class, exception, msg_send, runtime::AnyObject};
    use std::{
        ffi::{c_char, CStr, CString},
        panic::AssertUnwindSafe,
        path::PathBuf,
        sync::mpsc,
        time::Duration,
    };
    use tauri::AppHandle;

    unsafe fn text(s: *mut AnyObject) -> Option<String> {
        if s.is_null() {
            return None;
        }
        let c: *const c_char = msg_send![s, UTF8String];
        (!c.is_null()).then(|| CStr::from_ptr(c).to_string_lossy().into_owned())
    }

    unsafe fn ns(s: &str) -> *mut AnyObject {
        let c = CString::new(s).unwrap_or_default();
        msg_send![class!(NSString), stringWithUTF8String: c.as_ptr()]
    }

    /// Die Zieh-Ablage behält ihren Inhalt bis zum nächsten Ziehen.
    unsafe fn ablage() -> *mut AnyObject {
        msg_send![class!(NSPasteboard), pasteboardWithName: ns("Apple CFPasteboard drag")]
    }

    /// Was zuletzt gezogen wurde (Dateien und Ordner). Geht nur im Hauptfaden.
    pub fn gezogen(app: &AppHandle) -> Vec<PathBuf> {
        let (tx, rx) = mpsc::channel();
        let ok = app.run_on_main_thread(move || {
            let l = exception::catch(AssertUnwindSafe(|| unsafe {
                let mut o = Vec::new();
                let p = ablage();
                if p.is_null() {
                    return o;
                }
                let k: *mut AnyObject = msg_send![class!(NSArray), arrayWithObject: class!(NSURL)];
                let l: *mut AnyObject = msg_send![p, readObjectsForClasses: k, options: std::ptr::null_mut::<AnyObject>()];
                let n: usize = if l.is_null() { 0 } else { msg_send![l, count] };
                for i in 0..n.min(500) {
                    let u: *mut AnyObject = msg_send![l, objectAtIndex: i];
                    let datei: bool = msg_send![u, isFileURL];
                    if datei {
                        // Finder zieht Verweise der Form „file:///.file/id=…“: erst in einen richtigen Pfad umwandeln
                        let f: *mut AnyObject = msg_send![u, filePathURL];
                        let q: *mut AnyObject = if f.is_null() { msg_send![u, path] } else { msg_send![f, path] };
                        o.extend(text(q).map(PathBuf::from));
                    }
                }
                o
            }));
            let _ = tx.send(l.unwrap_or_default());
        });
        if ok.is_err() {
            return Vec::new();
        }
        rx.recv_timeout(Duration::from_millis(1500)).unwrap_or_default()
    }

    /// Der Ordner, der zuletzt im Öffnen-Fenster offen war. Den merkt sich macOS für jede App selbst.
    pub fn zuletzt_geoeffnet() -> Vec<PathBuf> {
        exception::catch(AssertUnwindSafe(|| unsafe {
            let d: *mut AnyObject = msg_send![class!(NSUserDefaults), standardUserDefaults];
            if d.is_null() {
                return Vec::new();
            }
            ["NSNavLastRootDirectory", "NSNavLastCurrentDirectory"]
                .iter()
                .filter_map(|k| {
                    let s: *mut AnyObject = msg_send![d, stringForKey: ns(k)];
                    if s.is_null() {
                        return None;
                    }
                    let s: *mut AnyObject = msg_send![s, stringByExpandingTildeInPath];
                    text(s).map(PathBuf::from).filter(|p| p.is_absolute())
                })
                .collect()
        }))
        .unwrap_or_default()
    }

    /// Selbsttest: so tun, als wäre diese Datei gerade gezogen worden.
    #[cfg(feature = "selftest")]
    pub fn ziehen(app: &AppHandle, pfad: String) -> bool {
        let (tx, rx) = mpsc::channel();
        let _ = app.run_on_main_thread(move || {
            let r = exception::catch(AssertUnwindSafe(|| unsafe {
                let p = ablage();
                let _: isize = msg_send![p, clearContents];
                let u: *mut AnyObject = msg_send![class!(NSURL), fileURLWithPath: ns(&pfad)];
                let l: *mut AnyObject = msg_send![class!(NSArray), arrayWithObject: u];
                let ok: bool = msg_send![p, writeObjects: l];
                ok
            }));
            let _ = tx.send(r.unwrap_or(false));
        });
        rx.recv_timeout(Duration::from_secs(3)).unwrap_or(false)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ordner(n: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("ripple-clips-{n}-{}", std::process::id()));
        fs::create_dir_all(d.join("a/b")).unwrap();
        d
    }

    fn gesucht(p: &Path, name: &str) -> Gesucht {
        Gesucht { pfad: String::new(), name: name.into(), a: ausweis(p).unwrap() }
    }

    #[test]
    fn pruefsumme_wie_im_zip() {
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
        assert_eq!(crc32(b""), 0);
    }

    #[test]
    fn findet_verschobene_und_umbenannte_videos() {
        let d = ordner("finden");
        let v: Vec<u8> = (0..200_000u32).map(|i| (i * 7 % 251) as u8).collect();
        let p = d.join("DJI SONNE ü.MP4");
        fs::write(&p, &v).unwrap();
        let g = gesucht(&p, "DJI SONNE ü.MP4");
        // am bekannten Ort
        assert_eq!(nahe(&Gesucht { pfad: p.to_string_lossy().into(), ..g.clone() }, &[], &[]), Some(p.clone()));
        // nur der Ordner ist bekannt, auch nach dem Umbenennen
        assert_eq!(nahe(&g, &[], &[d.clone()]), Some(p.clone()));
        let q = d.join("Flug.mov");
        fs::rename(&p, &q).unwrap();
        assert_eq!(nahe(&g, &[], &[d.clone()]), Some(q.clone()));
        // gezogen: die Datei selbst oder ein Ordner, in dem sie tiefer liegt
        assert_eq!(nahe(&g, &[q.clone()], &[]), Some(q.clone()));
        let t = d.join("a/b/Flug.mov");
        fs::rename(&q, &t).unwrap();
        assert_eq!(nahe(&g, &[], &[d.clone()]), None);
        assert_eq!(nahe(&g, &[d.clone()], &[]), Some(t.clone()));
        fs::remove_dir_all(&d).unwrap();
    }

    #[test]
    fn verwechselt_nichts() {
        let d = ordner("falsch");
        let mut v = vec![7u8; 150_000];
        let p = d.join("x.mp4");
        fs::write(&p, &v).unwrap();
        let g = gesucht(&p, "x.mp4");
        // gleicher Name, gleiche Größe, anderer Anfang oder anderes Ende
        for i in [10usize, 149_990] {
            v[i] ^= 1;
            fs::write(&p, &v).unwrap();
            assert_eq!(nahe(&g, &[p.clone()], &[d.clone()]), None);
            v[i] ^= 1;
        }
        // richtiger Inhalt, aber kein Video
        fs::write(d.join("x.txt"), &v).unwrap();
        fs::remove_file(&p).unwrap();
        assert_eq!(nahe(&g, &[], &[d.clone()]), None);
        assert!(video("/etc/passwd").is_err() && video("x.mp4").is_err() && video("/a/b.MOV").is_ok());
        fs::remove_dir_all(&d).unwrap();
    }

    #[test]
    fn kleine_dateien_und_grenzen() {
        let d = ordner("klein");
        let p = d.join("k.webm");
        fs::write(&p, b"kurz").unwrap();
        let a = ausweis(&p).unwrap();
        assert_eq!((a.groesse, a.kopf, a.ende), (4, crc32(b"kurz"), crc32(b"kurz")));
        // Der Ordner darf groß sein: Nach der Grenze wird aufgehört statt ewig gesucht
        assert_eq!(im_ordner(&d, &Ausweis { groesse: 1, kopf: 0, ende: 0 }, 4, &mut 1), None);
        fs::remove_dir_all(&d).unwrap();
    }
}
