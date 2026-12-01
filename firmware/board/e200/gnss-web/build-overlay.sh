#!/bin/sh
set -eu

if [ "$#" -ne 2 ]; then
    echo "Usage: $0 /path/to/busybox-1.35.0.tar.bz2 /path/to/e200-gnss-web-rootfs.tar.gz" >&2
    exit 2
fi
src=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH='' cd -- "$src/../../../.." && pwd)
archive=$1
output=$2
vitis=/opt/Xilinx/Vitis/2022.2/gnu/aarch32/lin/gcc-arm-linux-gnueabi/bin/arm-linux-gnueabihf-
cross=${CROSS_COMPILE:-$vitis}

# Use the checked version from this board's existing Buildroot download cache.
printf '%s  %s\n' faeeb244c35a348a334f4a59e44626ee870fb07b6884d68c10ae8bc19f83a694 "$archive" | sha256sum -c -
work=$(mktemp -d "${TMPDIR:-/tmp}/e200-web.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

tar -xjf "$archive" -C "$work"
bb=$work/busybox-1.35.0
make -C "$bb" CROSS_COMPILE="$cross" allnoconfig
# BusyBox 1.35.0 truncates the implicit index under CGI but restores it
# only under BASIC_AUTH. Restore it for the same feature condition.
patch -d "$bb" -p1 < "$src/busybox-httpd-implicit-index.patch"
# This BusyBox Kconfig's allnoconfig resets booleans even with KCONFIG_ALLCONFIG.
# Replace only the selected values, then resolve any newly visible defaults.
while IFS= read -r line; do
    case "$line" in
        CONFIG_*=*) option=${line%%=*} ;;
        '# CONFIG_'*' is not set') option=${line#\# }; option=${option%% *} ;;
        *) continue ;;
    esac
    sed -i -e "/^$option=/d" -e "/^# $option is not set$/d" "$bb/.config"
    printf '%s\n' "$line" >> "$bb/.config"
done < "$src/busybox.config"
yes '' | make -C "$bb" CROSS_COMPILE="$cross" oldconfig
# Fail closed if the fragment was ignored or any server-side extensions appear.
grep -qx 'CONFIG_HTTPD=y' "$bb/.config"
grep -qx 'CONFIG_STATIC=y' "$bb/.config"
grep -qx 'CONFIG_SH_IS_NONE=y' "$bb/.config"
grep -qx 'CONFIG_FEATURE_HTTPD_CGI=y' "$bb/.config"
for feature in BASIC_AUTH CONFIG_WITH_SCRIPT_INTERPR PROXY; do
    grep -qx "# CONFIG_FEATURE_HTTPD_$feature is not set" "$bb/.config"
done
make -C "$bb" -j "${JOBS:-4}" CROSS_COMPILE="$cross" EXTRA_CFLAGS='-mcpu=cortex-a9 -mfpu=neon'

cmake -S "$repo" -B "$work/cmake" -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="${cross}gcc" \
    -DCMAKE_C_FLAGS='-mcpu=cortex-a9 -mfpu=neon' -DCMAKE_EXE_LINKER_FLAGS=-static \
    -DGNSS_TESTS=OFF -DGNSS_RADIO=ON
cmake --build "$work/cmake" --target e200-web-digital e200-web-board-id e200-web-tx e200-web-tx-supervisor gnss-ps e200-lvds-check -j "${JOBS:-4}"

root=$work/overlay
install -D -m 0755 "$bb/busybox" "$root/usr/lib/e200-gnss-web/httpd"
install -D -m 0755 "$work/cmake/app/ps/e200-web-board-id" "$root/usr/lib/e200-gnss-web/board-id"
install -D -m 0755 "$src/S60e200-gnss-web" "$root/etc/init.d/S60e200-gnss-web"
install -D -m 0644 "$src/index.html" "$root/usr/share/e200-gnss-web/index.html"
for asset in tx.js coastline.svg; do install -D -m 0644 "$src/$asset" "$root/usr/share/e200-gnss-web/$asset"; done
install -D -m 0755 "$work/cmake/app/ps/e200-web-digital" "$root/usr/share/e200-gnss-web/cgi-bin/digital"
install -D -m 0755 "$work/cmake/app/ps/e200-web-tx" "$root/usr/share/e200-gnss-web/cgi-bin/tx"
install -D -m 0755 "$work/cmake/app/ps/e200-web-tx-supervisor" "$root/usr/lib/e200-gnss-web/tx-supervisor"
install -D -m 0750 "$work/cmake/app/ps/gnss-ps" "$root/usr/lib/e200-gnss-web/gnss-ps-diag"
install -D -m 0750 "$work/cmake/app/e200-lvds-check" "$root/usr/lib/e200-gnss-web/e200-lvds-check"
install -D -m 0750 "$src/tx-runner" "$root/usr/lib/e200-gnss-web/tx-runner"
spi_module="$repo/firmware/build/e200-tx-bench-spi/module/spidev.ko"
install -D -m 0644 "$spi_module" "$root/usr/lib/e200-gnss-web/spidev.ko"
for overlay in ad9361-tx-bench gnss-nav-tx; do
    dtc -q -@ -I dts -O dtb -o "$root/usr/lib/e200-gnss-web/$overlay.dtbo" \
        "$repo/firmware/board/e200/linux/$overlay-overlay.dts"
    chmod 0644 "$root/usr/lib/e200-gnss-web/$overlay.dtbo"
done
install -D -m 0644 "$repo/reference/gps-sdr-sim/brdc0010.22n" "$root/usr/share/e200-gnss-data/brdc0010.22n"
install -D -m 0644 "$repo/reference/gps-sdr-sim/LICENSE" "$root/usr/share/e200-gnss-data/LICENSE"
# Include overlay directories explicitly so they remain readable with umask 077.
tar -czf "$work/overlay.tar.gz" --owner=0 --group=0 -C "$root" \
    etc/init.d/S60e200-gnss-web usr/lib/e200-gnss-web usr/share/e200-gnss-web usr/share/e200-gnss-data
mv -- "$work/overlay.tar.gz" "$output"
