// Neue Formen und Vorschläge ohne neue App-Version: lädt das Formen-Paket von GitHub und prüft die Unterschrift.
// Derselbe Schlüssel wie bei den App-Updates. Nur auf Klick, nie während einer Show. Ob das Paket taugt, prüft danach die Web-App.
use serde::Serialize;
use tauri::AppHandle;
use tauri_plugin_updater::UpdaterExt;

const ORT: &str = "https://github.com/fifthentity/ripple-live/releases/download/formen/formen-latest.json";
/// Größer wird kein Paket: Es sind nur Zahlen und ein wenig Text.
const MAX: usize = 3_000_000;

#[derive(Serialize)]
pub struct Paket {
    fassung: u64,
    text: String,
}

/// `alt` ist die Fassung, die schon da ist. Zurück kommt nur etwas, wenn es eine neuere gibt.
#[tauri::command]
pub async fn formen_holen(app: AppHandle, alt: u64) -> Result<Option<Paket>, String> {
    super::update::show_running()?;
    let b = app
        .updater_builder()
        .timeout(std::time::Duration::from_secs(40))
        .version_comparator(move |_, r| r.version.major > alt);
    #[cfg(feature = "selftest")]
    let b = match std::env::var("RIPPLE_UPDATE_PUBKEY") {
        Ok(k) => b.pubkey(k),
        _ => b,
    };
    #[cfg(feature = "selftest")]
    let ort = std::env::var("RIPPLE_FORMEN_URL").unwrap_or_else(|_| ORT.into());
    #[cfg(not(feature = "selftest"))]
    let ort = ORT;
    let u = b
        .endpoints(vec![ort.parse().map_err(|_| "Adresse ungültig")?])
        .and_then(|b| b.build())
        .map_err(|e| e.to_string())?
        .check()
        .await
        .map_err(|e| e.to_string())?;
    let Some(u) = u else { return Ok(None) };
    let fassung = u.version.split('.').next().and_then(|x| x.parse().ok()).unwrap_or(0);
    // download() prüft am Ende die Unterschrift. Ohne gültige Unterschrift kommt nichts heraus.
    let bytes = u.download(|_, _| {}, || {}).await.map_err(|e| e.to_string())?;
    if bytes.len() > MAX {
        return Err("!Das Formen-Paket ist zu groß und wurde verworfen.".into());
    }
    let text = String::from_utf8(bytes).map_err(|_| "!Das Formen-Paket ist beschädigt und wurde verworfen.")?;
    Ok(Some(Paket { fassung, text }))
}
