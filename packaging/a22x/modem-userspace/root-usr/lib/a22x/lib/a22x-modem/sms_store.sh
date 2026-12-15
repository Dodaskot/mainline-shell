#!/bin/sh
# Runs on the phone. Writes every incoming SMS to disk and confirms it to the module only after the file was synced
# and read back. The file name is a hash of the message, so a repeated delivery does not create a second copy.
# v2 (n084+): the module's inbox2 adds the source SIM ("seq lane hex", lane 1 = SIM2); files are then named
# <hash>.sim1.hex / <hash>.sim2.hex so the same frame on both cards stays two messages. Without inbox2 (older
# module) the original "<hash>.hex" naming is kept.
umask 077; B=${A22X_SMS_DEBUGFS:-/sys/kernel/debug/a22x_sms}; F=$B/inbox; F2=$B/inbox2
I=${A22X_SMS_DIR:-/var/lib/a22x-sms}/inbox; S=${A22X_SMS_DIR:-/var/lib/a22x-sms}/status
mkdir -p $I || exit 1
echo "started $(cut -d' ' -f1 /proc/uptime)" > $S
store() { # $1 seq, $2 suffix ('' or .simN), $3 hex
  q=$1; h=$3
  # bytes 3-5 (cause, id) may differ between deliveries of one message: hash the rest
  n=$(printf %s "$(printf %s "$h" | cut -c1-4,11-)" | sha256sum | cut -c1-32); f=$I/$n$2.hex
  [ -s $f ] || { printf '%s\n' "$h" > $f.tmp && sync $f.tmp && mv $f.tmp $f && sync $I; }
  g=$(cat $f 2>/dev/null)
  if [ -n "$g" ] && [ "$(printf %s "$g" | cut -c1-4,11-)" = "$(printf %s "$h" | cut -c1-4,11-)" ]; then
    echo "$q" > $F && echo "stored and confirmed $q$2 at $(cut -d' ' -f1 /proc/uptime)" >> $S
  fi
}
while :; do sleep ${A22X_SMS_TICK:-0.5}; [ -e $F ] || continue
  if [ -e $F2 ]; then
    while read -r q l h; do
      [ -n "$h" ] || continue
      case $l in 0) store "$q" .sim1 "$h";; 1) store "$q" .sim2 "$h";; *) ;; esac
    done < $F2 2>/dev/null
  else
    while read -r q h; do [ -n "$h" ] || continue; store "$q" '' "$h"; done < $F 2>/dev/null
  fi
  [ -n "$A22X_SMS_ONCE" ] && exit 0
done
