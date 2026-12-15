#!/bin/sh
# One bounded recovery per boot for the SIM2 cold-start race (15.12.2026: after "normal-held" the modem sometimes
# sends no new SIM2 card event; restarting a22x-modemd then resubmits the SIM2 profile). Never during a call.
# Dry run: A22X_KICK_DRY=1.
set -u
log() { echo "a22x-sim2-kick: $*"; }
STAMP=/run/a22x-sim2-kick.done
[ -e $STAMP ] && { log "already ran this boot"; exit 0; }
systemctl is-active -q a22x-modemd || { log "modemd not active"; exit 0; }
mmcli -m 1 >/dev/null 2>&1 || { log "no SIM2 modem object (no card / flight)"; exit 0; }
if journalctl -b -u a22x-modemd -o cat --no-pager | grep -q "SIM2 control profile-submitted"; then log "SIM2 profile submitted this boot: nothing to do"; exit 0; fi
if mmcli -m 1 | grep -q "access tech: lte"; then log "SIM2 already on LTE: nothing to do"; exit 0; fi
for m in 0 1; do mmcli -m $m --voice-list-calls 2>/dev/null | grep -q "Call/" && { log "call present: skip"; exit 0; }; done
touch $STAMP
if [ "${A22X_KICK_DRY:-0}" = 1 ]; then log "would restart a22x-modemd (dry run)"; exit 0; fi
log "SIM2 start stalled (no profile-submitted, not LTE): restarting a22x-modemd once"
systemctl restart a22x-modemd
