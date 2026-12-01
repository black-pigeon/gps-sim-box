#!/bin/sh
# Run on the E200 as root with the staged upgrade directory and known SD hashes.
set -eu
stage=$1
base_sha=$2
bit_sha=$3
old=rootfs-gnss-rf-ab-12-web-live-2022-tx30.cpio.gz
new=rootfs-gnss-rf-ab-12-web-session-tx30.cpio.gz
bit=e200_gnss_rf_ab_12.bit
cd "$stage"
sha256sum -c SHA256SUMS
[ "$(devmem 0x43c10000 32)" = 0x474E000C ]
[ "$(head -n 1 /etc/e200-firmware-release)" = firmware=e200-gnss-rf-ab-12-web ]
[ ! -e /run/e200-gnss-tx/cleanup-required ]
exec 7>/run/e200-lvds-session.lock
flock -n 7
exec 9>/run/e200-lvds.lock
flock -n 9
[ ! -e /sys/bus/spi/devices/spi0.0 ] && [ ! -e /dev/spidev0.0 ]
[ "$(devmem 0x43c60008 32)" = 0x4E540040 ]
mountdir=$(mktemp -d /tmp/sd-web12-session.XXXXXX)
cleanup() { cd /; umount "$mountdir" 2>/dev/null || :; rmdir "$mountdir" 2>/dev/null || :; }
trap cleanup EXIT
mount -t vfat -o rw /dev/mmcblk0p1 "$mountdir"
cd "$mountdir"
[ "$(sha256sum "$old" | cut -d' ' -f1)" = "$base_sha" ]
[ "$(sha256sum "$bit" | cut -d' ' -f1)" = "$bit_sha" ]
cmp uEnv.txt "$stage/uEnv.previous"
[ ! -e "$new" ] && [ ! -e uEnv-web12-session.new ]
backup=$(mktemp -d ./backup-pre-web12-session.XXXXXX)
cp uEnv.txt "$backup/uEnv.txt"
cmp "$backup/uEnv.txt" "$stage/uEnv.previous"
printf 'ROLLBACK=%s/uEnv.txt\n' "$backup"
cp "$stage/$new" "$new"
cmp "$stage/$new" "$new"
cp "$stage/uEnv.txt" uEnv-web12-session.new
cmp "$stage/uEnv.txt" uEnv-web12-session.new
sync
mv -f uEnv-web12-session.new uEnv.txt
sync
cd /
umount "$mountdir"
mount -t vfat -o ro /dev/mmcblk0p1 "$mountdir"
cd "$mountdir"
sha256sum -c "$stage/SHA256SUMS"
cmp "$backup/uEnv.txt" "$stage/uEnv.previous"
printf 'SD_WEB12_SESSION_READBACK_OK\n'
