// Protokoll: Was die App tut und was schiefgeht, steht in einer Datei auf diesem Mac (~/Library/Logs/…). Nichts davon verlässt den Rechner von selbst.
use std::{
    fs::{self, File, OpenOptions},
    io::{Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
    sync::Mutex,
    time::{SystemTime, UNIX_EPOCH},
};
use tauri::{AppHandle, Manager};

const GROSS: u64 = 3 << 20;
static ORT: Mutex<Option<PathBuf>> = Mutex::new(None);
static DATEI: Mutex<Option<File>> = Mutex::new(None);

/// Sekunden seit 1970 als „2026-12-26 23:59:59“ (UTC).
fn zeit(s: u64) -> String {
    let (t, r) = (s / 86400, s % 86400);
    let z = t as i64 + 719_468;
    let e = z.div_euclid(146_097);
    let d = z.rem_euclid(146_097);
    let y = (d - d / 1460 + d / 36_524 - d / 146_096) / 365;
    let n = d - (365 * y + y / 4 - y / 100);
    let m = (5 * n + 2) / 153;
    let (tag, monat) = (n - (153 * m + 2) / 5 + 1, if m < 10 { m + 3 } else { m - 9 });
    format!("{:04}-{monat:02}-{tag:02} {:02}:{:02}:{:02}", y + e * 400 + i64::from(monat <= 2), r / 3600, r / 60 % 60, r % 60)
}

fn schreiben(ort: &Path, datei: &mut Option<File>, text: &str) -> std::io::Result<()> {
    if datei.is_none() {
        *datei = Some(OpenOptions::new().create(true).append(true).open(ort)?);
    }
    let Some(f) = datei else { return Ok(()) };
    f.write_all(text.as_bytes())?;
    if f.metadata()?.len() > GROSS {
        // Drei Dateien zu je drei Megabyte, das reicht für viele Nächte
        *datei = None;
        let alt = |n: u8| ort.with_extension(format!("{n}.log"));
        let _ = fs::rename(alt(1), alt(2));
        fs::rename(ort, alt(1))?;
    }
    Ok(())
}

fn dazu(text: &str) {
    let ort = ORT.lock().unwrap_or_else(|e| e.into_inner()).clone();
    let Some(ort) = ort else { return };
    let mut d = DATEI.lock().unwrap_or_else(|e| e.into_inner());
    if schreiben(&ort, &mut d, text).is_err() {
        *d = None;
    }
}

/// Eine Zeile aus dem nativen Teil.
pub fn notiz(text: &str) {
    let s = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs());
    eprintln!("{text}");
    dazu(&format!("{} UTC  [App] {text}\n", zeit(s)));
}

pub fn start(app: &AppHandle, absturz: bool) {
    if let Ok(d) = app.path().app_log_dir() {
        let _ = fs::create_dir_all(&d);
        *ORT.lock().unwrap_or_else(|e| e.into_inner()) = Some(d.join("ripple-live.log"));
    }
    notiz(&format!(
        "===== Start {} · {} {} · {}",
        app.package_info().version,
        std::env::consts::OS,
        std::env::consts::ARCH,
        if absturz { "letztes Mal NICHT ordentlich beendet" } else { "letztes Mal ordentlich beendet" }
    ));
    let vorher = std::panic::take_hook();
    std::panic::set_hook(Box::new(move |p| {
        notiz(&format!("Interner Fehler: {p}"));
        vorher(p);
    }));
}

/// Zeilen der Web-App. Sie bringen ihre Uhrzeit schon mit.
#[tauri::command(async)]
pub fn protokoll(zeilen: Vec<String>) {
    let mut t = String::new();
    for z in zeilen.iter().take(500) {
        t.extend(z.chars().take(2000).map(|c| if c == '\n' { ' ' } else { c }));
        t.push('\n');
    }
    dazu(&t);
}

/// Das Ende des Protokolls, höchstens `kb` Kilobyte, dazu Absturzberichte von macOS (nur Name und Alter).
#[tauri::command(async)]
pub fn protokoll_lesen(app: AppHandle, kb: u64) -> String {
    let Some(ort) = ORT.lock().unwrap_or_else(|e| e.into_inner()).clone() else { return String::new() };
    let mut out = String::new();
    for p in [ort.with_extension("1.log"), ort] {
        let Ok(mut f) = File::open(p) else { continue };
        let l = f.metadata().map_or(0, |m| m.len());
        let _ = f.seek(SeekFrom::Start(l.saturating_sub(kb.min(4096) << 10)));
        let mut b = Vec::new();
        let _ = f.read_to_end(&mut b);
        out.push_str(&String::from_utf8_lossy(&b));
    }
    let max = (kb.min(4096) << 10) as usize;
    if out.len() > max {
        let mut n = out.len() - max;
        while !out.is_char_boundary(n) {
            n += 1;
        }
        out.drain(..n);
    }
    let berichte = app.path().home_dir().map(|h| h.join("Library/Logs/DiagnosticReports")).ok();
    for e in berichte.iter().filter_map(|d| fs::read_dir(d).ok()).flatten().flatten() {
        let n = e.file_name().to_string_lossy().into_owned();
        let k = n.to_lowercase();
        let alt = e.metadata().and_then(|m| m.modified()).ok().and_then(|t| t.elapsed().ok()).map_or(u64::MAX, |d| d.as_secs());
        if alt < 3 * 86400 && (k.starts_with("ripple") || k.starts_with("com.apple.webkit") || k.starts_with("windowserver")) {
            out.push_str(&format!("[macOS] Absturzbericht {n}, vor {} min\n", alt / 60));
        }
    }
    out
}

/// Ordner mit den Protokollen im Finder zeigen.
#[tauri::command(async)]
pub fn protokoll_zeigen() -> Result<(), String> {
    let ort = ORT.lock().unwrap_or_else(|e| e.into_inner()).clone().ok_or("kein Protokoll")?;
    #[cfg(target_os = "macos")]
    let r = std::process::Command::new("open").arg("-R").arg(&ort).spawn();
    #[cfg(target_os = "windows")]
    let r = std::process::Command::new("explorer").arg(ort.parent().unwrap_or(&ort)).spawn();
    #[cfg(all(unix, not(target_os = "macos")))]
    let r = std::process::Command::new("xdg-open").arg(ort.parent().unwrap_or(&ort)).spawn();
    r.map(|_| ()).map_err(|e| e.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn uhrzeit() {
        assert_eq!(zeit(0), "1970-01-01 00:00:00");
        assert_eq!(zeit(951_782_400), "2000-02-29 00:00:00");
        assert_eq!(zeit(1_798_329_599), "2026-12-26 23:59:59");
        assert_eq!(zeit(1_772_323_199), "2026-02-28 23:59:59");
    }

    #[test]
    fn wechselt_die_datei() {
        let d = std::env::temp_dir().join(format!("ripple-log-{}", std::process::id()));
        fs::create_dir_all(&d).unwrap();
        let (p, mut f) = (d.join("ripple-live.log"), None);
        schreiben(&p, &mut f, &"x".repeat(GROSS as usize + 1)).unwrap();
        schreiben(&p, &mut f, "neu\n").unwrap();
        assert_eq!(fs::read_to_string(&p).unwrap(), "neu\n");
        assert_eq!(fs::metadata(d.join("ripple-live.1.log")).unwrap().len(), GROSS + 1);
        fs::remove_dir_all(&d).unwrap();
    }
}
