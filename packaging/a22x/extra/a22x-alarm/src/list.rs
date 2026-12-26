// SPDX-License-Identifier: GPL-2.0-or-later
//! The list of alarms as GNOME Clocks keeps it: the text form of a GVariant `aa{sv}`. Only `ring_time` is ever changed, everything
//! else goes back byte for byte, also what a newer Clocks may add.
use std::ops::Range;

#[derive(Clone, Debug, PartialEq)]
enum Value {
    Text(String),
    Number(i64),
    Many(Vec<Value>),
    Other,
}

struct Field {
    key: String,
    whole: Range<usize>,
    value: Value,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Alarm {
    pub id: String,
    pub name: String,
    pub hour: i64,
    pub minute: i64,
    /// Bit 0 is Monday. None set: the alarm rings once.
    pub days: u8,
    /// When it rings next, as Clocks wrote it. None: switched off.
    pub ring: Option<String>,
    pub snooze: i64,
    /// Seconds after which it gives up.
    pub window: i64,
    pub sound: Option<String>,
}

struct Reader<'a> {
    text: &'a str,
    at: usize,
}

type Result<T> = std::result::Result<T, String>;

impl Reader<'_> {
    fn peek(&mut self) -> Option<u8> {
        let b = self.text.as_bytes();
        while b.get(self.at).is_some_and(u8::is_ascii_whitespace) {
            self.at += 1;
        }
        b.get(self.at).copied()
    }
    fn wrong<T>(&self) -> Result<T> {
        Err(format!("the list of alarms is not understood at {}", self.at))
    }
    fn eat(&mut self, c: u8) -> Result<()> {
        if self.peek() != Some(c) {
            return self.wrong();
        }
        self.at += 1;
        Ok(())
    }
    fn word(&mut self) -> &str {
        self.peek();
        let rest = &self.text[self.at..];
        let n = rest
            .find(|c: char| c.is_whitespace() || ",:]})>'\"<[{(".contains(c))
            .unwrap_or(rest.len());
        self.at += n;
        &rest[..n]
    }
    fn string(&mut self) -> Result<String> {
        let quote = self.peek().map(char::from);
        self.at += 1;
        let mut out = String::new();
        let mut chars = self.text[self.at..].char_indices();
        while let Some((i, c)) = chars.next() {
            if Some(c) == quote {
                self.at += i + 1;
                return Ok(out);
            }
            if c != '\\' {
                out.push(c);
                continue;
            }
            let Some((_, c)) = chars.next() else { break };
            let digits = match c {
                'u' => 4,
                'U' => 8,
                _ => 0,
            };
            if digits > 0 {
                let hex: String = chars.by_ref().take(digits).map(|x| x.1).collect();
                let code = u32::from_str_radix(&hex, 16).ok().and_then(char::from_u32);
                out.push(code.unwrap_or('\u{fffd}'));
            } else {
                out.push(match c {
                    'n' => '\n',
                    't' => '\t',
                    'r' => '\r',
                    'a' => '\x07',
                    'b' => '\x08',
                    'f' => '\x0c',
                    'v' => '\x0b',
                    c => c,
                });
            }
        }
        self.wrong()
    }
    fn many(&mut self, end: u8, depth: u32) -> Result<Value> {
        self.at += 1;
        let mut all = Vec::new();
        while self.peek() != Some(end) {
            all.push(self.value(depth)?);
            match self.peek() {
                Some(b',' | b':') => self.at += 1,
                Some(c) if c == end => {}
                _ => return self.wrong(),
            }
        }
        self.at += 1;
        Ok(Value::Many(all))
    }
    fn value(&mut self, depth: u32) -> Result<Value> {
        if depth > 16 {
            return self.wrong();
        }
        match self.peek() {
            Some(b'\'' | b'"') => self.string().map(Value::Text),
            Some(b'<') => {
                self.at += 1;
                let v = self.value(depth + 1)?;
                self.eat(b'>')?;
                Ok(v)
            }
            Some(b'[') => self.many(b']', depth + 1),
            Some(b'{') => self.many(b'}', depth + 1),
            Some(b'(') => self.many(b')', depth + 1),
            Some(b'@') => {
                // a type: up to the next blank, it may hold brackets itself
                let rest = &self.text[self.at..];
                self.at += rest.find(char::is_whitespace).unwrap_or(rest.len());
                self.value(depth + 1)
            }
            Some(_) => {
                let w = self.word();
                if w.is_empty() {
                    return self.wrong();
                }
                if let Ok(n) = w.parse() {
                    return Ok(Value::Number(n));
                }
                if matches!(w, "true" | "false" | "nothing") || w.parse::<f64>().is_ok() || w.starts_with("0x") {
                    return Ok(Value::Other);
                }
                // "int32 5", "objectpath '/a'", b'bytes'
                self.value(depth + 1)
            }
            None => self.wrong(),
        }
    }
}

fn entries(text: &str) -> Result<Vec<(Range<usize>, Vec<Field>)>> {
    let mut r = Reader { text, at: 0 };
    if r.peek() == Some(b'@') {
        let rest = &text[r.at..];
        r.at += rest.find(char::is_whitespace).unwrap_or(rest.len());
    }
    r.eat(b'[')?;
    let mut all = Vec::new();
    while r.peek() != Some(b']') {
        let begin = r.at;
        r.eat(b'{')?;
        let mut fields = Vec::new();
        while r.peek() != Some(b'}') {
            let from = r.at;
            let Value::Text(key) = r.value(0)? else { return r.wrong() };
            r.eat(b':')?;
            let value = r.value(0)?;
            fields.push(Field { key, whole: from..r.at, value });
            match r.peek() {
                Some(b',') => r.at += 1,
                Some(b'}') => {}
                _ => return r.wrong(),
            }
        }
        r.at += 1;
        all.push((begin..r.at, fields));
        match r.peek() {
            Some(b',') => r.at += 1,
            Some(b']') => {}
            _ => return r.wrong(),
        }
    }
    r.at += 1;
    if r.peek().is_some() {
        return r.wrong();
    }
    Ok(all)
}

pub fn read(text: &str) -> Result<Vec<Alarm>> {
    let mut all = Vec::new();
    for (_, fields) in entries(text)? {
        let mut a = Alarm { hour: -1, minute: -1, snooze: 600, window: 300, ..Alarm::default() };
        for f in fields {
            match (&*f.key, f.value) {
                ("id", Value::Text(v)) => a.id = v,
                ("name", Value::Text(v)) => a.name = v,
                ("ring_time", Value::Text(v)) => a.ring = Some(v),
                ("sound_uri", Value::Text(v)) => a.sound = Some(v),
                ("hour", Value::Number(v)) => a.hour = v,
                ("minute", Value::Number(v)) => a.minute = v,
                ("snooze_minutes", Value::Number(v)) => a.snooze = v.clamp(1, 1440) * 60,
                ("ring_minutes", Value::Number(v)) => a.window = v.clamp(1, 60) * 60,
                ("days", Value::Many(v)) => {
                    for d in v {
                        if let Value::Number(d @ 1..=7) = d {
                            a.days |= 1 << (d - 1);
                        }
                    }
                }
                _ => {}
            }
        }
        // what Clocks itself throws away on loading
        if (0..24).contains(&a.hour) && (0..60).contains(&a.minute) && !a.id.is_empty() {
            all.push(a);
        }
    }
    Ok(all)
}

/// The same list with another time for one alarm, or with that alarm switched off.
pub fn with_ring(text: &str, id: &str, ring: Option<&str>) -> Result<String> {
    for (whole, fields) in entries(text)? {
        if !fields.iter().any(|f| f.key == "id" && f.value == Value::Text(id.into())) {
            continue;
        }
        let keep = fields.iter().filter(|f| f.key != "ring_time").map(|f| text[f.whole.clone()].to_owned());
        // digits, signs, "T" and ":" only: nothing to escape
        let new = ring.map(|r| format!("'ring_time': <'{r}'>"));
        let row = keep.chain(new).collect::<Vec<_>>().join(", ");
        return Ok(format!("{}{{{row}}}{}", &text[..whole.start], &text[whole.end..]));
    }
    Err("the alarm is no longer there".into())
}

#[cfg(test)]
mod tests {
    use super::*;
    const TWO: &str = r#"[{'name': <'Пр\'обудження, {1}'>, 'id': <'a1'>, 'hour': <7>, 'minute': <5>, 'ring_time': <'2026-12-26T07:05:00+01'>, 'days': <[1, 2, 7]>, 'snooze_minutes': <10>, 'ring_minutes': <5>, 'sound_uri': <'file:///x/a.oga'>, 'later': <@a{sv} {}>}, {'name': <"it's">, 'id': <'b2'>, 'hour': <0>, 'minute': <0>, 'days': <@ai []>, 'snooze_minutes': <int32 3>, 'ring_minutes': <1>, 'ratio': <0.5>, 'raw': <b'x'>}]"#;

    #[test]
    fn reads_what_clocks_writes() {
        let l = read(TWO).unwrap();
        assert_eq!(l.len(), 2);
        assert_eq!((&*l[0].name, l[0].hour, l[0].minute, l[0].days), ("Пр'обудження, {1}", 7, 5, 0b100_0011));
        assert_eq!((l[0].snooze, l[0].window, l[0].ring.as_deref()), (600, 300, Some("2026-12-26T07:05:00+01")));
        assert_eq!((&*l[1].name, l[1].days, &l[1].ring, l[1].snooze, l[1].window), ("it's", 0, &None, 180, 60));
        for empty in ["@aa{sv} []", "[]", " [ ] "] {
            assert_eq!(read(empty).unwrap(), []);
        }
    }
    #[test]
    fn changes_one_time_and_nothing_else() {
        let off = with_ring(TWO, "a1", None).unwrap();
        assert_eq!(off, TWO.replace(", 'ring_time': <'2026-12-26T07:05:00+01'>", ""));
        let on = with_ring(TWO, "b2", Some("2027-01-01T00:00:00+0100")).unwrap();
        assert_eq!(on.replace(", 'ring_time': <'2027-01-01T00:00:00+0100'>", ""), TWO);
        assert_eq!(read(&on).unwrap()[1].ring.as_deref(), Some("2027-01-01T00:00:00+0100"));
        assert!(with_ring(TWO, "c3", None).is_err());
    }
    #[test]
    fn broken_lists_are_refused_and_never_loop() {
        for n in 0..TWO.len() {
            if TWO.is_char_boundary(n) {
                assert!(read(&TWO[..n]).is_err(), "{n}");
            }
        }
        for bad in ["", "x", "[{]", "[{'id' <1>}]", "[{'id': <1>}] x", "[[[[[[[[[[[[[[[[[[[[[["] {
            assert!(read(bad).is_err(), "{bad}");
        }
        // what Clocks would not load either
        assert_eq!(read("[{'id': <'x'>, 'hour': <25>, 'minute': <0>}]").unwrap(), []);
    }
}
