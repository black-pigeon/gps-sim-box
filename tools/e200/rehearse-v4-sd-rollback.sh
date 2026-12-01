#!/usr/bin/env bash
# Exercise the deployed selector and backup layout on a disposable image file.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
base=${1:-$root/images/e200-gnss-lab/e200-gnss-sd.img}
update=${2:-$root/artifacts/e200-ps-pl/v4-board/sd-update}
[[ -f $base && ! -L $base && -d $update ]]
mkdir -p "$root/build"
work=$(mktemp -d "$root/build/e200-v4-rollback.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
cp --reflink=auto -- "$base" "$work/scratch.img"
vol=$work/scratch.img@@1048576
backup=backup-pre-gnss-v4
old_files=(BOOT.BIN zImage devicetree.dtb e200_gnss.bit rootfs.cpio.gz uEnv.txt SHA256SUMS manifest.json)
new_files=(BOOT.BIN zImage devicetree.dtb e200_gnss_v4.bit rootfs-v4.cpio.gz uEnv.txt SHA256SUMS manifest.json)
select=(manifest.json SHA256SUMS uEnv.txt)
mkdir "$work/old" "$work/current" "$work/restore"
extract() {
    local to=$1 prefix=$2 name
    shift 2
    for name in "$@"; do mcopy -i "$vol" "::$prefix$name" "$to/$name"; done
    (cd "$to" && sha256sum -c SHA256SUMS)
}
extract "$work/old" '' "${old_files[@]}"
grep -Fx 'firmware_id=e200-gnss-shell-v2' "$work/old/uEnv.txt"
mmd -i "$vol" "::$backup"
for name in "${old_files[@]}"; do mcopy -i "$vol" "$work/old/$name" "::$backup/$name"; done
(cd "$update" && sha256sum -c UPDATE.sha256)
for name in e200_gnss_v4.bit rootfs-v4.cpio.gz; do mcopy -i "$vol" "$update/$name" "::$name"; done
for name in "${select[@]}"; do mcopy -o -i "$vol" "$update/$name" "::$name"; done
extract "$work/current" '' "${new_files[@]}"
grep -Fx 'firmware_id=e200-gnss-digital-v4' "$work/current/uEnv.txt"
grep -Fx 'bitstream_image=e200_gnss_v4.bit' "$work/current/uEnv.txt"
grep -Fx 'ramdisk_image=rootfs-v4.cpio.gz' "$work/current/uEnv.txt"
extract "$work/restore" "$backup/" "${old_files[@]}"
for name in "${select[@]}"; do mcopy -o -i "$vol" "$work/restore/$name" "::$name"; done
mkdir "$work/rolled-back"
extract "$work/rolled-back" '' "${old_files[@]}"
diff -rq "$work/old" "$work/rolled-back"
echo 'PASS: v4 selector and v2 rollback verified on an offline FAT32 copy'
