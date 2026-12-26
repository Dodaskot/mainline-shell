// SPDX-License-Identifier: GPL-2.0-or-later
//! What rings now, when the phone has to be awake, what was missed. No input or output here: the time and the list come in, a plan
//! comes out, so the tests run it through nights and time zones.
use crate::{clock, list::Alarm};
use std::collections::BTreeMap;

/// The phone wakes this long before: the RTC counts whole seconds and the sound system needs a moment.
pub const EARLY: i64 = 15;

/// Another time than the one in the list, for as long as the list still has the time it was made for.
struct Instead {
    old: String,
    ring: Option<i64>,
}

#[derive(Default)]
pub struct Engine {
    instead: BTreeMap<String, Instead>,
    ringing: BTreeMap<String, String>,
}

#[derive(Debug, Default, PartialEq)]
pub struct Plan {
    /// Ids of the alarms that ring now.
    pub ring: Vec<String>,
    /// The next moment for which the phone must be awake, EARLY included.
    pub wake: Option<i64>,
    /// Do not sleep: something rings or is about to.
    pub hold: bool,
    /// The next moment at which anything changes.
    pub look: Option<i64>,
    /// Nobody was there or the phone was off: id and the time it should have rung.
    pub missed: Vec<(String, i64)>,
    /// To put into the list, when Clocks does not run (it keeps the list in its memory and would write over it).
    pub write: Vec<(String, Option<i64>)>,
}

impl Engine {
    fn due(&mut self, a: &Alarm, now: i64, write: &mut Vec<(String, Option<i64>)>) -> Option<i64> {
        let old = a.ring.as_ref()?;
        if let Some(i) = self.instead.get(&a.id).filter(|i| i.old == *old) {
            return i.ring;
        }
        let usual = match clock::parse(old) {
            Some((at, here, hm)) => {
                // A snoozed alarm is a moment, an ordinary one a time of day: that moves along with the phone to another zone.
                if here || hm != (a.hour, a.minute) {
                    return Some(at);
                }
                clock::next(a.hour, a.minute, a.days, now)
            }
            None => clock::next(a.hour, a.minute, a.days, now),
        };
        self.put(a, Some(usual), write);
        Some(usual)
    }

    fn put(&mut self, a: &Alarm, ring: Option<i64>, write: &mut Vec<(String, Option<i64>)>) {
        if let Some(old) = a.ring.clone() {
            self.instead.insert(a.id.clone(), Instead { old, ring });
            write.push((a.id.clone(), ring));
        }
    }

    pub fn tick(&mut self, now: i64, alarms: &[Alarm]) -> Plan {
        let mut p = Plan::default();
        let mut ringing = BTreeMap::new();
        let soonest = |x: &mut Option<i64>, t| *x = Some(x.map_or(t, |o: i64| o.min(t)));
        self.instead.retain(|id, i| alarms.iter().any(|a| a.id == *id && a.ring.as_ref() == Some(&i.old)));
        for a in alarms {
            let Some(due) = self.due(a, now, &mut p.write) else { continue };
            let old = a.ring.clone().unwrap_or_default();
            let end = due + a.window;
            // a clock that is set back a little does not cut off what rings
            let on = self.ringing.get(&a.id) == Some(&old) && now >= due - 120;
            if now > end {
                p.missed.push((a.id.clone(), due));
                let ring = (a.days != 0).then(|| clock::next(a.hour, a.minute, a.days, now));
                self.put(a, ring, &mut p.write);
                if let Some(ring) = ring {
                    soonest(&mut p.wake, ring - EARLY);
                }
            } else if now >= due || on {
                ringing.insert(a.id.clone(), old);
                p.ring.push(a.id.clone());
                soonest(&mut p.look, end + 1);
            } else {
                if now >= due - EARLY {
                    p.hold = true;
                    soonest(&mut p.look, due);
                } else {
                    soonest(&mut p.wake, due - EARLY);
                }
            }
        }
        p.hold |= !p.ring.is_empty();
        if let Some(w) = p.wake {
            soonest(&mut p.look, w);
        }
        self.ringing = ringing;
        p
    }

    /// What the list does not know yet because Clocks was open.
    pub fn pending(&self) -> Vec<(String, Option<i64>)> {
        self.instead.iter().map(|(id, i)| (id.clone(), i.ring)).collect()
    }

    /// The button on the notification. Gives what has to be written.
    pub fn stop(&mut self, a: &Alarm, now: i64) -> Vec<(String, Option<i64>)> {
        let mut write = Vec::new();
        let ring = (a.days != 0).then(|| clock::next(a.hour, a.minute, a.days, now));
        self.put(a, ring, &mut write);
        write
    }

    /// As in Clocks: counted from the time of the alarm, not from the touch, but always in the future.
    pub fn snooze(&mut self, a: &Alarm, now: i64) -> Vec<(String, Option<i64>)> {
        let mut write = Vec::new();
        if let Some(due) = self.due(a, now, &mut write) {
            write.clear();
            let ring = if due + a.snooze > now { due + a.snooze } else { now + a.snooze };
            self.put(a, Some(ring), &mut write);
        }
        write
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use clock::tests::{go, zone};

    fn at(s: &str) -> i64 {
        clock::parse(s).unwrap().0
    }
    fn alarm(id: &str, hour: i64, minute: i64, days: u8, now: i64) -> Alarm {
        let ring = Some(clock::iso(clock::next(hour, minute, days, now)));
        Alarm { id: id.into(), hour, minute, days, ring, snooze: 600, window: 300, ..Alarm::default() }
    }
    /// What the service does with "write" while Clocks is closed.
    fn save(l: &mut [Alarm], w: &[(String, Option<i64>)]) {
        for (id, ring) in w {
            l.iter_mut().find(|a| a.id == *id).unwrap().ring = ring.map(clock::iso);
        }
    }

    #[test]
    fn one_night() {
        let _g = zone("Europe/Berlin");
        let evening = at("2026-12-25T22:00:00+01");
        let mut l = [alarm("a", 7, 0, 0, evening), alarm("off", 6, 0, 0, evening)];
        l[1].ring = None;
        let (mut e, seven) = (Engine::default(), at("2026-12-26T07:00:00+01"));
        let p = e.tick(evening, &l);
        assert_eq!(p, Plan { wake: Some(seven - 15), look: Some(seven - 15), ..Plan::default() });
        let p = e.tick(seven - 15, &l);
        assert_eq!(p, Plan { hold: true, look: Some(seven), ..Plan::default() });
        let p = e.tick(seven, &l);
        assert_eq!((&*p.ring, p.hold), (&["a".to_owned()][..], true));
        // off after the touch, and it stays off even when nothing could be written
        let w = e.stop(&l[0], seven + 20);
        assert_eq!(w, [("a".into(), None)]);
        assert_eq!(e.tick(seven + 20, &l), Plan::default());
        save(&mut l, &w);
        assert_eq!(e.tick(seven + 21, &l), Plan::default());
    }

    #[test]
    fn snoozed_twice_then_left_alone() {
        let _g = zone("Europe/Berlin");
        let t = at("2026-12-28T07:00:00+01");
        let mut l = [alarm("a", 7, 0, 0b001_1111, t - 100)];
        let mut e = Engine::default();
        assert_eq!(e.tick(t + 240, &l).ring, ["a"]);
        for n in 1..3 {
            let w = e.snooze(&l[0], t + (n - 1) * 600 + 240);
            save(&mut l, &w);
            assert_eq!(l[0].ring.as_deref(), Some(&*clock::iso(t + n * 600)));
            assert_eq!(e.tick(t + (n - 1) * 600 + 241, &l).wake, Some(t + n * 600 - 15));
            assert_eq!(e.tick(t + n * 600, &l).ring, ["a"]);
        }
        let p = e.tick(t + 1200 + 301, &l);
        assert_eq!(p.missed, [("a".into(), t + 1200)]);
        assert_eq!(p.write, [("a".into(), Some(t + 86400))]);
        assert!(!p.hold && p.ring.is_empty());
        // said once
        assert_eq!(e.tick(t + 1200 + 302, &l).missed, []);
        save(&mut l, &p.write);
        assert_eq!(e.tick(t + 1200 + 303, &l), Plan { wake: Some(t + 86400 - 15), look: Some(t + 86400 - 15), ..Plan::default() });
    }

    #[test]
    fn the_phone_was_off() {
        let _g = zone("Europe/Berlin");
        let evening = at("2026-12-25T22:00:00+01");
        let l = [alarm("once", 7, 0, 0, evening), alarm("daily", 6, 30, 0x7f, evening), alarm("later", 9, 0, 0, evening)];
        // on again within the five minutes: it rings, late is better than not
        let p = Engine::default().tick(at("2026-12-26T07:03:00+01"), &l);
        assert_eq!((p.ring, p.missed.len()), (vec!["once".to_owned()], 1));
        let p = Engine::default().tick(at("2026-12-28T08:00:00+01"), &l);
        assert_eq!(p.missed.iter().map(|m| &*m.0).collect::<Vec<_>>(), ["once", "daily", "later"]);
        assert_eq!(p.write[1], ("daily".into(), Some(at("2026-12-29T06:30:00+01"))));
        assert_eq!(p.write[2], ("later".into(), None));
    }

    #[test]
    fn another_time_zone_and_summer_time() {
        let _g = zone("Europe/Berlin");
        let evening = at("2026-12-25T22:00:00+01");
        let mut l = [alarm("a", 7, 0, 0, evening), alarm("nap", 21, 0, 0, evening)];
        l[1].ring = Some(clock::iso(evening + 420)); // snoozed: a moment
        let mut e = Engine::default();
        assert_eq!(e.tick(evening, &l).write, []);
        go("Europe/Kyiv");
        let p = e.tick(evening + 60, &l);
        assert_eq!(p.write, [("a".into(), Some(at("2026-12-26T07:00:00+02")))]);
        assert_eq!(p.wake, Some(evening + 420 - 15));
        // the time comes although Clocks runs and nothing could be written
        assert_eq!(e.tick(at("2026-12-26T07:00:00+02"), &l).ring, ["a"]);
        go("Europe/Berlin");
        let saturday = at("2027-03-27T12:00:00+01");
        let l = [alarm("s", 7, 0, 0x7f, saturday)];
        assert_eq!(Engine::default().tick(saturday, &l).wake, Some(at("2027-03-28T07:00:00+02") - 15));
    }

    #[test]
    fn the_network_sets_the_clock() {
        let _g = zone("Europe/Berlin");
        let t = at("2026-12-26T07:00:00+01");
        let l = [alarm("a", 7, 0, 0, t - 3600)];
        let mut e = Engine::default();
        e.tick(t - 600, &l);
        // forward over the alarm by less than its five minutes: rings; it does not stop when the clock goes back a little
        assert_eq!(e.tick(t + 100, &l).ring, ["a"]);
        assert_eq!(e.tick(t - 20, &l).ring, ["a"]);
        // far back: it will ring again when it is time
        assert_eq!(e.tick(t - 3000, &l).ring, [""; 0]);
        // far forward: missed, once
        assert_eq!(e.tick(t + 7200, &l).missed.len(), 1);
        assert_eq!(e.tick(t + 7201, &l).missed.len(), 0);
    }

    #[test]
    fn several_in_one_minute() {
        let _g = zone("Europe/Berlin");
        let t = at("2026-12-26T07:00:00+01");
        let mut l = [alarm("a", 7, 0, 0, t - 60), alarm("b", 7, 0, 0x7f, t - 60), alarm("c", 7, 2, 0, t - 60)];
        let mut e = Engine::default();
        assert_eq!(e.tick(t, &l).ring, ["a", "b"]);
        let w = e.stop(&l[0], t + 5);
        save(&mut l, &w);
        assert_eq!(e.tick(t + 5, &l).ring, ["b"]);
        assert_eq!(e.tick(t + 120, &l).ring, ["b", "c"]);
        // deleted in Clocks while it rings
        assert_eq!(e.tick(t + 121, &l[..1]).ring, [""; 0]);
    }

    /// A hundred alarms over ten weeks, the phone sleeping in between: a model of t2-powerd that sleeps whenever it is let and wakes only
    /// for its RTC. Other wake-ups come at random. Both changes of the clock are in it.
    #[test]
    fn a_hundred_alarms_out_of_the_sleep() {
        let _g = zone("Europe/Berlin");
        let mut seed = 25_122_026_u64;
        let mut random = move |n: i64| {
            seed = seed.wrapping_mul(6_364_136_223_846_793_005).wrapping_add(1_442_695_040_888_963_407);
            ((seed >> 33) as i64) % n
        };
        for begin in ["2027-02-20T12:00:00+01", "2027-09-25T12:00:00+02"] {
            let mut now = at(begin);
            let mut l: Vec<Alarm> = (0..100)
                .map(|n| alarm(&n.to_string(), random(24), random(60), [0, 0x1f, 0x60, 0x7f, 1 << random(7)][random(5) as usize], now))
                .collect();
            let mut want: Vec<(i64, String)> = l.iter().map(|a| (at(a.ring.as_ref().unwrap()), a.id.clone())).collect();
            let (mut e, end, mut rang, mut slept, mut worst) = (Engine::default(), now + 70 * 86400, 0, 0, 0);
            let mut quiet: BTreeMap<String, i64> = BTreeMap::new();
            while now < end {
                let p = e.tick(now, &l);
                save(&mut l, &p.write);
                assert_eq!(p.missed, []);
                for id in &p.ring {
                    if quiet.contains_key(id) {
                        continue;
                    }
                    let i = want.iter().position(|w| w.1 == *id).expect("rings without reason");
                    let (due, _) = want.swap_remove(i);
                    worst = worst.max(now - due);
                    assert!((0..=1).contains(&(now - due)), "{id}: {} s late", now - due);
                    rang += 1;
                    quiet.insert(id.clone(), now + 5 + random(200));
                }
                for id in quiet.iter().filter(|q| *q.1 <= now).map(|q| q.0.clone()).collect::<Vec<_>>() {
                    quiet.remove(&id);
                    let i = l.iter().position(|a| a.id == id).unwrap();
                    let w = if random(4) == 0 { e.snooze(&l[i], now) } else { e.stop(&l[i], now) };
                    if let Some(t) = w[0].1 {
                        want.push((t, id));
                    }
                    save(&mut l, &w);
                }
                let p = e.tick(now, &l);
                now = if p.hold || !quiet.is_empty() {
                    // awake: as the service, until something changes or somebody presses a button
                    let touch = quiet.values().min().copied();
                    p.look.into_iter().chain(touch).min().unwrap_or(now + 1).max(now + 1)
                } else {
                    slept += 1;
                    // asleep until the RTC or, one time in three, something else before it
                    let rtc = p.wake.unwrap_or(end).max(now + 1);
                    if random(3) == 0 { now + 1 + random(rtc - now) } else { rtc }
                };
            }
            assert!(want.iter().all(|w| w.0 >= end - 1), "never rang: {:?}", want.iter().filter(|w| w.0 < end - 1).collect::<Vec<_>>());
            assert!(rang > 2000 && slept > 2000, "{rang} {slept}");
            println!("{begin}: {rang} times, {slept} sleeps, at most {worst} s late");
        }
    }
}
