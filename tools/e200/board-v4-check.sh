#!/bin/sh
set -eu
cd "$1"
sha256sum -c SHA256SUMS
manager=/sys/class/fpga_manager/fpga0/state
radio=/sys/firmware/devicetree/base/amba_pl/axi_ad9361@43c00000/status
[ "$(head -n 1 /etc/e200-firmware-release)" = firmware=e200-gnss-digital-v4 ]
[ "$(cat "$manager")" = operating ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
boot=$(cat /proc/sys/kernel/random/boot_id)
printf 'boot_id=%s\n' "$boot"
runner=./gnss-ps-diag
fixture=brdc0010.22n
$runner status-v4 | tee initial-status.log
grep -Fx 'E200 v4 STATUS: state=IDLE pending=0 committed=0 sample=0 iq=00000000 clipped=0' initial-status.log
$runner run-scene-v4 "$fixture" gps-v4-static.conf > scenario.log
cat scenario.log
grep -Fq 'channels=8 samples=7718400 prns=16,26,27,3,32,21,8,1' scenario.log
grep -Eq '^E200 v4 DONE: committed=11 sample=7718400 expected=7718400 .*channels=8 clipped=0$' scenario.log
grep -Eq '^E200 v4 DIAG: .*min_prefinal_pending=[0-8] .*saw_nonzero_iq=1 terminal_iq=00000000 .*frame_count=5 ' scenario.log
$runner run-v4-starve "$fixture" 1005 8 > starve.log
cat starve.log
grep -Fx 'E200 v4 STARVE: state=3 committed=6 sample=4608000 expected=4608000 pending=0 clipped=0 saw_nonzero_iq=1 terminal_iq=00000000' starve.log
grep -Fx 'E200 v4 CLEAR: state=IDLE pending=0 committed=0' starve.log
$runner run-v4-crc "$fixture" 1005 8 > crc.log
cat crc.log
grep -Fx 'E200 v4 CRC: rejected=1 state=IDLE pending=0 committed=0' crc.log
grep -Eq '^E200 v4 DONE: committed=11 sample=7718400 expected=7718400 .*channels=8 clipped=0$' crc.log

pid=
stop_child() {
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; fi
}
trap stop_child EXIT
trap 'exit 130' HUP INT TERM
$runner run-v4-diag "$fixture" 5005 8 > kill.log 2>&1 &
pid=$!
for i in $(seq 1 100); do
    grep -Fxq 'E200 v4 ARMED' kill.log && break
    kill -0 "$pid"
    sleep .02
done
grep -Fxq 'E200 v4 ARMED' kill.log
kill -KILL "$pid"
if wait "$pid"; then echo 'Expected SIGKILL' >&2; exit 1; fi
pid=
sleep 1.2
$runner status-v4 > killed-status.log
cat killed-status.log
awk '/^E200 v4 STATUS: state=FAULT pending=0 committed=[0-9]+ sample=[0-9]+ iq=00000000 clipped=0$/ {
    split($6,c,"="); split($7,s,"="); if(c[2] >= 6 && s[2]==768000*c[2]) ok=1
} END { exit !ok }' killed-status.log
$runner run-v4-diag "$fixture" 1005 8 > recovery.log
cat recovery.log
grep -Eq '^E200 v4 DONE: committed=11 sample=7718400 expected=7718400 .*channels=8 clipped=0$' recovery.log
grep -Fx 'E200 v4 CLEAR: state=IDLE pending=0 committed=0' recovery.log
[ "$(cat /proc/sys/kernel/random/boot_id)" = "$boot" ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
echo 'PASS: RAM diagnostics, CRC rejection, starvation, SIGKILL and session recovery'
