#!/bin/sh
# Run on the E200 RAM root filesystem, with the stock v4 or the TX bench PL.
set -eu
cd "$1"
stage=$(pwd -P)
case "$stage" in /tmp/e200-lvds.*) ;; *) exit 2 ;; esac
resident=${E200_NAV_CLOCK_RESIDENT:-no}
exec 7>/run/e200-lvds-session.lock
flock -n 7
exec 9>/run/e200-lvds.lock
if [ "$resident" = yes ]; then flock -sn 9; else flock -n 9; fi
sha256sum -c SHA256SUMS
if [ -e nav-iq.mode ]; then
    nav_mode=$(cat nav-iq.mode)
    case "$nav_mode" in nav-iq|nav-rf) ;; *) exit 2 ;; esac
    if [ "$nav_mode" = nav-rf ] && [ "${E200_NAV_RF_SHIELDED:-}" = yes ]; then
        if [ "${E200_LVDS_TX_TERMINATED:-}" = yes ] || [ "${E200_NAV_RF_CONDUCTED:-}" = yes ]; then
            echo 'Conflicting TX paths' >&2; exit 2
        fi
    elif [ "$nav_mode" = nav-rf ] && [ "${E200_NAV_RF_CONDUCTED:-}" = yes ]; then
        if [ "${E200_LVDS_TX_TERMINATED:-}" = yes ]; then
            echo 'Conflicting TX paths' >&2; exit 2
        fi
    elif [ "${E200_LVDS_TX_TERMINATED:-}" != yes ]; then
        echo 'Navigation bench requires a confirmed TX path' >&2; exit 2
    fi
fi
boot=$(cat /proc/sys/kernel/random/boot_id)
radio=/sys/firmware/devicetree/base/amba_pl/axi_ad9361@43c00000/status
manager=/sys/class/fpga_manager/fpga0
fwpath=/sys/module/firmware_class/parameters/path
spi=/sys/bus/spi/devices/spi0.0
overlay=/sys/kernel/config/device-tree/overlays/e200-lvds-check
nav_overlay=/sys/kernel/config/device-tree/overlays/e200-nav-trace
nav_applied=0
mounted=0
applied=0
module=0
load=0
started=0
quiet=0
clock_snapshot() {
    phase=$1
    flags=$(devmem 0x43c90008 32)
    dac=$(devmem 0x43ca0008 32)
    # Valid reference window in the requested mode and a completed DAC write.
    if [ "$((flags & 7))" -ne "$reference_flags" ] || [ "$((dac & 0x20000))" -eq 0 ]; then
        echo "Resident GPSDO not ready ($phase): flags=$flags dac=$dac" >&2
        return 1
    fi
    read -r uptime _ < /proc/uptime
    printf 'Resident GPSDO %s: flags=%s dac=%s uptime=%s\n' "$phase" "$flags" "$dac" "$uptime"
}
cleanup() {
    rc=$?
    trap - EXIT HUP INT TERM
    if [ "$started" = 1 ] && [ "$quiet" = 0 ]; then
        # Reassert hardware reset after any interrupted or incomplete setup.
        if printf '%s\n' "$reset_gpio" > /sys/class/gpio/export; then
            printf '%s\n' low > "/sys/class/gpio/gpio$reset_gpio/direction" || rc=1
            sleep .03
            printf '%s\n' in > "/sys/class/gpio/gpio$reset_gpio/direction" || rc=1
            printf '%s\n' "$reset_gpio" > /sys/class/gpio/unexport || rc=1
            echo 'RESETB cleanup attempted after incomplete setup'
        else
            echo 'RESETB cleanup failed' >&2
            rc=1
        fi
    fi
    if [ "$nav_applied" = 1 ]; then rmdir "$nav_overlay" || rc=1; fi
    if [ "$applied" = 1 ]; then rmdir "$overlay" || rc=1; fi
    if [ "$module" = 1 ]; then rmmod spidev || rc=1; fi
    if [ "$mounted" = 1 ]; then umount /sys/kernel/config || rc=1; fi
    if [ "$load" = 1 ]; then
        if printf '%s\n' baseline.bit.bin > "$manager/firmware" &&
           [ "$(cat "$manager/state")" = operating ] &&
           ./gnss-ps-diag status-v4 > restored.log && grep -q 'state=IDLE' restored.log; then
            echo 'RESTORED baseline v4 PL'
        else
            echo 'Failed to restore baseline PL' >&2
            rc=1
        fi
        printf '%s\000' "$oldpath" > "$fwpath" || rc=1
        printf '%s\n' "$oldflags" > "$manager/flags" || rc=1
    fi
    if [ ! -e "$spi" ] && [ ! -e /sys/module/spidev ] && [ ! -e /dev/spidev0.0 ] &&
       [ "$boot" = "$(cat /proc/sys/kernel/random/boot_id)" ]; then
        echo 'PASS: SPI overlay and module removed; same boot'
    else
        echo 'Failed to verify board cleanup' >&2
        rc=1
    fi
    if [ "$resident" = yes ] && [ "$rc" -eq 0 ]; then
        if [ "$(devmem 0x43c10008 32)" = "$E200_NAV_CLOCK_CAP" ] && clock_snapshot after; then
            echo 'PRESERVED resident clock PL'
        else
            rc=1
        fi
    fi
    printf 'exit_code=%s\n' "$rc" > result.tmp
    mv result.tmp result
    exit "$rc"
}
[ "$(head -n 1 /etc/e200-firmware-release)" = firmware=e200-gnss-digital-v4 ]
[ "$(uname -r)" = 5.15.0-xilinx ]
[ "$(cat "$manager/state")" = operating ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
[ "$(readlink -f /sys/class/spi_master/spi0/device/of_node)" = /sys/firmware/devicetree/base/axi/spi@e0006000 ]
[ ! -e "$spi" ] && [ ! -e /sys/module/spidev ] && [ ! -e /dev/spidev0.0 ]
if ps | awk '/gnss-ps|e200.*iq-capture/ && !/awk/ { found=1 } END { exit !found }'; then
    echo 'GNSS or IQ process active' >&2
    exit 1
fi
./gnss-ps-diag status-v4 > initial.log
grep -q 'state=IDLE' initial.log
reset_gpio=
for chip in /sys/class/gpio/gpiochip*; do
    if [ "$(cat "$chip/label")" = zynq_gpio ] && [ "$(cat "$chip/ngpio")" = 118 ]; then
        reset_gpio=$(($(cat "$chip/base") + 68))
        break
    fi
done
[ -n "$reset_gpio" ] && [ ! -e "/sys/class/gpio/gpio$reset_gpio" ]
trap cleanup EXIT
trap 'exit 130' HUP INT TERM
case "$resident" in
    yes)
        [ "${nav_mode:-}" = nav-rf ] && [ ! -e candidate.bit.bin ] && [ ! -e baseline.bit.bin ] &&
            [ -z "${E200_NAV_CLOCK_DAC:-}" ] || exit 2
        case "${E200_NAV_CLOCK_CAP:-}" in 0x434C4B01|0x434C4B02) ;; *) exit 2 ;; esac
        case "${E200_NAV_CLOCK_REFERENCE:-10mhz}" in
            10mhz) reference_flags=3 ;;
            pps) reference_flags=7 ;;
            *) exit 2 ;;
        esac
        ./gnss-ps-diag check-nav-profile
        [ "$(devmem 0x43c10008 32)" = "$E200_NAV_CLOCK_CAP" ]
        clock_snapshot before
        ;;
    no) ;;
    *) exit 2 ;;
esac
if [ -e candidate.bit.bin ]; then
    oldpath=$(cat "$fwpath")
    oldflags=$(cat "$manager/flags")
    load=1
    printf '%s\000' "$stage" > "$fwpath"
    printf '0\n' > "$manager/flags"
    printf '%s\n' candidate.bit.bin > "$manager/firmware"
    [ "$(cat "$manager/state")" = operating ]
    if [ -e nav-iq.mode ]; then
        ./gnss-ps-diag check-nav-profile
        if [ -n "${E200_NAV_CLOCK_CAP:-}" ]; then
            [ "$(devmem 0x43c10008 32)" = "$E200_NAV_CLOCK_CAP" ]
        fi
        if [ -n "${E200_NAV_CLOCK_DAC:-}" ]; then
            i=0
            while :; do
                flags=$(devmem 0x43c90008 32)
                [ "$((flags & 7))" -ne 3 ] || break
                i=$((i + 1))
                [ "$i" -lt 5 ] || { echo 'GPSDO reference unavailable'; exit 1; }
                sleep 1
            done
            code=$E200_NAV_CLOCK_DAC
            command=$(((code << 16) | (((flags ^ 8) & 8) >> 2)))
            devmem 0x43c90000 32 "$command"
            for i in 1 2 3 4; do
                sleep 1
                printf 'GPSDO flags=%s cycles=%s dac=%s\n' "$(devmem 0x43c90008 32)" "$(devmem 0x43ca0000 32)" "$(devmem 0x43ca0008 32)"
            done
            [ "$(($(devmem 0x43ca0008 32) & 0x3ffff))" = "$((0x20000 | code))" ]
        fi
        echo 'Loaded navigation PL; shell checked before optional AXI access'
    else
        [ "$(devmem 0x43c60008)" = 0x54580000 ] ||
            [ "$(($(devmem 0x43c60008) >> 16))" = "$((0x5458))" ]
        [ "$(devmem 0x43c60000)" = 0x00000000 ]
        echo 'Loaded TX bench PL; fixed-IQ ARM is clear'
    fi
fi
if ! awk '$2=="/sys/kernel/config" && $3=="configfs" { found=1 } END { exit !found }' /proc/mounts; then
    mount -t configfs none /sys/kernel/config
    mounted=1
fi
mkdir "$overlay"
applied=1
cat ad9361-tx-bench.dtbo > "$overlay/dtbo"
grep -qx applied "$overlay/status"
[ ! -e "$spi/driver" ]
insmod ./spidev.ko
module=1
printf '%s\n' spidev > "$spi/driver_override"
printf '%s\n' spi0.0 > /sys/bus/spi/drivers/spidev/bind
[ -c /dev/spidev0.0 ]
if [ -e nav-iq.mode ]; then
    mkdir "$nav_overlay"
    nav_applied=1
    cat gnss-nav-tx.dtbo > "$nav_overlay/dtbo"
    grep -qx applied "$nav_overlay/status"
fi
started=1
if [ -e nav-iq.mode ]; then
    set -- "--$nav_mode" nav.rnx nav.conf nav.gps1
    if [ "$nav_mode" = nav-iq ]; then set -- "$@" nav.trace; fi
    if ./e200-lvds-check "$@" > nav.log 2>&1; then
        cat nav.log
    else
        cat nav.log
        exit 1
    fi
    if [ "$nav_mode" = nav-iq ]; then
        sha256sum nav.gps1 nav.trace > nav-traces.sha256
    else
        sha256sum nav.gps1 > nav-traces.sha256
    fi
    quiet=1
    exit 0
fi
if [ -e fixed-iq.mode ]; then
    [ "$(($(devmem 0x43c70008) & 0x1fff0000))" = "$((0x00750000))" ]
    if grep -qx '7m68' fixed-iq.mode; then
        if ./e200-lvds-check --7m68 > lvds-7m68.log 2>&1; then
            cat lvds-7m68.log
        else
            cat lvds-7m68.log
            exit 1
        fi
        if ./e200-lvds-check --fixed-iq --7m68 > fixed-7m68.log 2>&1; then
            cat fixed-7m68.log
            mv fixed-iq.trace fixed-7m68.trace
        else
            cat fixed-7m68.log
            exit 1
        fi
        sha256sum fixed-7m68.trace > fixed-traces.sha256
        quiet=1
        exit 0
    fi
    grep -qx 'fixed-iq' fixed-iq.mode
    for rate in 30m72 61m44; do
        set -- --fixed-iq
        if [ "$rate" = 61m44 ]; then set -- "$@" --61m44; fi
        if ./e200-lvds-check "$@" > "fixed-$rate.log" 2>&1; then
            cat "fixed-$rate.log"
            mv fixed-iq.trace "fixed-$rate.trace"
        else
            cat "fixed-$rate.log"
            exit 1
        fi
    done
    sha256sum fixed-30m72.trace fixed-61m44.trace > fixed-traces.sha256
    quiet=1
    exit 0
fi
if ./e200-lvds-check > lvds-30m72.log 2>&1; then
    cat lvds-30m72.log
else
    cat lvds-30m72.log
    exit 1
fi
if ./e200-lvds-check --61m44 > lvds-61m44.log 2>&1; then
    cat lvds-61m44.log
else
    cat lvds-61m44.log
    exit 1
fi
quiet=1
