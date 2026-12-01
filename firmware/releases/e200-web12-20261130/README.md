# E200 12-channel firmware baseline, 2026-11-30

This records the GPS firmware installed on the E200 at `192.168.3.122`: PL
ID `0x474E000C`, 61.44 MSPS, 36 MHz, and the Web12 session rootfs. The
12-channel image supports manual start/stop, attenuation updates during a
session, and historical, recent, or boot-local uploaded GPS RINEX ephemeris.
RF does not start on boot. After a full power cycle the bench clock still
requires manual initialization. Both bundled ephemeris files have yielded
3D fixes on the bench; repeatable cold-start time has not been established.

The deployed PS and web sources differ from the development worktree. Apply
`ps-release.patch` to the pinned Git base below in a separate directory. The
patch preserves release source bytes and adds the two packaging helpers.
`install-manifest.json` is the original package manifest. From the repository
root, `sha256sum -c firmware/releases/e200-web12-20261130/SHA256SUMS` verifies
the original local artifacts and the retained FPGA bitstream.

The retained GPIO bitstream in `artifacts/` is independent of the current
Vivado project, which now uses the [unified register map](../e200-unified-regs/README.md).
Use `E200_GNSS_UNIFIED_REGS=0` with `fpga/e200_gnss/vivado/source/build.tcl` to
regenerate the GPIO profile in a separate output directory. The original
generated project was archived locally. Private FPGA sources, generated
projects and installation images are kept locally outside Git.

## Rebuild the installed PS and rootfs

From the repository root, with the local release artifacts listed in
`SHA256SUMS` and the Vitis 2022.2 ARM toolchain available:

```sh
repo=$PWD
release=$repo/firmware/releases/e200-web12-20261130
base=bf4b675b2476660ee74a6a3a0d63eecf01d7397c
scratch=$(mktemp -d)
src=$scratch/source
mkdir "$src"
git archive "$base" | tar -x -C "$src"
GIT_CEILING_DIRECTORIES="$scratch" git -C "$src" apply --whitespace=nowarn "$release/ps-release.patch"
compiler=/opt/Xilinx/Vitis/2022.2/gnu/aarch32/lin/gcc-arm-linux-gnueabi/bin/arm-linux-gnueabihf-gcc
cmake -S "$src" -B "$scratch/arm" -DCMAKE_C_COMPILER="$compiler" \
  -DCMAKE_BUILD_TYPE=Release -DGNSS_TESTS=OFF \
  -DCMAKE_C_FLAGS='-mcpu=cortex-a9 -mfpu=neon -DE200_WEB12' -DCMAKE_EXE_LINKER_FLAGS=-static
cmake --build "$scratch/arm" -j4 --target e200-lvds-check e200-web-tx-supervisor e200-web-tx e200-web-nav
legacy=$repo/artifacts/e200-ps-pl/web12-legacy-nav-20261130/install
nav=$repo/artifacts/e200-ps-pl/web12-refresh-20261130/ephemeris/brdc3330.26n
python3 "$src/firmware/board/e200/gnss-web/package-web12-session.py" \
  "$legacy" "$scratch/arm" "$src/firmware/board/e200/gnss-web" "$nav" "$scratch/install"
diff -qr "$scratch/install" "$repo/artifacts/e200-ps-pl/web12-session-nav-20261130/install"
```

This rebuild reproduced all four ARM binaries and the complete installation
directory byte for byte. The packaging step inherits the validated legacy
rootfs and leaves the FPGA bitstream, bootloader, kernel and device tree in
place. The prior boot selection is recorded in the local `install/uEnv.previous`.

## Host verification of the release

Using the `repo`, `release`, `scratch`, `src`, and `nav` variables above:

```sh
cmake -S "$src" -B "$scratch/host" -DCMAKE_BUILD_TYPE=Release \
  -DGNSS_TESTS=OFF -DCMAKE_C_FLAGS=-DE200_WEB12
cmake --build "$scratch/host" -j4 --target gnss-e200-runtime
cc -std=c11 -O2 -Wall -Wextra -Werror -DE200_WEB12 -I"$src/app/gnss/include" \
  -I"$src/app/ps" "$release/test-session.c" \
  "$scratch/host/app/ps/libgnss-e200-runtime.a" \
  "$scratch/host/app/gnss/libgnss-navigation.a" -lm -o "$scratch/test-session"
"$scratch/test-session" "$src/reference/gps-sdr-sim/brdc0010.22n" "$nav"
```

The test verified 3,100 consecutive frames (310 seconds) without a final
marker for each of three cases: historical static, recent static, and recent
two-point playback. This is host verification of frame continuity; it does
not measure receiver fix time on the RF bench.
