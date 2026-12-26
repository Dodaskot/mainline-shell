// SPDX-License-Identifier: GPL-2.0-or-later
//! The sound, through the tools of PipeWire: on the loudspeaker always, and on whatever else is in use (a headset). The alarm has a
//! loudness of its own: the outputs are set to it while it rings and put back afterwards, also after a crash.
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::time::{Duration, Instant};

const RISE: f64 = 30.0;

/// The output of a program, or nothing when it fails or takes longer than this.
pub fn run(program: &str, args: &[&str], limit: Duration) -> Option<String> {
    let mut child = Command::new(program).args(args).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn().ok()?;
    let mut out = child.stdout.take()?;
    let reader = std::thread::spawn(move || {
        let mut text = Vec::new();
        out.read_to_end(&mut text).ok();
        String::from_utf8_lossy(&text).into_owned()
    });
    let end = Instant::now() + limit;
    loop {
        match child.try_wait() {
            Ok(Some(status)) => return status.success().then(|| reader.join().ok()).flatten(),
            Ok(None) if Instant::now() < end => std::thread::sleep(Duration::from_millis(10)),
            _ => {
                // the reader ends with the pipe; it is not waited for, a grandchild may hold it
                child.kill().ok();
                child.wait().ok();
                return None;
            }
        }
    }
}

const SOON: Duration = Duration::from_secs(3);

#[derive(Clone, Debug, PartialEq)]
struct Node {
    id: String,
    name: String,
    class: String,
}

/// "pw-cli ls Node": blocks that begin with "id N, type ...", then key = "value" lines.
fn nodes(text: &str) -> Vec<Node> {
    let mut all: Vec<Node> = Vec::new();
    for line in text.lines().map(str::trim) {
        if let Some(rest) = line.strip_prefix("id ") {
            let id = rest.split(',').next().unwrap_or_default().to_owned();
            all.push(Node { id, name: String::new(), class: String::new() });
        } else if let (Some((key, value)), Some(n)) = (line.split_once(" = "), all.last_mut()) {
            let value = value.trim_matches('"').to_owned();
            match key {
                "node.name" => n.name = value,
                "media.class" => n.class = value,
                _ => {}
            }
        }
    }
    all
}

/// Loudspeakers of the device first; without a known one every sound card, and the output in use.
fn outputs(all: &[Node], used: Option<&str>) -> Vec<Node> {
    let sinks: Vec<_> = all.iter().filter(|n| n.class == "Audio/Sink").collect();
    let speaker = sinks.iter().find(|n| n.name.contains("Speaker")).or_else(|| sinks.iter().find(|n| n.name.starts_with("alsa_output")));
    let mut out: Vec<Node> = speaker.map(|n| (*n).clone()).into_iter().collect();
    if let Some(n) = sinks.iter().find(|n| Some(&*n.name) == used) {
        if !out.contains(n) {
            out.push((*n).clone());
        }
    }
    out
}

/// Clocks plays: a stream of its name.
fn clocks_sound(all: &[Node]) -> bool {
    all.iter().any(|n| n.class == "Stream/Output/Audio" && n.name.to_lowercase().contains("clocks"))
}

/// "Volume: 0.45 [MUTED]"
fn level(text: &str) -> Option<(String, bool)> {
    let rest = text.trim().strip_prefix("Volume: ")?;
    let v = rest.split_whitespace().next()?;
    v.parse::<f64>().ok()?;
    Some((v.to_owned(), rest.contains("[MUTED]")))
}

/// How it has to sound.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum How {
    Full,
    /// Clocks is open. If its sound is really there (it needs GStreamer, which the phone may not have) it has the output in use for
    /// itself and only the loudspeaker is added; until then as Full: twice is better than not at all.
    Beside,
    /// During a call: one quiet play now and then, and no volume is touched.
    Quiet,
}

struct Playing {
    target: String,
    child: Child,
    begun: Instant,
}

pub struct Sound {
    kept: PathBuf,
    playing: Vec<Playing>,
    begun: Option<Instant>,
    looked: Option<Instant>,
    outputs: Vec<Node>,
    used: Option<String>,
    clocks: bool,
    failed: u32,
    last_quiet: Option<Instant>,
    set: Vec<String>,
}

impl Sound {
    pub fn new(dir: &Path) -> Self {
        let mut s = Self { kept: dir.join("volumes"), playing: vec![], begun: None, looked: None, outputs: vec![], used: None, clocks: false, failed: 0, last_quiet: None, set: vec![] };
        s.put_back();
        s
    }

    fn look(&mut self) {
        if self.looked.is_some_and(|t| t.elapsed() < Duration::from_secs(5)) {
            return;
        }
        self.looked = Some(Instant::now());
        let used = run("wpctl", &["inspect", "@DEFAULT_AUDIO_SINK@"], SOON);
        self.used = used.and_then(|t| t.lines().find_map(|l| l.split_once("node.name = ").map(|x| x.1.trim().trim_matches('"').to_owned())));
        if let Some(text) = run("pw-cli", &["ls", "Node"], SOON) {
            let all = nodes(&text);
            self.outputs = outputs(&all, self.used.as_deref());
            self.clocks = clocks_sound(&all);
        }
    }

    /// Remembers what the owner had, on disk before anything is changed.
    fn loud(&mut self, volume: u32) {
        for n in self.outputs.clone() {
            if self.set.contains(&n.name) {
                continue;
            }
            let Some((v, muted)) = run("wpctl", &["get-volume", &n.id], SOON).and_then(|t| level(&t)) else { continue };
            let old = std::fs::read_to_string(&self.kept).unwrap_or_default();
            if std::fs::write(&self.kept, format!("{old}{v}\t{}\t{}\n", u8::from(muted), n.name)).is_err() {
                continue;
            }
            self.set.push(n.name.clone());
            run("wpctl", &["set-volume", &n.id, &format!("{:.2}", f64::from(volume) / 100.0)], SOON);
            run("wpctl", &["set-mute", &n.id, "0"], SOON);
        }
    }

    fn put_back(&mut self) {
        self.set.clear();
        let Ok(old) = std::fs::read_to_string(&self.kept) else { return };
        let Some(all) = run("pw-cli", &["ls", "Node"], SOON).map(|t| nodes(&t)) else { return };
        for line in old.lines() {
            let mut p = line.splitn(3, '\t');
            let (Some(v), Some(muted), Some(name)) = (p.next(), p.next(), p.next()) else { continue };
            // a headset that went away meanwhile keeps nothing: WirePlumber has its volume from before
            if let Some(n) = all.iter().find(|n| n.name == name) {
                run("wpctl", &["set-volume", &n.id, v], SOON);
                run("wpctl", &["set-mute", &n.id, muted], SOON);
            }
        }
        std::fs::remove_file(&self.kept).ok();
    }

    /// To be called a few times a second while something rings.
    pub fn play(&mut self, how: How, file: Option<&Path>, volume: u32) {
        let begun = *self.begun.get_or_insert_with(Instant::now);
        self.playing.retain_mut(|p| match p.child.try_wait() {
            Ok(None) => true,
            Ok(Some(status)) => {
                if !status.success() || p.begun.elapsed() < Duration::from_millis(100) {
                    self.failed += 1;
                }
                false
            }
            Err(_) => false,
        });
        if how == How::Quiet {
            if self.playing.is_empty() && self.last_quiet.map_or(true, |t| t.elapsed() > Duration::from_secs(15)) {
                self.last_quiet = Some(Instant::now());
                self.start("", file, 0.15);
            }
            return;
        }
        self.look();
        self.loud(volume);
        let gain = 0.35 + 0.65 * (begun.elapsed().as_secs_f64() / RISE).min(1.0);
        let mut targets: Vec<String> = self.outputs.iter().map(|n| n.name.clone()).collect();
        if how == How::Beside && self.clocks {
            targets.retain(|t| Some(t) != self.used.as_ref());
        } else if targets.is_empty() || self.failed >= 3 {
            // whatever PipeWire takes for right is better than silence
            targets = vec![String::new()];
        }
        self.playing.retain_mut(|p| targets.contains(&p.target) || { p.child.kill().ok(); p.child.wait().ok(); false });
        for t in targets {
            if !self.playing.iter().any(|p| p.target == t) {
                self.start(&t, file, gain);
            }
        }
    }

    fn start(&mut self, target: &str, file: Option<&Path>, gain: f64) {
        let own;
        let file = match file.filter(|f| self.failed < 6 && f.is_file()) {
            Some(f) => f,
            None => {
                own = self.kept.with_file_name("beep.wav");
                if !own.is_file() {
                    std::fs::write(&own, beep()).ok();
                }
                &own
            }
        };
        let mut c = Command::new("pw-play");
        c.args(["--media-role", "Alarm", "--volume", &format!("{gain:.2}")]);
        if !target.is_empty() {
            c.args(["--target", target]);
        }
        match c.arg(file).stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).spawn() {
            Ok(child) => self.playing.push(Playing { target: target.into(), child, begun: Instant::now() }),
            Err(e) => {
                if self.failed == 0 {
                    eprintln!("a22x-alarm: pw-play: {e}");
                }
                self.failed += 1;
            }
        }
    }

    pub fn end(&mut self) {
        for p in &mut self.playing {
            p.child.kill().ok();
            p.child.wait().ok();
        }
        self.playing.clear();
        if self.begun.take().is_some() {
            self.put_back();
        }
        self.looked = None;
        self.failed = 0;
        self.last_quiet = None;
    }
}

impl Drop for Sound {
    fn drop(&mut self) {
        self.end();
    }
}

/// Two short tones and a pause: for a phone without the sound files.
fn beep() -> Vec<u8> {
    let rate = 24_000_u32;
    let samples: Vec<i16> = (0..rate * 3 / 2)
        .map(|i| {
            let t = f64::from(i) / f64::from(rate);
            let on = t < 0.25 || (0.35..0.6).contains(&t);
            let edge = |a: f64| ((t - a) * 200.0).min((a + 0.25 - t) * 200.0).clamp(0.0, 1.0);
            let shape = if t < 0.25 { edge(0.0) } else { edge(0.35) };
            if on { ((t * 988.0 * std::f64::consts::TAU).sin() * shape * 22_000.0) as i16 } else { 0 }
        })
        .collect();
    let bytes = samples.len() as u32 * 2;
    let mut w = Vec::with_capacity(44 + bytes as usize);
    w.extend(b"RIFF");
    w.extend((36 + bytes).to_le_bytes());
    w.extend(b"WAVEfmt ");
    w.extend(16_u32.to_le_bytes());
    w.extend([1, 0, 1, 0]);
    w.extend(rate.to_le_bytes());
    w.extend((rate * 2).to_le_bytes());
    w.extend([2, 0, 16, 0]);
    w.extend(b"data");
    w.extend(bytes.to_le_bytes());
    w.extend(samples.iter().flat_map(|s| s.to_le_bytes()));
    w
}

/// "file:///usr/share/x%20y.oga"
pub fn path(uri: &str) -> Option<PathBuf> {
    let raw = uri.strip_prefix("file://")?.as_bytes();
    let (mut out, mut i) = (Vec::new(), 0);
    while i < raw.len() {
        let hex = raw.get(i + 1..i + 3).and_then(|h| std::str::from_utf8(h).ok()).and_then(|h| u8::from_str_radix(h, 16).ok());
        match (raw[i], hex) {
            (b'%', Some(b)) => {
                out.push(b);
                i += 3;
            }
            (b, _) => {
                out.push(b);
                i += 1;
            }
        }
    }
    use std::os::unix::ffi::OsStringExt;
    Some(PathBuf::from(std::ffi::OsString::from_vec(out)))
}

#[cfg(test)]
mod tests {
    use super::*;
    const LS: &str = "\tid 49, type PipeWire:Interface:Node/3\n \t\tobject.serial = \"49\"\n \t\tnode.name = \"alsa_output.platform-sound.HiFi__Earpiece__sink\"\n \t\tmedia.class = \"Audio/Sink\"\n\tid 50, type PipeWire:Interface:Node/3\n \t\tnode.name = \"alsa_output.platform-sound.HiFi__Speaker__sink\"\n \t\tmedia.class = \"Audio/Sink\"\n\tid 86, type PipeWire:Interface:Node/3\n \t\tnode.name = \"bluez_output.X.1\"\n \t\tmedia.class = \"Audio/Sink\"\n\tid 90, type PipeWire:Interface:Node/3\n \t\tnode.name = \"bluez_input.X.0\"\n \t\tmedia.class = \"Audio/Source\"\n";
    #[test]
    fn the_loudspeaker_and_what_is_in_use() {
        let n = nodes(LS);
        assert_eq!(n.len(), 4);
        let names = |used| outputs(&n, used).iter().map(|n| n.id.clone()).collect::<Vec<_>>();
        assert_eq!(names(Some("bluez_output.X.1")), ["50", "86"]);
        assert_eq!(names(Some("alsa_output.platform-sound.HiFi__Speaker__sink")), ["50"]);
        assert_eq!(names(None), ["50"]);
        assert_eq!(outputs(&n[..1], None)[0].id, "49");
        assert_eq!(outputs(&[], None), []);
        assert!(!clocks_sound(&n));
        let more = LS.to_owned() + "\tid 99, type PipeWire:Interface:Node/3\n \t\tnode.name = \"org.gnome.Clocks\"\n \t\tmedia.class = \"Stream/Output/Audio\"\n";
        assert!(clocks_sound(&nodes(&more)));
    }
    #[test]
    fn small_things() {
        assert_eq!(level("Volume: 0.45\n"), Some(("0.45".into(), false)));
        assert_eq!(level("Volume: 0.00 [MUTED]\n"), Some(("0.00".into(), true)));
        assert_eq!(level("no"), None);
        assert_eq!(path("file:///a%20b%/c.oga").unwrap(), Path::new("/a b%/c.oga"));
        assert_eq!(path("resource:///x"), None);
        let b = beep();
        assert_eq!(b.len(), 44 + 72_000);
        assert!(b[44..].chunks(2).any(|s| i16::from_le_bytes([s[0], s[1]]) > 20_000));
        assert_eq!(run("sleep", &["5"], Duration::from_millis(50)), None);
        assert_eq!(run("echo", &["x"], SOON).as_deref(), Some("x\n"));
    }
}
