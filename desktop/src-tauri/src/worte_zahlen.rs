// Text in Zahlen zerlegen (Byte-Paar-Verfahren des Textmodells)
use std::collections::HashMap;
pub struct Zerleger {
    v: HashMap<String, u32>,
    r: HashMap<(String, String), usize>,
}
fn zeichen() -> Vec<char> {
    // Jedes Byte bekommt ein druckbares Zeichen
    let gut =
        |b: u32| (33..=126).contains(&b) || (161..=172).contains(&b) || (174..=255).contains(&b);
    let mut n = 0;
    (0u32..256)
        .map(|b| {
            char::from_u32(if gut(b) {
                b
            } else {
                n += 1;
                255 + n
            })
            .unwrap()
        })
        .collect()
}
impl Zerleger {
    pub fn neu(vocab: &str, merges: &str) -> Option<Self> {
        let v: HashMap<String, u32> = serde_json::from_str(vocab).ok()?;
        let r = merges
            .lines()
            .skip(1)
            .filter_map(|l| l.split_once(' '))
            .enumerate()
            .map(|(i, (a, b))| ((a.to_string(), b.to_string()), i))
            .collect();
        Some(Self { v, r })
    }
    fn wort(&self, w: &str, z: &[char], out: &mut Vec<u32>) {
        let mut t: Vec<String> = w.bytes().map(|b| z[b as usize].to_string()).collect();
        if let Some(l) = t.last_mut() {
            l.push_str("</w>");
        }
        loop {
            let b = (0..t.len().saturating_sub(1))
                .filter_map(|i| {
                    self.r
                        .get(&(t[i].clone(), t[i + 1].clone()))
                        .map(|r| (*r, i))
                })
                .min();
            let Some((_, i)) = b else { break };
            let x = t.remove(i + 1);
            t[i].push_str(&x);
        }
        out.extend(t.iter().filter_map(|s| self.v.get(s)).copied());
    }
    /// 77 Zahlen: Anfang, Text, Ende, Rest mit Ende gefüllt
    pub fn zahlen(&self, s: &str) -> Vec<u32> {
        const ANF: u32 = 49406;
        const END: u32 = 49407;
        let (z, mut o, mut w) = (zeichen(), vec![ANF], String::new());
        let s = s.to_lowercase();
        let mut art = 0;
        for c in s.chars().chain([' ']) {
            let a = if c.is_whitespace() {
                0
            } else if c.is_alphabetic() {
                1
            } else if c.is_numeric() {
                2
            } else {
                3
            };
            if (a != art || a == 2) && !w.is_empty() {
                self.wort(&w, &z, &mut o);
                w.clear();
            }
            art = a;
            if a > 0 {
                w.push(c)
            }
        }
        o.truncate(76);
        while o.len() < 77 {
            o.push(END)
        }
        o
    }
}
