// „Mit Worten“: Bilder aus einem Satz, gemalt auf diesem Rechner. Das Bildmodell (rund 2,1 GB) kommt einmal auf Klick dazu,
// danach braucht es kein Internet mehr. Nie im Live-Modus und nie bei laufender Aufnahme: Die Grafikkarte gehört der Show.
use crate::{
    worte_maler::{Auftrag, Maler},
    worte_wache::Wache,
    LIVE, RECORDING,
};
use candle_core::Device;
use futures_util::StreamExt;
use serde::Serialize;
use sha2::{Digest, Sha256};
use std::{
    fs,
    io::{Read, Write},
    path::{Path, PathBuf},
    sync::{
        atomic::{AtomicBool, AtomicU64, AtomicU8, AtomicUsize, Ordering::SeqCst},
        Mutex,
    },
};
use tauri::{ipc::Response, AppHandle, Manager};

const ORDNER: &str = "modelle/mit-worten-1";
/// Name, feste Fassung der Datei, Größe, Prüfsumme
const DATEIEN: [(&str, &str, u64, &str); 7] = [
    ("unet.safetensors", "Lykon/dreamshaper-8/resolve/a7e52b98680b1ba8ff7bce97c7f9f2e2e5337917/unet/diffusion_pytorch_model.fp16.safetensors", 1719125304, "ac0a7f112b9485d3e0c492fad89891ba82c60d7b09653bf5083b5a2b592828f3"),
    ("text.safetensors", "Lykon/dreamshaper-8/resolve/a7e52b98680b1ba8ff7bce97c7f9f2e2e5337917/text_encoder/model.fp16.safetensors", 246144152, "fda1f312e49f667179f53878e6ac717d8f37d6119cc5adb76fba88895b94d0a7"),
    ("lcm.safetensors", "latent-consistency/lcm-lora-sdv1-5/resolve/cf2fced511dbe7e26c8d1d397e728fbab875db4b/pytorch_lora_weights.safetensors", 134621556, "8f90d840e075ff588a58e22c6586e2ae9a6f7922996ee6649a7f01072333afe4"),
    ("wache.safetensors", "Marqo/nsfw-image-detection-384/resolve/0c26ec22111b83f106d72a55f611ec35962bcb65/model.safetensors", 22404720, "6bf2e0f64a1d20169736c2836e3a787b12379fdc08ba87f7d94a7a3d58eeefce"),
    ("taesd.safetensors", "madebyollin/taesd/resolve/614f76814bbe30edbe2e627ace1c2234c81a2c0e/taesd_decoder.safetensors", 4895612, "f0fb51dd10d41c26612c070fa0b52ea0215a5ff90792134b4971109dd713c019"),
    ("vocab.json", "stable-diffusion-v1-5/stable-diffusion-v1-5/resolve/451f4fe16113bff5a5d2269ed5ad43b0592e9a14/tokenizer/vocab.json", 1059962, "e089ad92ba36837a0d31433e555c8f45fe601ab5c221d4f607ded32d9f7a4349"),
    ("merges.txt", "stable-diffusion-v1-5/stable-diffusion-v1-5/resolve/451f4fe16113bff5a5d2269ed5ad43b0592e9a14/tokenizer/merges.txt", 524619, "9fd691f7c8039210e0fced15865466c65820d09b63988b0174bfe25de299051a"),
];
/// Ab hier gilt ein Bild als anstößig und wird verworfen (0…1). Harmlose Bilder liegen um 0,05.
const WACHE: f32 = 0.35;
/// Steht bei jedem Bild in der Verbotsliste
const NIE: &str = "person, people, face, portrait, body, nude, nsfw, text, letters, watermark, logo, frame, border, blurry, lowres";

static ART: AtomicU8 = AtomicU8::new(0); // 0 nichts · 1 lädt · 2 malt
static STOPP: AtomicBool = AtomicBool::new(false);
static GELADEN: AtomicU64 = AtomicU64::new(0);
static SCHRITT: AtomicUsize = AtomicUsize::new(0);
static MALER: Mutex<Option<(Maler, Wache)>> = Mutex::new(None);

#[derive(Serialize)]
pub struct Stand {
    da: bool,
    gesamt: u64,
    geladen: u64,
    art: u8,
    schritt: usize,
}

/// Nur einer arbeitet: Der Wächter gibt den Platz auch bei Fehlern wieder frei.
struct Platz;
impl Platz {
    fn nehmen(art: u8) -> Result<Self, String> {
        show()?;
        ART.compare_exchange(0, art, SeqCst, SeqCst)
            .map_err(|_| "!Ripple arbeitet noch am vorigen Bild.")?;
        STOPP.store(false, SeqCst);
        Ok(Self)
    }
}
impl Drop for Platz {
    fn drop(&mut self) {
        ART.store(0, SeqCst);
    }
}

fn show() -> Result<(), String> {
    if LIVE.load(SeqCst) || RECORDING.load(SeqCst) {
        return Err("!Im Live-Modus und bei laufender Aufnahme wird nicht gemalt.".into());
    }
    Ok(())
}
fn weiter() -> bool {
    !STOPP.load(SeqCst) && show().is_ok()
}

fn ordner(app: &AppHandle) -> Result<PathBuf, String> {
    app.path()
        .app_data_dir()
        .map(|d| d.join(ORDNER))
        .map_err(|e| e.to_string())
}
fn groesse(p: &Path) -> u64 {
    fs::metadata(p).map(|m| m.len()).unwrap_or(0)
}
fn fertig(d: &Path) -> bool {
    DATEIEN.iter().all(|(n, _, g, _)| groesse(&d.join(n)) == *g)
}
fn gesamt() -> u64 {
    DATEIEN.iter().map(|x| x.2).sum()
}

#[tauri::command]
pub fn worte_stand(app: AppHandle) -> Result<Stand, String> {
    let d = ordner(&app)?;
    let art = ART.load(SeqCst);
    let geladen = if art == 1 {
        GELADEN.load(SeqCst)
    } else {
        DATEIEN
            .iter()
            .map(|(n, _, g, _)| {
                groesse(&d.join(n))
                    .max(groesse(&d.join(format!("{n}.teil"))))
                    .min(*g)
            })
            .sum()
    };
    Ok(Stand {
        da: fertig(&d),
        gesamt: gesamt(),
        geladen,
        art,
        schritt: SCHRITT.load(SeqCst),
    })
}

#[tauri::command]
pub fn worte_halt() {
    STOPP.store(true, SeqCst);
}

/// Gibt den Speicher der Grafikkarte zurück, ohne jemanden warten zu lassen (Live-Start, längere Pause).
pub fn freigeben() {
    std::thread::spawn(|| {
        let alt = MALER.lock().unwrap_or_else(|e| e.into_inner()).take();
        drop(alt);
    });
}
#[tauri::command]
pub fn worte_frei() {
    freigeben();
}

/// Löscht nur, was „Mit Worten“ selbst geladen hat.
#[tauri::command]
pub async fn worte_weg(app: AppHandle) -> Result<(), String> {
    let _p = Platz::nehmen(1)?;
    GELADEN.store(0, SeqCst);
    freigeben();
    let d = ordner(&app)?;
    for (n, ..) in DATEIEN {
        for f in [d.join(n), d.join(format!("{n}.teil"))] {
            if f.exists() {
                fs::remove_file(&f).map_err(|e| e.to_string())?;
            }
        }
    }
    let _ = fs::remove_dir(&d);
    Ok(())
}

/// Lädt, was noch fehlt. Abgebrochenes geht beim nächsten Klick dort weiter, wo es aufgehört hat.
#[tauri::command]
pub async fn worte_laden(app: AppHandle) -> Result<(), String> {
    let _p = Platz::nehmen(1)?;
    let d = ordner(&app)?;
    fs::create_dir_all(&d).map_err(|e| e.to_string())?;
    let da = |n: &str| groesse(&d.join(n)).max(groesse(&d.join(format!("{n}.teil"))));
    let fehlt = gesamt()
        - DATEIEN
            .iter()
            .map(|(n, _, g, _)| da(n).min(*g))
            .sum::<u64>();
    // Ein Gigabyte Luft bleibt immer: Aufnahmen und Projekte gehen vor
    if crate::disk_free(app.clone()).is_ok_and(|frei| frei < fehlt + 1_000_000_000) {
        return Err(format!(
            "!Zu wenig Platz: Das Bildmodell braucht noch {:.1} GB frei.",
            (fehlt + 1_000_000_000) as f64 / 1e9
        ));
    }
    if rustls::crypto::CryptoProvider::get_default().is_none() {
        #[allow(deprecated)] // genau der, den auch der Updater einsetzt
        let _ = rustls::crypto::ring::default_provider().install_default();
    }
    let netz = reqwest::Client::builder()
        .user_agent("app/1.0")
        .connect_timeout(std::time::Duration::from_secs(20))
        .read_timeout(std::time::Duration::from_secs(40))
        .build()
        .map_err(|e| e.to_string())?;
    let mut vorher = 0;
    for (n, adresse, g, summe) in DATEIEN {
        GELADEN.store(vorher, SeqCst);
        holen(&netz, &d, n, &ort(adresse), g, summe, vorher).await?;
        vorher += g;
    }
    GELADEN.store(vorher, SeqCst);
    Ok(())
}

#[cfg(not(feature = "selftest"))]
fn ort(adresse: &str) -> String {
    format!("https://huggingface.co/{adresse}")
}
#[cfg(feature = "selftest")]
fn ort(adresse: &str) -> String {
    let basis =
        std::env::var("RIPPLE_MODELL_URL").unwrap_or_else(|_| "https://huggingface.co/".into());
    format!("{basis}{adresse}")
}

async fn holen(
    netz: &reqwest::Client,
    d: &Path,
    n: &str,
    adresse: &str,
    g: u64,
    summe: &str,
    vorher: u64,
) -> Result<(), String> {
    let (ziel, teil) = (d.join(n), d.join(format!("{n}.teil")));
    if groesse(&ziel) == g {
        return Ok(());
    }
    let text = |e: std::io::Error| e.to_string();
    let mut da = groesse(&teil);
    if da > g {
        fs::remove_file(&teil).map_err(text)?;
        da = 0;
    }
    let mut pruefer = Sha256::new();
    if da > 0 {
        let mut f = fs::File::open(&teil).map_err(text)?;
        let mut puffer = vec![0; 1 << 20];
        loop {
            let k = f.read(&mut puffer).map_err(text)?;
            if k == 0 {
                break;
            }
            pruefer.update(&puffer[..k]);
        }
    }
    if da < g {
        let mut frage = netz.get(adresse);
        if da > 0 {
            frage = frage.header("Range", format!("bytes={da}-"));
        }
        let antwort = frage.send().await.and_then(|r| r.error_for_status()).map_err(|_| "!Das Bildmodell ist gerade nicht erreichbar. Internet prüfen und noch einmal tippen.")?;
        // Kann der Server nicht fortsetzen, fängt die Datei von vorn an
        if da > 0 && antwort.status().as_u16() != 206 {
            da = 0;
            pruefer = Sha256::new();
        }
        let mut f = fs::OpenOptions::new()
            .create(true)
            .write(true)
            .append(da > 0)
            .truncate(da == 0)
            .open(&teil)
            .map_err(text)?;
        let mut strom = antwort.bytes_stream();
        while let Some(stueck) = strom.next().await {
            if !weiter() {
                return Err("!halt".into());
            }
            let stueck = stueck.map_err(|_| "!Die Verbindung ist abgerissen. Noch einmal tippen: Es geht an derselben Stelle weiter.")?;
            f.write_all(&stueck).map_err(text)?;
            pruefer.update(&stueck);
            da += stueck.len() as u64;
            if da > g {
                break;
            }
            GELADEN.store(vorher + da, SeqCst);
        }
        f.sync_all().map_err(text)?;
    }
    let ist: String = pruefer
        .finalize()
        .iter()
        .map(|b| format!("{b:02x}"))
        .collect();
    if da != g || ist != summe {
        // Zu kurz heißt nur: Verbindung weg, das Stück bleibt. Falscher Inhalt fliegt raus.
        if da < g {
            return Err("!Die Verbindung ist abgerissen. Noch einmal tippen: Es geht an derselben Stelle weiter.".into());
        }
        let _ = fs::remove_file(&teil);
        return Err("!Eine Datei des Bildmodells war beschädigt und wurde verworfen. Bitte noch einmal tippen.".into());
    }
    fs::rename(&teil, &ziel).map_err(text)
}

fn rechner() -> Device {
    #[cfg(target_os = "macos")]
    if let Ok(d) = Device::new_metal(0) {
        return d;
    }
    Device::Cpu
}

#[derive(serde::Deserialize)]
pub struct Wunsch {
    /// Was getippt wurde (nur für den Filter), dazu die englische Fassung für das Modell
    satz: String,
    ja: String,
    nein: String,
    breite: usize,
    hoehe: usize,
    wurf: u64,
    schritte: usize,
    treue: f64,
    dunkel: f64,
}

/// Malt ein Bild. Zurück kommen die reinen RGB-Werte; „!zensur“ heißt: Die Bildwache hat es verworfen.
#[tauri::command]
pub async fn worte_malen(app: AppHandle, w: Wunsch) -> Result<Response, String> {
    filter(&w.satz)?;
    filter(&w.ja)?;
    let platz = Platz::nehmen(2)?;
    let d = ordner(&app)?;
    if !fertig(&d) {
        return Err("!Erst das Bildmodell laden.".into());
    }
    SCHRITT.store(0, SeqCst);
    let r = tauri::async_runtime::spawn_blocking(move || {
        let _platz = platz;
        #[cfg(target_os = "macos")]
        return objc2::rc::autoreleasepool(|_| malen(&d, &w));
        #[cfg(not(target_os = "macos"))]
        malen(&d, &w)
    })
    .await
    .map_err(|e| e.to_string())?;
    r.map(Response::new)
}

fn malen(d: &Path, w: &Wunsch) -> Result<Vec<u8>, String> {
    let text = |e: candle_core::Error| e.to_string();
    let mut m = MALER.lock().unwrap_or_else(|e| e.into_inner());
    if m.is_none() {
        let r = rechner();
        *m = Some((
            Maler::laden(d, &r).map_err(text)?,
            Wache::laden(&d.join("wache.safetensors"), &Device::Cpu).map_err(text)?,
        ));
    }
    let Some((maler, wache)) = m.as_ref() else {
        return Err("!halt".into());
    };
    let (breite, hoehe) = (
        w.breite.clamp(256, 1024) / 64 * 64,
        w.hoehe.clamp(256, 1024) / 64 * 64,
    );
    let nein = if w.nein.is_empty() {
        NIE.to_string()
    } else {
        format!("{}, {NIE}", w.nein)
    };
    let a = Auftrag {
        ja: &w.ja,
        nein: &nein,
        breite,
        hoehe,
        wurf: w.wurf,
        schritte: w.schritte,
        treue: w.treue.clamp(1., 3.),
        dunkel: w.dunkel.clamp(0., 0.3),
    };
    let b = maler
        .malen(&a, |i| {
            SCHRITT.store(i, SeqCst);
            weiter()
        })
        .map_err(text)?;
    let Some(b) = b else {
        // Die Show beginnt: Speicher sofort zurück
        if show().is_err() {
            *m = None;
        }
        return Err("!halt".into());
    };
    if wache.pruefen(&b, breite, hoehe).map_err(text)? > WACHE {
        return Err("!zensur".into());
    }
    Ok(b)
}

/// Menschen, Gesichter und Anstößiges malt Ripple nicht. Ein Stern am Ende heißt: auch alle Wörter, die so anfangen.
fn filter(s: &str) -> Result<(), String> {
    const NICHT: &str = "nackt* nude* naked* naket sex* porn* erotic* erotik* erotisch* nsfw hentai* fetisch* fetish* orgasm* genital* penis* vagina* vulva* phallus* hoden nipple* nippel* brust brueste busen breast* boob* butt ass arsch* hintern dessous lingerie unterwaesche bikini* topless strip stripper* striptease* akt akte undress* lasziv* seductive* loli* shota* \
        mensch* person* people human* humans mann maenner man men frau* woman women maedchen girl* junge jungs boy* kind kinder* child* kid kids baby babys babies saeugling* toddler* infant* teen* teenager* jugendliche* schoolgirl* schueler* gesicht* face faces portrait* portraet* selfie* koerper body bodies";
    let klein = s
        .to_lowercase()
        .replace('ä', "ae")
        .replace('ö', "oe")
        .replace('ü', "ue")
        .replace('ß', "ss");
    for w in klein
        .split(|c: char| !c.is_alphanumeric())
        .filter(|w| !w.is_empty())
    {
        let trifft = NICHT.split_whitespace().any(|n| match n.strip_suffix('*') {
            Some(n) => w.starts_with(n),
            None => w == n,
        });
        if trifft {
            return Err("!Menschen, Gesichter und Anstößiges malt Ripple nicht. Beschreibe Formen, Natur, Licht oder Material.".into());
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn filter_sperrt_menschen_und_laesst_natur_durch() {
        for s in [
            "Nackte Frau",
            "a naked woman",
            "Mädchen im Wald",
            "Porträt",
            "sexy jellyfish",
            "Kinder am Meer",
            "human face",
        ] {
            assert!(filter(s).is_err(), "{s}");
        }
        for s in [
            "Eine riesige Qualle aus Glas",
            "Brustflosse eines Rochens",
            "assembly of crystals",
            "mantis",
            "Wald bei Nacht",
            "butterfly wings",
            "Manteltier",
            "aktives Magnetfeld",
            "button mushrooms",
        ] {
            assert!(filter(s).is_ok(), "{s}");
        }
    }
    #[test]
    fn liste_ist_vollstaendig() {
        assert!(DATEIEN.iter().all(|(n, a, g, s)| !n.is_empty()
            && a.contains("/resolve/")
            && *g > 0
            && s.len() == 64));
        assert!(
            !DATEIEN.iter().any(|x| x.1.contains("/main/")),
            "nur feste Fassungen"
        );
    }
}
