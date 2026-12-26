#!/usr/bin/env python3
"""run.py A22X_ALARM T2_POWERD [NAME...]: the service with the real gsettings, D-Bus and t2-powerd (dry run), everything below is a
stand-in: RTC and screen (a copy of /sys), PipeWire tools (scripts that write down what they are asked), shell, Clocks. Real time."""
import json, os, queue, re, signal, subprocess as sp, sys, tempfile, threading, time
from datetime import datetime, timedelta
H = os.path.dirname(os.path.realpath(__file__)); ALARM, POWERD = map(os.path.realpath, sys.argv[1:3])
T = tempfile.mkdtemp(prefix="al", dir="/tmp"); R = T + "/root"
def put(p, s=""): os.makedirs(os.path.dirname(p), exist_ok=True); open(p, "w").write(s)
def get(p):
    try: return open(p).read()
    except OSError: return ""
# the phone below t2-powerd: screen off, an RTC, nothing that wakes
for p, s in {"/sys/class/drm/card1-DSI-1/status": "connected", "/sys/class/drm/card1-DSI-1/dpms": "Off", "/sys/class/rtc/rtc0/wakealarm": "", "/sys/power/wakeup_count": "7", "/sys/power/mem_sleep": "s2idle", "/sys/power/state": "", "/sys/power/suspend_stats/success": "0", "/proc/net/tcp": "", "/proc/net/tcp6": "", "/proc/mounts": "", "/proc/interrupts": ""}.items(): put(R + p, s)
os.makedirs(R + "/dev/input"); os.makedirs(T + "/hooks")
put(T + "/t2.conf", "suspend_delay = 0\npoll_ms = 100\nconnector = DSI-1\ninhibit_on_nbd_root = no\npower_key = no\ndbus_modem = no\ngpu_boost = no\nbattery = no\nmaintenance =\nwake_grace_other = 0\nwake_grace_alarm = 60\nbackoff = 0\ndry_run = yes\nhooks_dir = %s/hooks\n" % T)
# PipeWire: three outputs with volumes in files; pw-play "plays" half a second
SINKS = {"40": "alsa_output.platform-sound.HiFi__Earpiece__sink", "50": "alsa_output.platform-sound.HiFi__Speaker__sink", "86": "bluez_output.X.1"}
for i, v in (("40", "0.30 0"), ("50", "0.10 1"), ("86", "0.55 0")): put(T + "/vol/" + i, v)
put(T + "/default", "86")
tools = {
 "pw-play": 'echo "$(date +%%s.%%N) start $*" >> %s/play; [ -f %s/broken ] && exit 1; sleep 0.5' % (T, T),
 "pw-cli": "cat <<'X'\n" + "".join('\tid %s, type PipeWire:Interface:Node/3\n \t\tnode.name = "%s"\n \t\tmedia.class = "Audio/Sink"\n' % x for x in SINKS.items()) + "X\n[ -f %s/stream ] && printf '\tid 99, type PipeWire:Interface:Node/3\n \t\tnode.name = \"gnome-clocks\"\n \t\tmedia.class = \"Stream/Output/Audio\"\n'; true" % T,
 "wpctl": 'V=%s/vol/$2; case $1 in inspect) case $(cat %s/default) in 50) n=%s;; *) n=%s;; esac; echo "  * node.name = \\"$n\\"";;\nget-volume) read a m < $V; [ $m = 1 ] && echo "Volume: $a [MUTED]" || echo "Volume: $a";;\nset-volume) read a m < $V; echo "$3 $m" > $V;; set-mute) read a m < $V; echo "$a $3" > $V;; esac' % (T, T, SINKS["50"], SINKS["86"])}
for n, s in tools.items(): put(T + "/bin/" + n, "#!/bin/bash\n" + s + "\n"); os.chmod(T + "/bin/" + n, 0o755)
os.makedirs(T + "/schemas")
for f in (os.environ["CLOCKS_SCHEMA"], H + "/../data/org.a22x.alarm.gschema.xml"): put(T + "/schemas/" + os.path.basename(f), open(f).read())
sp.run(["glib-compile-schemas", T + "/schemas"], check=True)
os.makedirs(T + "/run", mode=0o700)
E = dict(os.environ, PATH=T + "/bin:/usr/bin", GSETTINGS_SCHEMA_DIR=T + "/schemas", XDG_RUNTIME_DIR=T + "/run", A22X_ALARM_POWERD=T + "/t2.sock", LC_ALL="uk_UA.UTF-8", TZ="Europe/Berlin")
os.environ["TZ"] = "Europe/Berlin"; time.tzset()
class Stand:
    def __init__(s):
        s.p = sp.Popen([sys.executable, H + "/session.py"], stdin=sp.PIPE, stdout=sp.PIPE, text=True, env=E); s.q = queue.Queue(); s.seen = []
        threading.Thread(target=lambda: [s.q.put(json.loads(l)) for l in s.p.stdout], daemon=True).start(); s.wait("ready")
    def wait(s, what, limit=5.0, **k):
        end = time.time() + limit
        while time.time() < end:
            try: m = s.q.get(timeout=max(0.01, end - time.time()))
            except queue.Empty: break
            m["at"] = time.time(); s.seen.append(m)
            if m["what"] == what and all(m.get(a) == b for a, b in k.items()): return m
        raise AssertionError("no %s %s within %.0f s" % (what, k, limit))
    def quiet(s, what, limit):
        try: m = s.wait(what, limit)
        except AssertionError: return
        raise AssertionError("unexpected %s" % m)
    def tell(s, line): s.p.stdin.write(line + "\n"); s.p.stdin.flush(); return s.wait("done", line=line)
def gset(key, value): sp.run(["gsettings", "set", "org.gnome.clocks", key, value], env=E, check=True)
def glist(): return sp.run(["gsettings", "get", "org.gnome.clocks", "alarms"], env=E, check=True, capture_output=True, text=True).stdout
def row(ident, when, days=(), name="", snooze=10, extra=""):
    w = datetime.fromtimestamp(when).astimezone()
    return "{'name': <'%s'>, 'id': <'%s'>, 'hour': <%d>, 'minute': <%d>, 'ring_time': <'%s'>, 'days': <%s>, 'snooze_minutes': <%d>, 'ring_minutes': <5>%s}" % (name, ident, w.hour, w.minute, w.isoformat(timespec="seconds"), list(days) or "@ai []", snooze, extra)
def ring_time(ident):
    m = re.search(r"\{[^{}]*'id': <'%s'>[^{}]*\}" % ident, glist()); m = m and re.search(r"'ring_time': <'([^']+)'>", m[0])
    return datetime.fromisoformat(m[1]).timestamp() if m else None
log = open(T + "/log", "w")
def service(): return sp.Popen([ALARM], env=E, stderr=log)
def powerd(): return sp.Popen([POWERD, "-f", "-r", R, "-s", T + "/t2.sock", "-c", T + "/t2.conf"], stderr=open(T + "/t2.log", "a"), stdout=sp.DEVNULL)
def t2(): return sp.run([POWERD, "ctl", "status"], env=dict(E, T2_POWERD_SOCK=T + "/t2.sock"), capture_output=True, text=True, timeout=10).stdout
def until(f, limit=5.0):
    end = time.time() + limit
    while time.time() < end:
        if f(): return True
        time.sleep(0.05)
    return False
def plays(): return get(T + "/play").splitlines()
def vols(): return {SINKS[i].split("__")[1] if "__" in SINKS[i] else "headset": get(T + "/vol/" + i).split() for i in SINKS}
OWN = {"Earpiece": ["0.30", "0"], "Speaker": ["0.10", "1"], "headset": ["0.55", "0"]}
def ok(c, text): assert c, text
B = Stand(); B.tell("own shell")
def end(s):
    s.terminate(); s.wait(5); put(T + "/play"); gset("alarms", "[]")

def closed_and_asleep():
    "Clocks closed, phone asleep: RTC 15 s earlier, awake, exact, both outputs, Stop"
    due = int(time.time()) + 36; gset("alarms", "[%s]" % row("a", due, name="Робота", extra=", 'later': <'x'>")); s = service()
    ok(until(lambda: "alarm a22x-clock %d ui" % (due - 15) in t2(), 12), t2()); ok("lease a22x-clock" not in t2(), "held too early")
    n = B.wait("notify", 40); late = n["at"] - due; ok(-0.2 < late < 1.5, "late %.2f" % late)
    ok("RTC alarm" in get(T + "/t2.log") and "alarm a22x-clock fired" in get(T + "/t2.log"), "no sleep up to the RTC")
    ok(n["title"] == "Будильник" and n["body"].endswith("  Робота") and n["actions"] == ["app.stop-alarm::all", "Вимкнути", "app.snooze-alarm::all", "Відкласти"], n)
    ok(n["hints"]["urgency"] == 2 and n["hints"]["desktop-entry"] == "org.gnome.clocks" and n["hints"]["category"].endswith(".alarm") and n["timeout"] == 0, n)
    ok("lease a22x-clock" in t2(), "not held"); time.sleep(2.5); p = plays(); first = float(p[0].split()[0]) - due
    ok(-0.2 < first < 1.5, "sound late %.2f" % first); ok(any("Speaker" in l for l in p) and any("bluez" in l for l in p) and not any("Earpiece" in l for l in p), p)
    ok(vols() == {"Earpiece": ["0.30", "0"], "Speaker": ["0.80", "0"], "headset": ["0.80", "0"]}, vols())
    B.tell("press app.stop-alarm::all"); B.wait("close", id=n["id"]); ok(until(lambda: vols() == OWN), vols()); c = len(plays()); time.sleep(1.2); ok(len(plays()) == c, "still plays")
    ok(ring_time("a") is None and "'later': <'x'>" in glist() and "Робота" in glist(), glist()); ok(until(lambda: not re.search("^(lease|alarm) a22x-clock", t2(), re.M), 12), t2())
    end(s); return "notification %+.2f s, sound %+.2f s" % (late, first)
def snooze_and_repeat():
    "Snooze, then every day: swept away counts as Snooze; two in one minute are one notification"
    due = int(time.time()) + 4; gset("alarms", "[%s, %s]" % (row("a", due, name="A"), row("b", due, days=range(1, 8), name="B"))); s = service(); n = B.wait("notify", 8)
    ok(n["body"].count("\n") == 1, n); B.tell("press app.snooze-alarm::all"); B.wait("close"); ok(until(lambda: ring_time("a") == due + 600 == ring_time("b")), glist())
    ok(until(lambda: "alarm a22x-clock %d ui" % (due + 585) in t2(), 12), t2()); due = int(time.time()) + 3; gset("alarms", "[%s]" % row("b", due, days=range(1, 8)))
    B.wait("notify", 8); B.tell("sweep"); ok(until(lambda: ring_time("b") == due + 600), glist())
    due = int(time.time()) + 3; gset("alarms", "[%s]" % row("b", due, days=range(1, 8))); B.wait("notify", 8); B.tell("press app.stop-alarm::all"); ok(until(lambda: ring_time("b") and 86000 < ring_time("b") - due <= 86400), glist()); end(s)
def was_off():
    "The phone was off: one is said as missed, one is still within its five minutes and rings"
    now = int(time.time()); gset("alarms", "[%s, %s]" % (row("old", now - 7200, name="Потяг"), row("new", now - 60))); s = service(); m = B.wait("notify", 8); n = B.wait("notify", 8)
    ok(m["title"] == "Пропущений будильник" and "Потяг" in m["body"] and m["hints"]["urgency"] == 1 and "." in m["body"], m); ok(n["title"] == "Будильник", n); ok(ring_time("old") is None, glist())
    B.tell("press app.stop-alarm::all"); B.wait("close"); B.quiet("notify", 1.5); end(s)
def clocks_open():
    "Clocks is open: no second notification, nothing written over its list; without a sound of its own ours is on both, with it only the loudspeaker is added"
    B.tell("own clocks"); due = int(time.time()) + 4; gset("alarms", "[%s]" % row("a", due)); before = glist(); s = service(); time.sleep(7)
    p = plays(); ok(any("bluez" in l for l in p) and any("Speaker" in l for l in p), p); put(T + "/stream"); time.sleep(6); put(T + "/play"); time.sleep(1.5); p = plays(); ok(p and all("Speaker" in l for l in p), p); os.unlink(T + "/stream"); ok(not [m for m in B.seen if m["what"] == "notify" and m["at"] > due], "a second notification"); ok(glist() == before, "written")
    gset("alarms", "[%s]" % row("a", due + 600)); ok(until(lambda: vols() == OWN), vols())
    # closed while it is snoozed, then it is ours
    due = int(time.time()) + 4; gset("alarms", "[%s]" % row("a", due)); time.sleep(1); B.tell("drop clocks"); B.wait("notify", 8); B.tell("press app.stop-alarm::all"); ok(until(lambda: ring_time("a") is None), glist()); end(s)
def in_a_call():
    "During a call: a quiet play now and then, no volume is touched; the call ends: full"
    B.tell("own audio"); B.tell("call 1"); due = int(time.time()) + 3; gset("alarms", "[%s]" % row("a", due)); s = service(); B.wait("notify", 8); time.sleep(4)
    p = plays(); ok(len(p) == 1 and "--volume 0.15" in p[0] and "--target" not in p[0], p); ok(vols() == OWN, vols()); B.tell("call 0"); ok(until(lambda: any("Speaker" in l for l in plays())), plays())
    B.tell("press app.stop-alarm::all"); ok(until(lambda: vols() == OWN), vols()); B.tell("drop audio"); end(s)
def things_break():
    "t2-powerd restarts, the shell restarts, the service is killed while it rings, no headset or sound file works"
    global P
    due = int(time.time()) + 40; gset("alarms", "[%s]" % row("a", due)); s = service(); want = "alarm a22x-clock %d ui" % (due - 15); ok(until(lambda: want in t2(), 12), t2())
    P.kill(); P.wait(); P = powerd(); ok(until(lambda: want in t2(), 12), t2()); due = int(time.time()) + 2; gset("alarms", "[%s]" % row("a", due)); B.wait("notify", 8); time.sleep(1); ok(vols()["Speaker"] == ["0.80", "0"], vols())
    s.send_signal(signal.SIGKILL); s.wait(); s = service(); B.wait("notify", 8); time.sleep(1); ok(vols()["Speaker"] == ["0.80", "0"], vols())
    B.tell("drop shell"); B.tell("own shell"); B.wait("notify", 5); put(T + "/broken"); put(T + "/play"); time.sleep(6); p = plays(); ok(any("beep.wav" in l and "--target" not in l for l in p), p[-3:]); os.unlink(T + "/broken")
    B.tell("press app.stop-alarm::all"); ok(until(lambda: vols() == OWN), vols()); end(s)
def clocks_counts():
    "A timer runs in Clocks: the phone is held awake as long as it does"
    x = sp.Popen([sys.executable, "-c", "import dbus,dbus.service,time\nb=dbus.SessionBus();n=dbus.service.BusName('org.gnome.clocks',b)\ne=time.time()+13\nwhile time.time()<e: time.sleep(.1)\ntime.sleep(60)"], env=E); s = service()
    ok(until(lambda: "lease a22x-clock" in t2(), 9), t2()); ok(until(lambda: "\nlease" not in t2(), 16), "held for ever"); x.kill(); x.wait(); end(s)
P = powerd(); bad = 0
for f in (closed_and_asleep, snooze_and_repeat, was_off, clocks_open, in_a_call, things_break, clocks_counts):
    if len(sys.argv) > 3 and f.__name__ not in sys.argv[3:]: continue
    try: r = f(); print("ok  ", f.__name__, "-", f.__doc__, "[%s]" % r if r else "", flush=True)
    except Exception as e: bad += 1; print("FAIL", f.__name__, "-", type(e).__name__, str(e)[:700], flush=True); sp.run(["pkill", "-x", "a22x-alarm"]); gset("alarms", "[]"); put(T + "/play"); [put(T + "/vol/" + i, " ".join(OWN[k])) for i, k in (("40", "Earpiece"), ("50", "Speaker"), ("86", "headset"))]; subst = [B.tell(x) for x in ("drop clocks", "drop audio", "own shell")]
P.kill(); print(get(T + "/log")[-900:] if bad else "", end=""); print("PASS" if not bad else "FAIL"); sys.exit(bad)
