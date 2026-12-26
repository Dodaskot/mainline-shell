#!/bin/bash
# A22x: alarms out of the real sleep, nobody needed. About 3 minutes for each alarm; every one rings for ONE minute, aloud.
#   alarm-live.sh run USER [N]   screen off, no call; the USB cable may stay in (USB drops in the sleep). USER: the owner of the session, N (3) alarms
#   alarm-live.sh restore        put everything back (also done on every exit)
# Start it detached: systemd-run --unit=s25-alarm -p ExecStopPost="/run/s25/alarm-live.sh restore" /run/s25/alarm-live.sh run USER 3
# t2-powerd runs meanwhile with its own settings except that cable and SSH do not keep the phone awake. The owner's list is put aside, in RAM and in
# /var/tmp, and put back; it refuses to run when one of the owner's alarms is due within the time it needs. Result: /run/s25-alarm.txt
set -u; export LC_ALL=C
SAVE=/run/s25-alarm.save OUT=/run/s25-alarm.txt USB_OFF=/run/a22x-usb-off CONF=/etc/t2-powerd.conf KEEP=/var/tmp/s25-alarm.list
as() { runuser -u "$U" -- env XDG_RUNTIME_DIR="/run/user/$ID" DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/$ID/bus" "$@"; }
restore() {
	[ -f $SAVE ] || return 0
	. $SAVE
	systemctl stop s25-powerd 2>/dev/null
	as gsettings set org.gnome.clocks alarms "$(cat $KEEP)" && mv $KEEP $KEEP.done
	[ "$usb" = no ] && rm -f /run/a22x-usb-off
	systemctl start t2-powerd; rm -f /run/s25-alarm.save
}
case ${1:-} in restore) restore; exit 0;; run) U=${2:?USER} N=${3:-3};; *) sed -n 2,9p "$0"; exit 2;; esac
ID=$(id -u "$U") || exit 1
[ -f $SAVE ] && { echo "a run is active or was cut off: restore first"; exit 1; }
busctl get-property org.freedesktop.login1 /org/freedesktop/login1 org.freedesktop.login1.Manager BlockInhibited 2>/dev/null | grep -qw sleep && { echo "a call is active"; exit 1; }
grep -qi off /sys/class/drm/card*-DSI-1/dpms || { echo "switch the screen off first"; exit 1; }
as systemctl --user is-active -q a22x-alarm || { echo "a22x-alarm does not run in the session of $U"; exit 1; }
as gdbus call --session -d org.freedesktop.DBus -o /org/freedesktop/DBus -m org.freedesktop.DBus.NameHasOwner org.gnome.clocks | grep -q true && { echo "close Clocks first"; exit 1; }
old=$(as gsettings get org.gnome.clocks alarms) || { echo "no list of alarms"; exit 1; }
for t in $(grep -oE "'ring_time': <'[^']+'" <<< "$old" | cut -d"'" -f4); do s=$(date -d "$t" +%s); [ "$s" -gt "$(date +%s)" ] && [ "$s" -lt $(($(date +%s) + 200*N + 300)) ] && { echo "an alarm of the owner is due soon"; exit 1; }; done
printf '%s\n' "$old" > $KEEP; chmod 600 $KEEP
{ echo "U=$U ID=$ID"; [ -e $USB_OFF ] && echo usb=yes || echo usb=no; } > $SAVE
trap restore EXIT; trap 'exit 1' INT TERM
now=$(date +%s); list= dues=()
for i in $(seq "$N"); do d=$((now + 150 + 190*(i-1))); dues+=("$d")
	list+="${list:+, }{'name': <'test $i'>, 'id': <'s25-$i'>, 'hour': <$(date -d @$d +%-H)>, 'minute': <$(date -d @$d +%-M)>, 'ring_time': <'$(date -d @$d +%Y-%m-%dT%H:%M:%S%:z)'>, 'days': <@ai []>, 'snooze_minutes': <10>, 'ring_minutes': <1>}"; done
systemctl stop t2-powerd; touch $USB_OFF
{ grep -vE '^(inhibit_on_usb_host|inhibit_on_ssh)' $CONF; echo "inhibit_on_usb_host = no"; echo "inhibit_on_ssh = no"; } > /run/s25-t2.conf
systemd-run -q --unit=s25-powerd -p CPUAffinity=0 /usr/local/bin/t2-powerd -f -c /run/s25-t2.conf || exit 1
sleep 1; as gsettings set org.gnome.clocks alarms "[$list]"
vol() { as wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null; }
echo "== $(date '+%F %T') $N alarms; volume before: $(vol)" > $OUT
printf 'due\tawake_before_s\tsound_after_s\tplays\tscreen_on\tasleep_again\n' >> $OUT
for d in "${dues[@]}"; do	# this shell freezes with the phone and goes on when it wakes
	awake= sound= screen=no plays=0; last=$(date +%s)
	while t=$(date +%s.%N) && [ "${t%.*}" -lt $((d + 75)) ]; do
		[ $((${t%.*} - last)) -ge 5 ] && awake=$((d - ${t%.*})); last=${t%.*}	# a gap: it slept until now
		if [ "${t%.*}" -ge $((d - 2)) ]; then
			if grep -qs RUNNING /proc/asound/card*/pcm*p/sub*/status; then plays=$((plays+1)); [ -z "$sound" ] && sound=$(awk "BEGIN{printf \"%.1f\", $t-$d}"); fi
			grep -qi on /sys/class/drm/card*-DSI-1/dpms && screen=yes
			sleep 0.3
		else sleep 1; fi
	done
	printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$(date -d @$d +%T)" "${awake:-did not sleep}" "${sound:-NO SOUND}" $plays $screen "$(journalctl -q -u s25-powerd --since "@$((d+60))" 2>/dev/null | grep -c 'suspend (')" >> $OUT
done
{ echo "== volume after: $(vol)"; echo "== sleeps"; journalctl -q -u s25-powerd -o short-precise --no-pager --since "@$now" | grep -oE '[0-9:.]+ [^ ]+ .*(suspend \(.*|resumed after.*|alarm a22x-clock fired|awake for.*)' | sed -E 's/ [^ ]+ [^ ]+\]?:/ /' | cut -c1-170 | tail -40
  echo "== service"; journalctl -q --no-pager -o short-precise --since "@$now" _UID="$ID" _COMM=a22x-alarm | cut -d' ' -f3,6- | tail -20; echo "# done"; } >> $OUT
