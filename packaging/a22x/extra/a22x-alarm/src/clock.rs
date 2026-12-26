// SPDX-License-Identifier: GPL-2.0-or-later
//! Local time through the C library, which knows the time zones.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Wall {
    pub date: (i32, i32, i32),
    pub hour: i64,
    pub minute: i64,
    pub second: i64,
    /// 0 is Monday.
    pub day: u8,
    offset: i64,
}

extern "C" {
    fn tzset();
}

/// Reads /etc/localtime again if it has changed.
pub fn refresh() {
    unsafe { tzset() }
}

pub fn now() -> i64 {
    unsafe { libc::time(std::ptr::null_mut()) as i64 }
}

pub fn wall(at: i64) -> Wall {
    // SAFETY: plain old data, filled in by localtime_r.
    let mut t: libc::tm = unsafe { std::mem::zeroed() };
    let at = at as libc::time_t;
    unsafe { libc::localtime_r(&at, &mut t) };
    Wall {
        date: (t.tm_year + 1900, t.tm_mon + 1, t.tm_mday),
        hour: t.tm_hour.into(),
        minute: t.tm_min.into(),
        second: t.tm_sec.into(),
        day: ((t.tm_wday + 6) % 7) as u8,
        offset: t.tm_gmtoff as i64,
    }
}

/// The moment of this local time, `later` days after the date. A time that the change to summer time skips moves on by the hour.
fn moment(date: (i32, i32, i32), later: i32, hour: i64, minute: i64) -> i64 {
    let make = |dst| {
        let mut t: libc::tm = unsafe { std::mem::zeroed() };
        t.tm_year = date.0 - 1900;
        t.tm_mon = date.1 - 1;
        t.tm_mday = date.2 + later;
        t.tm_hour = hour as i32;
        t.tm_min = minute as i32;
        t.tm_isdst = dst;
        unsafe { libc::mktime(&mut t) as i64 }
    };
    let at = make(-1);
    let w = wall(at);
    if (w.hour, w.minute) == (hour, minute) {
        at
    } else {
        make(0)
    }
}

/// The next time after `after` that the clock shows this, on one of the days (none given: any day).
pub fn next(hour: i64, minute: i64, days: u8, after: i64) -> i64 {
    let today = wall(after).date;
    (0..9)
        .map(|later| moment(today, later, hour, minute))
        .find(|&t| t > after && (days == 0 || days & (1 << wall(t).day) != 0))
        .unwrap_or(after + 86400)
}

fn since_1970(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let doy = (153 * (m + if m > 2 { -3 } else { 9 }) + 2) / 5 + d - 1;
    era * 146_097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719_468
}

/// "2026-12-26T07:05:00+01": the moment, and whether the clock here shows the same time at it (not after a change of the zone).
pub fn parse(iso: &str) -> Option<(i64, bool, (i64, i64))> {
    let (date, time) = iso.split_once('T')?;
    let mut date = date.splitn(3, '-').map(|x| x.parse::<i64>().ok());
    let (y, m, d) = (date.next()??, date.next()??, date.next()??);
    let cut = time.find(['Z', '+', '-'])?;
    let mut clock = time[..cut].splitn(3, ':');
    let h: i64 = clock.next()?.parse().ok()?;
    let mi: i64 = clock.next()?.parse().ok()?;
    let s: i64 = clock.next().unwrap_or("0").split(['.', ',']).next()?.parse().ok()?;
    if !((1970..3000).contains(&y) && (1..13).contains(&m) && (1..32).contains(&d) && (0..24).contains(&h) && (0..60).contains(&mi) && (0..61).contains(&s)) {
        return None;
    }
    let zone: String = time[cut..].chars().filter(|c| c.is_ascii_digit()).collect();
    let part = |r| zone.get(r).map_or(Some(0), |x: &str| x.parse::<i64>().ok());
    let east = part(0..2)? * 3600 + part(2..4)? * 60;
    let east = if time[cut..].starts_with('-') { -east } else { east };
    let at = since_1970(y, m, d) * 86400 + h * 3600 + mi * 60 + s - east;
    let w = wall(at);
    let here = (i64::from(w.date.0), i64::from(w.date.1), i64::from(w.date.2), w.hour, w.minute) == (y, m, d, h, mi);
    Some((at, here, (h, mi)))
}

pub fn iso(at: i64) -> String {
    let w = wall(at);
    let o = w.offset.abs() / 60;
    format!("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}{}{:02}:{:02}", w.date.0, w.date.1, w.date.2, w.hour, w.minute, w.second, if w.offset < 0 { '-' } else { '+' }, o / 60, o % 60)
}

#[cfg(test)]
pub mod tests {
    use super::*;
    use std::sync::{Mutex, MutexGuard};
    static ONE: Mutex<()> = Mutex::new(());
    /// The time zone belongs to the whole process: one test at a time.
    pub fn zone(name: &str) -> MutexGuard<'static, ()> {
        let g = ONE.lock().unwrap_or_else(|e| e.into_inner());
        go(name);
        g
    }
    pub fn go(name: &str) {
        std::env::set_var("TZ", name);
        refresh();
    }
    #[test]
    fn reads_and_writes_the_same_moment() {
        let _g = zone("Europe/Berlin");
        let (at, here, hm) = parse("2026-12-26T07:05:00+01").unwrap();
        assert_eq!((at, here, hm), (1_798_265_100, true, (7, 5)));
        assert_eq!(iso(at), "2026-12-26T07:05:00+01:00");
        for s in ["2026-12-26T07:05:00+01:00", "2026-12-26T07:05:00.5+0100", "2026-12-26T06:05:00Z", "2026-12-26T01:05:00-05"] {
            assert_eq!(parse(s).unwrap().0, at, "{s}");
        }
        for bad in ["", "2026-12-26", "2026-13-26T07:05:00Z", "xT1:2:3Z", "2026-12-26T07:05:00", "2026-12-26T7Z"] {
            assert!(parse(bad).is_none(), "{bad}");
        }
        go("Asia/Tokyo");
        assert!(!parse("2026-12-26T07:05:00+01").unwrap().1);
        go("America/St_Johns");
        assert_eq!(parse(&iso(at)).unwrap(), (at, true, (2, 35)));
    }
    #[test]
    fn summer_time() {
        let _g = zone("Europe/Berlin");
        // 28 March 2027: 02:00 becomes 03:00; 31 October 2027: 03:00 becomes 02:00
        let night = parse("2027-03-27T22:00:00+01").unwrap().0;
        assert_eq!(iso(next(2, 30, 0, night)), "2027-03-28T03:30:00+02:00");
        assert_eq!(iso(next(7, 0, 0, night)), "2027-03-28T07:00:00+02:00");
        let night = parse("2027-10-30T22:00:00+02").unwrap().0;
        assert_eq!(iso(next(7, 0, 0, night)), "2027-10-31T07:00:00+01:00");
        let twice = next(2, 30, 0, night);
        assert_eq!((wall(twice).hour, wall(twice).minute), (2, 30));
        assert!(next(2, 30, 0, twice) > twice + 20 * 3600 || next(2, 30, 0, twice) == twice + 3600);
    }
    #[test]
    fn days_of_the_week() {
        let _g = zone("Europe/Kyiv");
        let friday = parse("2026-12-25T07:00:00+02").unwrap().0;
        assert_eq!(wall(friday).day, 4);
        assert_eq!(next(7, 0, 0b001_0000, friday) - friday, 7 * 86400);
        assert_eq!(next(7, 0, 0b000_0001, friday) - friday, 3 * 86400);
        assert_eq!(next(7, 1, 0b001_0000, friday) - friday, 60);
        assert_eq!(next(6, 59, 0, friday) - friday, 86400 - 60);
    }
}
