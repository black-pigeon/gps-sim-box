#!/bin/bash
# The SDK frontends locate an x86_64-petalinux sibling relative to argv[0].
# Buildroot relocates symlinks into its own host/bin, so use the actual
# SDK binutils paths there; GCC/G++ continue to use Buildroot's wrapper.
set -euo pipefail
real="$1/x86_64-petalinux-linux/usr/bin/arm-xilinx-linux-gnueabi"
if [[ -d "$real" ]]; then
    for entry in "$real"/arm-xilinx-linux-gnueabi-*; do
        [[ -e "$entry" ]] || continue
        name=${entry##*/arm-xilinx-linux-gnueabi-}
        case "$name" in
            gcc|g++|cpp|*.real) continue ;;
        esac
        ln -sfn "$entry" "$2/arm-linux-gnueabihf-$name"
    done
fi
