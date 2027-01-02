// „Mit Worten“, Rechenteil: Textmodell → wenige Schritte im Bildmodell → kleiner Entpacker. Alles auf diesem Rechner, ohne Internet.
use crate::worte_zahlen::Zerleger;
use candle_core::{
    safetensors::{load, MmapedSafetensors},
    DType, Device, Error, Result, Tensor,
};
use candle_nn::{conv2d, conv2d_no_bias, Conv2d, Conv2dConfig, Module, VarBuilder};
use candle_transformers::models::stable_diffusion::{
    clip,
    unet_2d::{BlockConfig, UNet2DConditionModel, UNet2DConditionModelConfig},
};
use std::{collections::HashMap, path::Path};

/// Schwarz in der Sprache des Bildmodells: schiebt den Startpunkt, damit der Grund wirklich dunkel wird.
const SCHWARZ: [f32; 4] = [-0.9527, -1.3445, 0.3227, 0.6471];

fn aufbau() -> UNet2DConditionModelConfig {
    let b = |out_channels, use_cross_attn| BlockConfig {
        out_channels,
        use_cross_attn,
        attention_head_dim: 8,
    };
    UNet2DConditionModelConfig {
        blocks: vec![
            b(320, Some(1)),
            b(640, Some(1)),
            b(1280, Some(1)),
            b(1280, None),
        ],
        center_input_sample: false,
        cross_attention_dim: 768,
        downsample_padding: 1,
        flip_sin_to_cos: true,
        freq_shift: 0.,
        layers_per_block: 2,
        mid_block_scale_factor: 1.,
        norm_eps: 1e-5,
        norm_num_groups: 32,
        sliced_attention_size: None,
        use_linear_projection: false,
    }
}

/// Der „Wenige-Schritte“-Zusatz kommt fest in die Gewichte: vier Schritte statt dreißig. None = für dieses Gewicht gibt es keinen.
fn zusatz(name: &str, t: &Tensor, z: &HashMap<String, Tensor>) -> Result<Option<Tensor>> {
    let Some(s) = name.strip_suffix(".weight") else {
        return Ok(None);
    };
    let q = format!("lora_unet_{}", s.replace('.', "_"));
    let (Some(auf), Some(ab)) = (
        z.get(&format!("{q}.lora_up.weight")),
        z.get(&format!("{q}.lora_down.weight")),
    ) else {
        return Ok(None);
    };
    let rang = ab.dim(0)? as f64;
    let a = match z.get(&format!("{q}.alpha")) {
        Some(a) => a.to_dtype(DType::F32)?.flatten_all()?.to_vec1::<f32>()?[0] as f64,
        None => rang,
    };
    let (auf, ab) = (
        auf.to_dtype(DType::F32)?.flatten_from(1)?,
        ab.to_dtype(DType::F32)?.flatten_from(1)?,
    );
    let m = (auf.matmul(&ab)? * (a / rang))?.reshape(t.shape())?;
    Ok(Some((t.to_dtype(DType::F32)? + m)?))
}

/// Liest eine Modelldatei Gewicht für Gewicht, damit nie das ganze Modell doppelt im Speicher liegt.
fn lesen(
    datei: &Path,
    ort: &Device,
    art: DType,
    z: Option<&HashMap<String, Tensor>>,
) -> Result<(VarBuilder<'static>, usize)> {
    // SAFETY: Die Datei gehört der App, wurde geprüft und wird währenddessen von niemandem verändert.
    let d = unsafe { MmapedSafetensors::new(datei)? };
    let (mut w, mut n) = (HashMap::new(), 0);
    for (name, _) in d.tensors() {
        let mut t = d.load(&name, &Device::Cpu)?;
        if let Some(z) = z {
            if let Some(neu) = zusatz(&name, &t, z)? {
                t = neu;
                n += 1;
            }
        }
        if t.dtype().is_float() {
            t = t.to_dtype(art)?;
        }
        w.insert(name, t.to_device(ort)?);
    }
    Ok((VarBuilder::from_tensors(w, art, ort), n))
}

struct Block(Conv2d, Conv2d, Conv2d);
impl Block {
    fn neu(vb: VarBuilder) -> Result<Self> {
        let c = Conv2dConfig {
            padding: 1,
            ..Default::default()
        };
        let k = |i: usize| conv2d(64, 64, 3, c, vb.pp(format!("conv.{i}")));
        Ok(Self(k(0)?, k(2)?, k(4)?))
    }
    fn vor(&self, x: &Tensor) -> Result<Tensor> {
        (self
            .2
            .forward(&self.1.forward(&self.0.forward(x)?.relu()?)?.relu()?)?
            + x)?
            .relu()
    }
}
enum Teil {
    Faltung(Conv2d),
    Knick,
    Block(Block),
    Doppelt,
}
struct Entpacker(Vec<Teil>);
impl Entpacker {
    fn neu(vb: VarBuilder) -> Result<Self> {
        let c = Conv2dConfig {
            padding: 1,
            ..Default::default()
        };
        let teil = |i: usize| {
            let v = vb.pp(i.to_string());
            Ok(match i {
                1 => Teil::Faltung(conv2d(4, 64, 3, c, v)?),
                2 => Teil::Knick,
                6 | 11 | 16 => Teil::Doppelt,
                7 | 12 | 17 => Teil::Faltung(conv2d_no_bias(64, 64, 3, c, v)?),
                19 => Teil::Faltung(conv2d(64, 3, 3, c, v)?),
                _ => Teil::Block(Block::neu(v)?),
            })
        };
        Ok(Self((1..20).map(teil).collect::<Result<_>>()?))
    }
    fn vor(&self, x: &Tensor) -> Result<Tensor> {
        let mut x = ((x / 3.)?.tanh()? * 3.)?;
        for t in &self.0 {
            x = match t {
                Teil::Faltung(c) => c.forward(&x)?,
                Teil::Knick => x.relu()?,
                Teil::Block(b) => b.vor(&x)?,
                Teil::Doppelt => {
                    let (_, _, h, w) = x.dims4()?;
                    x.upsample_nearest2d(h * 2, w * 2)?
                }
            };
        }
        x.clamp(0., 1.)
    }
}

/// Zufall, der auf jedem Rechner gleich ausfällt: dieselbe Nummer ergibt dasselbe Bild.
struct Wurf(u64);
impl Wurf {
    fn neu(s: u64) -> Self {
        Self(s.wrapping_mul(0x9E37_79B9_7F4A_7C15) ^ 0xD1B5_4A32_D192_ED03)
    }
    fn zahl(&mut self) -> f64 {
        self.0 = self.0.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        ((z ^ (z >> 31)) >> 11) as f64 / (1u64 << 53) as f64
    }
    fn feld(&mut self, n: usize) -> Vec<f32> {
        let mut v = Vec::with_capacity(n + 1);
        while v.len() < n {
            let (r, w) = (
                (-2. * self.zahl().max(1e-300).ln()).sqrt(),
                std::f64::consts::TAU * self.zahl(),
            );
            v.push((r * w.cos()) as f32);
            v.push((r * w.sin()) as f32);
        }
        v.truncate(n);
        v
    }
}

pub struct Auftrag<'a> {
    pub ja: &'a str,
    pub nein: &'a str,
    pub breite: usize,
    pub hoehe: usize,
    pub wurf: u64,
    pub schritte: usize,
    /// Wie streng der Satz gilt (1 = frei, 1,6 = ab Werk)
    pub treue: f64,
    /// 0 = Helligkeit offen, 0,1 = schwarzer Grund
    pub dunkel: f64,
}

pub struct Maler {
    text: clip::ClipTextTransformer,
    netz: UNet2DConditionModel,
    entpacker: Entpacker,
    zerleger: Zerleger,
    ort: Device,
    art: DType,
    /// Wie viel Bild nach jedem der 1000 Rauschschritte noch übrig ist
    rest: Vec<f64>,
}
impl Maler {
    pub fn laden(ordner: &Path, ort: &Device) -> Result<Self> {
        // Auf der Grafikkarte halbe Genauigkeit (halber Speicher), auf dem Prozessor volle
        let art = if ort.is_cpu() { DType::F32 } else { DType::F16 };
        let (w, n) = lesen(
            &ordner.join("unet.safetensors"),
            ort,
            art,
            Some(&load(ordner.join("lcm.safetensors"), &Device::Cpu)?),
        )?;
        if n != 278 {
            return Err(Error::Msg("Der Zusatz passt nicht zum Bildmodell".into()));
        }
        let netz = UNet2DConditionModel::new(w, 4, 4, false, aufbau())?;
        let text = clip::ClipTextTransformer::new(
            lesen(&ordner.join("text.safetensors"), ort, DType::F32, None)?.0,
            &clip::Config::v1_5(),
        )?;
        let entpacker =
            Entpacker::neu(lesen(&ordner.join("taesd.safetensors"), ort, art, None)?.0)?;
        let lies = |n: &str| std::fs::read_to_string(ordner.join(n)).map_err(Error::wrap);
        let zerleger = Zerleger::neu(&lies("vocab.json")?, &lies("merges.txt")?)
            .ok_or_else(|| Error::Msg("Wörterbuch unlesbar".into()))?;
        let (b0, b1) = (0.00085f64.sqrt(), 0.012f64.sqrt());
        let mut p = 1.;
        let rest = (0..1000)
            .map(|i| {
                let b = b0 + (b1 - b0) * i as f64 / 999.;
                p *= 1. - b * b;
                p
            })
            .collect();
        Ok(Self {
            text,
            netz,
            entpacker,
            zerleger,
            ort: ort.clone(),
            art,
            rest,
        })
    }

    fn satz(&self, s: &str) -> Result<Tensor> {
        self.text
            .forward(&Tensor::new(self.zerleger.zahlen(s), &self.ort)?.unsqueeze(0)?)?
            .to_dtype(self.art)
    }

    /// Ein Bild als RGB-Werte. `weiter` wird vor jedem Schritt gefragt: false bricht ab, dann kommt None zurück.
    pub fn malen(
        &self,
        a: &Auftrag,
        mut weiter: impl FnMut(usize) -> bool,
    ) -> Result<Option<Vec<u8>>> {
        let (h, w) = (a.hoehe / 8, a.breite / 8);
        let mut wurf = Wurf::neu(a.wurf);
        let mut rauschen = || {
            Tensor::from_vec(wurf.feld(4 * h * w), (1, 4, h, w), &Device::Cpu)?
                .to_dtype(self.art)?
                .to_device(&self.ort)
        };
        let (ja, nein) = (self.satz(a.ja)?, self.satz(a.nein)?);
        let schwarz = (Tensor::new(&SCHWARZ, &self.ort)?
            .reshape((1, 4, 1, 1))?
            .to_dtype(self.art)?
            * a.dunkel)?;
        let mut x = rauschen()?.broadcast_add(&schwarz)?;
        let n = a.schritte.clamp(1, 12);
        let zeiten: Vec<usize> = (0..n).map(|i| (50 - i * 50 / n) * 20 - 1).collect();
        for (i, &t) in zeiten.iter().enumerate() {
            if !weiter(i) {
                return Ok(None);
            }
            let mut e = self.netz.forward(&x, t as f64, &ja)?;
            // Im ersten Schritt würde jede Verstärkung das Bild zu Farbflecken übersteuern
            if i > 0 && a.treue > 1. {
                let o = self.netz.forward(&x, t as f64, &nein)?;
                e = (&o + ((e - &o)? * a.treue)?)?;
            }
            let r = self.rest[t];
            let klar = ((&x - (e * (1. - r).sqrt())?)? / r.sqrt())?;
            let s = t as f64 * 10.;
            let y = ((klar * (s / (s * s + 0.25).sqrt()))? + (&x * (0.25 / (s * s + 0.25)))?)?;
            x = match zeiten.get(i + 1) {
                Some(&t) => {
                    ((y * self.rest[t].sqrt())? + (rauschen()? * (1. - self.rest[t]).sqrt())?)?
                }
                None => y,
            };
            // Auf der Grafikkarte wird nur vorgemerkt: hier wirklich warten, damit „Anhalten“ schnell greift
            self.ort.synchronize()?;
        }
        if !weiter(n) {
            return Ok(None);
        }
        let b = self
            .entpacker
            .vor(&x)?
            .squeeze(0)?
            .to_dtype(DType::F32)?
            .permute((1, 2, 0))?
            .flatten_all()?
            .to_vec1::<f32>()?;
        if b.iter().any(|v| !v.is_finite()) {
            return Err(Error::Msg("Das Bild ist nichts geworden".into()));
        }
        Ok(Some(
            b.into_iter().map(|v| (v * 255.).round() as u8).collect(),
        ))
    }
}
