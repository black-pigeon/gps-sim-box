#!/bin/sh
# Run on the E200 from a verified RAM staging directory. Network load is
# supplied by a separate SSH stdin stream, so it exercises the real interface.
set -eu
cd "$1"
ms=$2
case "$ms" in ''|*[!0-9]*) exit 2;; esac
[ "$ms" -ge 1005 ] && [ "$ms" -le 1800000 ]
manager=/sys/class/fpga_manager/fpga0/state
radio=/sys/firmware/devicetree/base/amba_pl/axi_ad9361@43c00000/status
[ "$(head -n 1 /etc/e200-firmware-release)" = firmware=e200-gnss-digital-v4 ]
[ "$(cat "$manager")" = operating ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
sha256sum -c SHA256SUMS
boot=$(cat /proc/sys/kernel/random/boot_id)
cpu= io=
finish() {
    rc=$?
    trap - EXIT HUP INT TERM
    for pid in $cpu $io; do kill "$pid" 2>/dev/null || :; done
    for pid in $cpu $io; do wait "$pid" 2>/dev/null || :; done
    printf 'exit_code=%s\n' "$rc" > mixed.result.next
    mv -f mixed.result.next mixed.result
    exit "$rc"
}
trap finish EXIT
trap 'exit 130' HUP INT TERM
rx_counter=/sys/class/net/eth0/statistics/rx_bytes
block_counter=/sys/class/block/mmcblk0/stat
# This test applies read load to the SD, without modifying any boot files.
dd if=/dev/mmcblk0p1 of=/dev/null bs=65536 count=1 iflag=direct 2> dd-preflight.log
rx_start=$(cat "$rx_counter")
read_start=$(awk '{print $3}' "$block_counter")
: > mixed.ready
for i in $(seq 1 50); do
    [ -f network.ready ] && break
    sleep .1
done
[ -f network.ready ]
yes >/dev/null & cpu=$!
(
    while dd if=/dev/mmcblk0p1 of=/dev/null bs=65536 count=16 iflag=direct 2>dd-run.log; do sleep .05; done
    exit 1
) & io=$!
printf 'GPS8 mixed load: duration_ms=%s cpu_worker=%s sd_read_worker=%s boot_id=%s\n' "$ms" "$cpu" "$io" "$boot"
rc=0
./gnss-ps-diag run-v4-diag brdc0010.22n "$ms" 8 > mixed-ps.log 2>&1 || rc=$?
cat mixed-ps.log
rx_stop=$(cat "$rx_counter")
read_stop=$(awk '{print $3}' "$block_counter")
awk -v rx="$rx_start" -v rx_end="$rx_stop" -v rd="$read_start" -v rd_end="$read_stop" \
    'BEGIN {printf "rx_delta_bytes=%.0f sd_delta_sectors=%.0f\n", rx_end-rx, rd_end-rd; if (rx_end-rx<500000 || rd_end<=rd) exit 1}'
kill -0 "$cpu"
kill -0 "$io"
[ "$rc" = 0 ] || exit "$rc"
frames=$(( (ms + 99) / 100 ))
samples=$(awk -v ms="$ms" 'BEGIN { printf "%.0f", ms*7680 }')
grep -Eq "^E200 v4 DONE: committed=$frames sample=$samples expected=$samples .*channels=8 clipped=0$" mixed-ps.log
grep -Eq '^E200 v4 DIAG: .*min_prefinal_pending=[0-8] .*saw_nonzero_iq=1 terminal_iq=00000000 .*frame_count=[1-9][0-9]* ' mixed-ps.log
grep -Fx 'E200 v4 CLEAR: state=IDLE pending=0 committed=0' mixed-ps.log
[ "$(cat /proc/sys/kernel/random/boot_id)" = "$boot" ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
echo 'PASS: GPS8 mixed CPU, SSH ingress and SD read load'
