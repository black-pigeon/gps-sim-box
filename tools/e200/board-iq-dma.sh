#!/bin/sh
# Temporary lab run only; paths point to tmpfs, and no reboot or SD write is needed.
set -eu
cd "$1"
stage=$(pwd -P)
case "$stage" in /tmp/e200-iq-dma.*) ;; *) exit 2 ;; esac
manager=/sys/class/fpga_manager/fpga0
fwpath=/sys/module/firmware_class/parameters/path
overlay=/sys/kernel/config/device-tree/overlays/e200-iq-dma
radio=/sys/firmware/devicetree/base/amba_pl/axi_ad9361@43c00000/status
boot=$(cat /proc/sys/kernel/random/boot_id)
oldpath=$(cat "$fwpath")
oldflags=$(cat "$manager/flags")
loaded=0
module=0
mounted=0
created=0
pid=

declare_result() {
    result=$?
    trap - EXIT HUP INT TERM
    set +e
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; fi
    clean=1
    if [ "$module" = 1 ]; then rmmod gnss_iq || clean=0; fi
    if [ "$created" = 1 ] && [ "$clean" = 1 ]; then rmdir "$overlay" || clean=0; fi
    if [ "$loaded" = 1 ]; then
        if [ "$clean" = 1 ] && printf '%s\n' baseline.bit.bin > "$manager/firmware" &&
           [ "$(cat "$manager/state")" = operating ] &&
           [ "$(cat /proc/sys/kernel/random/boot_id)" = "$boot" ] &&
           [ "$(tr -d '\000' < "$radio")" = disabled ] &&
           ./gnss-ps-diag status-v4 > restored.log &&
           grep -q 'state=IDLE' restored.log; then
            printf 'RESTORED original v4; same boot_id=%s\n' "$boot"
        else
            echo 'RESTORE FAILED; original SD boot files were never modified'
            result=1
        fi
    fi
    printf '%s\000' "$oldpath" > "$fwpath" || result=1
    printf '%s\n' "$oldflags" > "$manager/flags" || result=1
    if [ "$mounted" = 1 ]; then umount /sys/kernel/config || result=1; fi
    printf 'exit_code=%s\n' "$result" > result.tmp
    mv result.tmp result
    exit "$result"
}
trap declare_result EXIT
trap 'exit 130' HUP INT TERM

sha256sum -c SHA256SUMS
[ "$(head -n 1 /etc/e200-firmware-release)" = firmware=e200-gnss-digital-v4 ]
[ "$(cat "$manager/state")" = operating ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
[ ! -e /dev/gnss-iq ] && [ ! -d /sys/module/gnss_iq ]
./gnss-ps-diag status-v4 | tee initial.log
grep -q 'state=IDLE' initial.log
if ! grep -q '^configfs /sys/kernel/config ' /proc/mounts; then
    mount -t configfs configfs /sys/kernel/config
    mounted=1
fi
[ -d "${overlay%/*}" ] && [ ! -d "$overlay" ]
printf 'boot_id=%s\n' "$boot"
grep '^Cma' /proc/meminfo
printf '%s\000' "$stage" > "$fwpath"
printf '0\n' > "$manager/flags"
loaded=1
printf '%s\n' candidate.bit.bin > "$manager/firmware"
[ "$(cat "$manager/state")" = operating ]
mkdir "$overlay"
created=1
cat gnss-iq-runtime.dtbo > "$overlay/dtbo"
[ "$(cat "$overlay/status")" = applied ]
insmod ./gnss_iq.ko
module=1
[ -c /dev/gnss-iq ]
./gnss-iq-capture ramp > ramp.iqcap 2> ramp.log
# Force DMA timeout with no active GNSS scene. The output must remain empty.
if ./gnss-iq-capture gps 16 > timeout.iqcap 2> timeout.log; then
    echo 'Expected no-source timeout'; exit 1
fi
[ ! -s timeout.iqcap ]
grep -q 'timed out' timeout.log
./gnss-iq-capture ramp 65538 > recovery.iqcap 2> recovery.log

./gnss-iq-capture gps > gps.iqcap 2> capture.log &
pid=$!
for _ in $(seq 1 100); do
    grep -Fxq 'IQ ARMED: mode=gps samples=1536000' capture.log && break
    kill -0 "$pid"
    sleep .02
done
grep -Fxq 'IQ ARMED: mode=gps samples=1536000' capture.log
./gnss-ps-diag run-scene-v4-trace brdc0010.22n gps-v4-static.conf frames.gps1 > scene.log 2>&1
wait "$pid"
pid=
grep -Eq '^E200 v4 DONE: committed=11 sample=7718400 expected=7718400 .*channels=8 clipped=0$' scene.log
sha256sum ramp.iqcap recovery.iqcap gps.iqcap frames.gps1 > captures.sha256
cat ramp.log timeout.log recovery.log capture.log scene.log
cat /proc/interrupts > interrupts.log
dmesg > dmesg.log
printf 'CAPTURED ramp, no-source failure recovery, and GPS digital IQ\n'
