// SPDX-License-Identifier: GPL-2.0-or-later
//! a22x-alarm: rings the alarms that GNOME Clocks keeps, also when Clocks is closed and the phone sleeps.
//!
//! Clocks only rings while its window exists. It keeps its alarms in GSettings with the time of the next ring; this service reads them,
//! has t2-powerd wake the phone a little earlier, and rings itself: notification with Stop and Snooze (Clocks allows both on the lock
//! screen of Phosh), sound on the loudspeaker and the headset. While Clocks is open, Clocks rings and this service adds the loudspeaker,
//! the loudness and the wake-up.
mod bus;
mod clock;
mod engine;
mod list;
mod power;
mod sound;

use bus::{Bus, Event};
use engine::Engine;
use list::Alarm;
use sound::{How, Sound};
use std::os::fd::{AsRawFd, RawFd};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::time::{Duration, Instant};

const SOUNDS: &str = "/usr/share/sounds/gnome/default/alarms";
const SOON: Duration = Duration::from_secs(5);
/// Before this the clock has not been set yet.
const REAL: i64 = 1_767_225_600;

struct Words {
    alarm: &'static str,
    stop: &'static str,
    snooze: &'static str,
    missed: &'static str,
}

fn words() -> Words {
    let lang = ["LC_ALL", "LC_MESSAGES", "LANG"].iter().filter_map(|k| std::env::var(k).ok()).find(|v| !v.is_empty()).unwrap_or_default();
    match lang.get(..2) {
        Some("uk") => Words { alarm: "Будильник", stop: "Вимкнути", snooze: "Відкласти", missed: "Пропущений будильник" },
        Some("de") => Words { alarm: "Wecker", stop: "Ausschalten", snooze: "Schlummern", missed: "Verpasster Wecker" },
        _ => Words { alarm: "Alarm", stop: "Stop", snooze: "Snooze", missed: "Missed alarm" },
    }
}

/// "gsettings monitor": a line for every change of the list, whoever makes it.
struct Watch {
    child: Option<Child>,
    tried: Option<Instant>,
}

impl Watch {
    fn fd(&self) -> RawFd {
        self.child.as_ref().and_then(|c| c.stdout.as_ref()).map_or(-1, AsRawFd::as_raw_fd)
    }
    /// True when the list may have changed.
    fn look(&mut self) -> bool {
        let mut changed = false;
        if self.child.is_none() && self.tried.map_or(true, |t| t.elapsed() > SOON) {
            self.tried = Some(Instant::now());
            self.child = Command::new("gsettings").args(["monitor", "org.gnome.clocks"]).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn().ok();
            let fd = self.fd();
            if fd >= 0 {
                unsafe { libc::fcntl(fd, libc::F_SETFL, libc::O_NONBLOCK) };
            }
            changed = true;
        }
        let fd = self.fd();
        let mut b = [0_u8; 4096];
        while fd >= 0 {
            match unsafe { libc::read(fd, b.as_mut_ptr().cast(), b.len()) } {
                n if n > 0 => changed = true,
                n if n < 0 && std::io::Error::last_os_error().kind() == std::io::ErrorKind::WouldBlock => break,
                _ => {
                    if let Some(mut c) = self.child.take() {
                        c.kill().ok();
                        c.wait().ok();
                    }
                    break;
                }
            }
        }
        changed
    }
}

/// A timer or a stopwatch of Clocks counts only while the phone is awake and is kept nowhere. Clocks looks at a running one ten times
/// a second and otherwise hardly ever: that is how it is told.
#[derive(Default)]
struct Busy {
    last: Option<(u32, u64, Instant)>,
    on: bool,
}

impl Busy {
    fn look(&mut self, clocks: Option<u32>) -> bool {
        let Some(pid) = clocks else {
            *self = Self::default();
            return false;
        };
        if self.last.is_some_and(|l| l.0 == pid && l.2.elapsed() < Duration::from_millis(2900)) {
            return self.on;
        }
        let text = std::fs::read_to_string(format!("/proc/{pid}/task/{pid}/status")).unwrap_or_default();
        let n: u64 = text.lines().find_map(|l| l.strip_prefix("voluntary_ctxt_switches:")).and_then(|v| v.trim().parse().ok()).unwrap_or(0);
        if let Some((_, old, at)) = self.last.filter(|l| l.0 == pid) {
            let rate = n.saturating_sub(old) as f64 / at.elapsed().as_secs_f64();
            self.on = rate > if self.on { 4.0 } else { 8.0 };
        }
        self.last = Some((pid, n, Instant::now()));
        self.on
    }
}

struct Service {
    bus: Bus,
    power: Power,
    sound: Sound,
    engine: Engine,
    watch: Watch,
    busy: Busy,
    words: Words,
    text: String,
    alarms: Vec<Alarm>,
    clocks: Option<u32>,
    ringing: Vec<String>,
    since: Option<Instant>,
    shown: Option<(u32, String)>,
    volume: u32,
    in_call: bool,
    asked: Option<Instant>,
    complained: String,
}

use power::Power;

impl Service {
    fn complain(&mut self, text: String) {
        if text != self.complained {
            eprintln!("a22x-alarm: {text}");
            self.complained = text;
        }
    }
    fn load(&mut self) {
        match sound::run("gsettings", &["get", "org.gnome.clocks", "alarms"], SOON) {
            Some(t) if t == self.text => {}
            Some(t) => match list::read(&t) {
                Ok(l) => {
                    self.alarms = l;
                    self.text = t;
                }
                // the alarms from before go on
                Err(e) => self.complain(e),
            },
            None => self.complain("the alarms of GNOME Clocks cannot be read".into()),
        }
    }
    fn write(&mut self, changes: &[(String, Option<i64>)]) {
        if self.clocks.is_some() || changes.is_empty() {
            return;
        }
        let mut text = self.text.clone();
        for (id, ring) in changes {
            match list::with_ring(&text, id, ring.map(clock::iso).as_deref()) {
                Ok(t) => text = t,
                Err(e) => self.complain(e),
            }
        }
        if sound::run("gsettings", &["set", "org.gnome.clocks", "alarms", text.trim()], SOON).is_none() {
            self.complain("the alarms cannot be written".into());
        }
        self.load();
    }
    fn press(&mut self, snooze: bool, now: i64) {
        let mut changes = Vec::new();
        for id in std::mem::take(&mut self.ringing) {
            if self.clocks.is_some() {
                self.bus.press(if snooze { "snooze-alarm" } else { "stop-alarm" }, &id);
            } else if let Some(a) = self.alarms.iter().find(|a| a.id == id) {
                changes.extend(if snooze { self.engine.snooze(a, now) } else { self.engine.stop(a, now) });
            }
        }
        self.sound.end();
        self.hide();
        self.write(&changes);
    }
    fn hide(&mut self) {
        if let Some((id, _)) = self.shown.take() {
            self.bus.close(id);
        }
    }
    fn title(&self, id: &str) -> (String, String) {
        let a = self.alarms.iter().find(|a| a.id == id);
        a.map_or_else(Default::default, |a| (format!("{:02}:{:02}", a.hour, a.minute), a.name.clone()))
    }
    fn event(&mut self, e: Event, now: i64) {
        match e {
            Event::Action(id, key) if self.shown.as_ref().is_some_and(|s| s.0 == id) => self.press(!key.starts_with("app.stop-alarm"), now),
            // swept away half asleep: that must not switch it off
            Event::Dismissed(id) if self.shown.as_ref().is_some_and(|s| s.0 == id) => {
                self.shown = None;
                self.press(true, now);
            }
            Event::NoShell => self.shown = None,
            Event::Clocks => {
                self.clocks = self.bus.clocks();
                self.load();
                if self.clocks.is_none() {
                    let late = self.engine.pending();
                    self.write(&late);
                }
            }
            _ => {}
        }
    }

    /// One turn: gives the next moment to look again.
    fn turn(&mut self, now: i64) -> Option<i64> {
        clock::refresh();
        if now < REAL {
            return None;
        }
        if self.watch.look() {
            self.load();
        }
        let mut plan = self.engine.tick(now, &self.alarms);
        for (id, at) in std::mem::take(&mut plan.missed) {
            let (_, name) = self.title(&id);
            let w = clock::wall(at);
            let when = format!("{:02}:{:02}, {:02}.{:02}. {name}", w.hour, w.minute, w.date.2, w.date.1);
            eprintln!("a22x-alarm: missed, {} s ago", now - at);
            self.bus.notify(0, self.words.missed, when.trim(), &[], false);
        }
        self.write(&plan.write);
        if plan.ring != self.ringing {
            if self.ringing.is_empty() {
                let v = sound::run("gsettings", &["get", "org.a22x.alarm", "volume"], SOON);
                self.volume = v.and_then(|v| v.trim().parse().ok()).unwrap_or(80).clamp(10, 100);
                self.since = Some(Instant::now());
                self.asked = None;
                eprintln!("a22x-alarm: rings, Clocks is {}", if self.clocks.is_some() { "open" } else { "closed" });
            }
            self.ringing = plan.ring;
        }
        // what holds the phone awake comes before anything that takes time
        let busy = self.busy.look(self.clocks);
        self.power.want(plan.wake, plan.hold || busy);
        self.ring();
        plan.look
    }

    fn ring(&mut self) {
        if self.ringing.is_empty() {
            if self.since.take().is_some() {
                self.sound.end();
            }
            self.hide();
            return;
        }
        if self.asked.map_or(true, |t| t.elapsed() > Duration::from_secs(2)) {
            self.asked = Some(Instant::now());
            self.in_call = self.bus.in_call();
            self.bus.shake();
        }
        let file = self.ringing.iter().find_map(|id| self.alarms.iter().find(|a| a.id == *id)?.sound.as_deref().and_then(sound::path)).filter(|p| p.is_file()).or_else(any_sound);
        let how = if self.in_call {
            How::Quiet
        } else if self.clocks.is_some() {
            How::Beside
        } else {
            How::Full
        };
        self.sound.play(how, file.as_deref(), self.volume);
        if self.clocks.is_some() {
            return self.hide();
        }
        let rows: Vec<String> = self.ringing.iter().map(|id| self.title(id)).map(|(t, n)| if n.is_empty() { t } else { format!("{t}  {n}") }).collect();
        let body = rows.join("\n");
        if self.shown.as_ref().map(|s| &s.1) != Some(&body) {
            let old = self.shown.as_ref().map_or(0, |s| s.0);
            let actions = ["app.stop-alarm::all", self.words.stop, "app.snooze-alarm::all", self.words.snooze];
            self.shown = self.bus.notify(old, self.words.alarm, &body, &actions, true).map(|id| (id, body));
        }
    }
}

fn any_sound() -> Option<PathBuf> {
    let mut all: Vec<_> = std::fs::read_dir(SOUNDS).ok()?.filter_map(|e| Some(e.ok()?.path())).filter(|p| p.extension().is_some_and(|e| e == "oga")).collect();
    all.sort();
    all.into_iter().next()
}

fn main() {
    let dir = PathBuf::from(std::env::var_os("XDG_RUNTIME_DIR").unwrap_or_else(|| "/tmp".into())).join("a22x-alarm");
    if let Err(e) = std::fs::create_dir_all(&dir) {
        eprintln!("a22x-alarm: {}: {e}", dir.display());
        std::process::exit(1);
    }
    let bus = Bus::new().unwrap_or_else(|e| {
        eprintln!("a22x-alarm: {e}");
        std::process::exit(1)
    });
    let at = std::env::var_os("A22X_ALARM_POWERD").unwrap_or_else(|| "/run/t2-powerd.sock".into());
    let mut s = Service {
        clocks: bus.clocks(),
        bus,
        power: Power::new(at.into()),
        sound: Sound::new(Path::new(&dir)),
        engine: Engine::default(),
        watch: Watch { child: None, tried: None },
        busy: Busy::default(),
        words: words(),
        text: String::new(),
        alarms: vec![],
        ringing: vec![],
        since: None,
        shown: None,
        volume: 80,
        in_call: false,
        asked: None,
        complained: String::new(),
    };
    // the real clock: it goes on in the sleep of the phone, and reports when somebody sets it
    let timer = unsafe { libc::timerfd_create(libc::CLOCK_REALTIME, libc::TFD_NONBLOCK | libc::TFD_CLOEXEC) };
    let mut events = Vec::new();
    loop {
        if !s.bus.events(&mut events) {
            eprintln!("a22x-alarm: the session bus is gone");
            return;
        }
        let now = clock::now();
        for e in events.drain(..) {
            s.event(e, now);
        }
        let look = s.turn(clock::now()).unwrap_or(i64::from(i32::MAX));
        let zero = libc::timespec { tv_sec: 0, tv_nsec: 0 };
        let when = libc::itimerspec { it_interval: zero, it_value: libc::timespec { tv_sec: look as libc::time_t, tv_nsec: 0 } };
        unsafe { libc::timerfd_settime(timer, libc::TFD_TIMER_ABSTIME | libc::TFD_TIMER_CANCEL_ON_SET, &when, std::ptr::null_mut()) };
        let wait = if !s.ringing.is_empty() {
            300
        } else if s.clocks.is_some() {
            3000
        } else if s.power.lost() || s.watch.child.is_none() {
            5000
        } else {
            60_000
        };
        let mut fds = [s.bus.fd(), s.power.fd(), s.watch.fd(), timer].map(|fd| libc::pollfd { fd, events: libc::POLLIN, revents: 0 });
        unsafe { libc::poll(fds.as_mut_ptr(), fds.len() as libc::nfds_t, wait) };
        let mut n = [0_u8; 8];
        unsafe { libc::read(timer, n.as_mut_ptr().cast(), 8) };
    }
}
