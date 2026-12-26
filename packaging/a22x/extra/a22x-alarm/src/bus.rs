// SPDX-License-Identifier: GPL-2.0-or-later
//! The session bus: the notification with its buttons, whether Clocks is open, whether a call is on.
use dbus::arg::{messageitem::MessageItem, PropMap, Variant};
use dbus::channel::{BusType, Channel};
use dbus::{Message, MessageType};
use std::collections::HashMap;
use std::os::fd::RawFd;
use std::time::Duration;

pub const CLOCKS: &str = "org.gnome.clocks";
const NOTIFY: &str = "org.freedesktop.Notifications";
const NOTIFY_PATH: &str = "/org/freedesktop/Notifications";
const BUS: &str = "org.freedesktop.DBus";
const WAIT: Duration = Duration::from_secs(3);

#[derive(Debug, PartialEq)]
pub enum Event {
    Action(u32, String),
    /// By the owner, not by a program.
    Dismissed(u32),
    /// The shell restarted: its notifications are gone.
    NoShell,
    Clocks,
}

pub struct Bus {
    line: Channel,
}

impl Bus {
    pub fn new() -> Result<Self, String> {
        let mut line = Channel::get_private(BusType::Session).map_err(|e| e.to_string())?;
        line.set_watch_enabled(true);
        let b = Self { line };
        for rule in [
            format!("type='signal',interface='{NOTIFY}',path='{NOTIFY_PATH}'"),
            format!("type='signal',sender='{BUS}',member='NameOwnerChanged',arg0='{CLOCKS}'"),
            format!("type='signal',sender='{BUS}',member='NameOwnerChanged',arg0='{NOTIFY}'"),
        ] {
            b.call(BUS, "/org/freedesktop/DBus", BUS, "AddMatch", |m| m.append1(rule)).ok_or("the session bus refuses a match")?;
        }
        Ok(b)
    }
    fn call(&self, to: &str, path: &str, interface: &str, member: &str, fill: impl FnOnce(Message) -> Message) -> Option<Message> {
        let mut m = Message::new_method_call(to, path, interface, member).ok()?;
        m.set_auto_start(to == NOTIFY);
        self.line.send_with_reply_and_block(fill(m), WAIT).ok()
    }
    pub fn fd(&self) -> RawFd {
        self.line.watch().fd
    }
    /// False: the bus is gone, and the session with it.
    pub fn events(&self, out: &mut Vec<Event>) -> bool {
        if self.line.read_write(Some(Duration::ZERO)).is_err() {
            return false;
        }
        while let Some(m) = self.line.pop_message() {
            if m.msg_type() != MessageType::Signal {
                if m.msg_type() == MessageType::MethodCall {
                    if let Some(r) = dbus::channel::default_reply(&m) {
                        self.line.send(r).ok();
                    }
                }
                continue;
            }
            match m.member().as_deref() {
                Some("ActionInvoked") => {
                    if let (Some(id), Some(key)) = m.get2::<u32, String>() {
                        out.push(Event::Action(id, key));
                    }
                }
                Some("NotificationClosed") => {
                    if let (Some(id), Some(2)) = m.get2::<u32, u32>() {
                        out.push(Event::Dismissed(id));
                    }
                }
                Some("NameOwnerChanged") => match m.get1::<String>().as_deref() {
                    Some(CLOCKS) => out.push(Event::Clocks),
                    Some(NOTIFY) => out.push(Event::NoShell),
                    _ => {}
                },
                _ => {}
            }
        }
        self.line.is_connected()
    }
    /// The process of Clocks, when it is open.
    pub fn clocks(&self) -> Option<u32> {
        self.call(BUS, "/org/freedesktop/DBus", BUS, "GetConnectionUnixProcessID", |m| m.append1(CLOCKS))?.get1()
    }
    /// One of its own buttons, as its notification would press it.
    pub fn press(&self, action: &str, id: &str) -> bool {
        let none: PropMap = HashMap::new();
        self.call(CLOCKS, "/org/gnome/clocks", "org.freedesktop.Application", "ActivateAction", |m| m.append3(action, vec![Variant(id)], none)).is_some()
    }
    pub fn in_call(&self) -> bool {
        let name = "org.mobian_project.CallAudio";
        let r = self.call(name, "/org/mobian_project/CallAudio", "org.freedesktop.DBus.Properties", "Get", |m| m.append2(name, "AudioMode"));
        r.and_then(|r| r.get1::<Variant<u32>>()).is_some_and(|v| v.0 == 1)
    }
    pub fn notify(&self, old: u32, title: &str, body: &str, actions: &[&str], ringing: bool) -> Option<u32> {
        let mut hints: HashMap<&str, Variant<MessageItem>> = HashMap::new();
        let text = |s: &str| Variant(MessageItem::Str(s.into()));
        hints.insert("urgency", Variant(MessageItem::Byte(if ringing { 2 } else { 1 })));
        hints.insert("desktop-entry", text(CLOCKS));
        hints.insert("category", text(if ringing { "x-a22x.alarm" } else { "x-a22x.missed" }));
        if ringing {
            // the sound is ours; the notification stays until it is over
            hints.insert("suppress-sound", Variant(MessageItem::Bool(true)));
            hints.insert("resident", Variant(MessageItem::Bool(true)));
        }
        let r = self.call(NOTIFY, NOTIFY_PATH, NOTIFY, "Notify", |m| m.append3("a22x-alarm", old, CLOCKS).append3(title, body, actions).append2(hints, if ringing { 0 } else { -1_i32 }));
        r?.get1()
    }
    pub fn close(&self, id: u32) {
        self.call(NOTIFY, NOTIFY_PATH, NOTIFY, "CloseNotification", |m| m.append1(id));
    }
    /// Refused in the silent profile of feedbackd; the sound does not depend on it.
    pub fn shake(&self) {
        let pattern: Vec<(f64, u32)> = vec![(1.0, 400), (0.0, 200), (1.0, 400)];
        self.call("org.sigxcpu.Feedback", "/org/sigxcpu/Feedback", "org.sigxcpu.Feedback.Haptic", "Vibrate", |m| m.append2(CLOCKS, pattern));
    }
}
