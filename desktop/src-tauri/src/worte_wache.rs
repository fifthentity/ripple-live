// Bildwache: kleines Netz (ViT), das anstößige Bilder erkennt. Sie werden verworfen, bevor sie jemand sieht.
use candle_core::{DType, Device, Result, Tensor, D};
use candle_nn::{layer_norm, linear, Conv2d, Conv2dConfig, LayerNorm, Linear, Module, VarBuilder};
use std::path::Path;
struct Lage {
    n1: LayerNorm,
    q: Linear,
    p: Linear,
    n2: LayerNorm,
    a: Linear,
    b: Linear,
}
pub struct Wache {
    e: Conv2d,
    c: Tensor,
    o: Tensor,
    l: Vec<Lage>,
    n: LayerNorm,
    k: Linear,
    d: Device,
}
impl Wache {
    pub fn laden(f: &Path, d: &Device) -> Result<Self> {
        let w = candle_core::safetensors::load(f, d)?;
        let vb = VarBuilder::from_tensors(w, DType::F32, d);
        let l = (0..12)
            .map(|i| {
                let v = vb.pp(format!("blocks.{i}"));
                Ok(Lage {
                    n1: layer_norm(192, 1e-6, v.pp("norm1"))?,
                    q: linear(192, 576, v.pp("attn.qkv"))?,
                    p: linear(192, 192, v.pp("attn.proj"))?,
                    n2: layer_norm(192, 1e-6, v.pp("norm2"))?,
                    a: linear(192, 768, v.pp("mlp.fc1"))?,
                    b: linear(768, 192, v.pp("mlp.fc2"))?,
                })
            })
            .collect::<Result<_>>()?;
        Ok(Self {
            e: candle_nn::conv2d(
                3,
                192,
                16,
                Conv2dConfig {
                    stride: 16,
                    ..Default::default()
                },
                vb.pp("patch_embed.proj"),
            )?,
            c: vb.get((1, 1, 192), "cls_token")?,
            o: vb.get((1, 577, 192), "pos_embed")?,
            l,
            n: layer_norm(192, 1e-6, vb.pp("norm"))?,
            k: linear(192, 2, vb.pp("head"))?,
            d: d.clone(),
        })
    }
    /// Wie sicher ist das Bild anstößig (0…1)? `rgb` mit Breite × Höhe × 3 Werten
    pub fn pruefen(&self, rgb: &[u8], w: usize, h: usize) -> Result<f32> {
        let mut v = vec![0f32; 3 * 384 * 384]; // Flächenmittel bzw. weich gestreckt auf 384 × 384
        for y in 0..384 {
            for x in 0..384 {
                let (fx, fy) = (
                    (x as f32 + 0.5) * w as f32 / 384. - 0.5,
                    (y as f32 + 0.5) * h as f32 / 384. - 0.5,
                );
                let (x0, y0) = (fx.floor().max(0.) as usize, fy.floor().max(0.) as usize);
                let (x1, y1) = ((x0 + 1).min(w - 1), (y0 + 1).min(h - 1));
                let (ax, ay) = (
                    (fx - x0 as f32).clamp(0., 1.),
                    (fy - y0 as f32).clamp(0., 1.),
                );
                for c in 0..3 {
                    let g = |x: usize, y: usize| rgb[(y * w + x) * 3 + c] as f32;
                    v[c * 384 * 384 + y * 384 + x] = ((g(x0, y0) * (1. - ax) + g(x1, y0) * ax)
                        * (1. - ay)
                        + (g(x0, y1) * (1. - ax) + g(x1, y1) * ax) * ay)
                        / 127.5
                        - 1.
                }
            }
        }
        let x = Tensor::from_vec(v, (1, 3, 384, 384), &self.d)?;
        let x = self.e.forward(&x)?.flatten_from(2)?.transpose(1, 2)?;
        let mut x = (Tensor::cat(&[&self.c, &x], 1)? + &self.o)?;
        for l in &self.l {
            let q =
                l.q.forward(&l.n1.forward(&x)?)?
                    .reshape((1, 577, 3, 3, 64))?
                    .permute((2, 0, 3, 1, 4))?;
            let (a, k, v) = (
                q.get(0)?.contiguous()?,
                q.get(1)?.contiguous()?,
                q.get(2)?.contiguous()?,
            );
            let m = candle_nn::ops::softmax(&(a.matmul(&k.t()?.contiguous()?)? / 8.)?, D::Minus1)?;
            x = (x + l
                .p
                .forward(&m.matmul(&v)?.transpose(1, 2)?.reshape((1, 577, 192))?)?)?;
            x = (&x + l.b.forward(&l.a.forward(&l.n2.forward(&x)?)?.gelu_erf()?)?)?;
        }
        let r = candle_nn::ops::softmax(
            &self
                .k
                .forward(&self.n.forward(&x)?.narrow(1, 0, 1)?.squeeze(1)?)?,
            D::Minus1,
        )?;
        Ok(r.flatten_all()?.to_vec1::<f32>()?[0])
    }
}
