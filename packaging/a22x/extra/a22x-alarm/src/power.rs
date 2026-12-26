// SPDX-License-Identifier: GPL-2.0-or-later
//! t2-powerd: it wakes the phone with the RTC and holds it awake. It forgets both when it restarts, so they are given again on every
//! new connection. Without it (another device) the alarm still rings whenever the device is awake.
use std::io::{ErrorKind, Read, Write};
use std::os::fd::{AsRawFd, RawFd};
use std::os::unix::net::UnixStream;
use std::path::PathBuf;
use std::time::{Duration, Instant};

const NAME: &str = "a22x-clock";

pub struct Power {
    at: PathBuf,
    line: Option<UnixStream>,
    tried: Option<Instant>,
    said: (Option<i64>, bool),
    told: bool,
}

impl Power {
    pub fn new(at: PathBuf) -> Self {
        Self { at, line: None, tried: None, said: (None, false), told: false }
    }
    pub fn fd(&self) -> RawFd {
        self.line.as_ref().map_or(-1, AsRawFd::as_raw_fd)
    }
    /// Its answers are not needed; the end of the connection is.
    pub fn drain(&mut self) {
        let mut b = [0; 512];
        while let Some(l) = &mut self.line {
            match l.read(&mut b) {
                Ok(n) if n > 0 => {}
                Err(e) if e.kind() == ErrorKind::WouldBlock => return,
                _ => self.line = None,
            }
        }
    }
    /// True while there is nobody to wake the phone.
    pub fn lost(&self) -> bool {
        self.line.is_none()
    }
    pub fn want(&mut self, wake: Option<i64>, hold: bool) {
        self.drain();
        if self.line.is_none() && self.tried.map_or(true, |t| t.elapsed() > Duration::from_secs(5)) {
            self.tried = Some(Instant::now());
            self.line = UnixStream::connect(&self.at).ok().filter(|l| l.set_nonblocking(true).is_ok());
            self.said = (None, false);
            if self.line.is_none() && !self.told {
                eprintln!("a22x-alarm: no t2-powerd at {}: alarms cannot wake the phone", self.at.display());
                self.told = true;
            } else if self.line.is_some() {
                self.told = false;
            }
        }
        // hold first: there must be no moment with neither
        let mut text = String::new();
        if hold && !self.said.1 {
            text += &format!("inhibit {NAME} alarm\n");
        }
        if wake != self.said.0 {
            text += &wake.map_or_else(|| format!("alarm clear {NAME}\n"), |t| format!("alarm set {NAME} {t}\n"));
        }
        if !hold && self.said.1 {
            text += &format!("release {NAME}\n");
        }
        if text.is_empty() {
            return;
        }
        if let Some(l) = &mut self.line {
            if l.write_all(text.as_bytes()).is_ok() {
                self.said = (wake, hold);
            } else {
                self.line = None;
            }
        }
    }
}
