# E200 unified AXI4-Lite candidate

The 12-channel candidate uses shell ID `0x474e010c` and register ABI 1.
The [deployed Web12 baseline](../e200-web12-20261130/README.md) remains the
rollback image. The candidate requires a matching bitstream, device tree and
PS image; do not mix the candidate DTB with the deployed PL image.

Vivado's BD exports `m_gnss_regs` from the GP0 interconnect. The handwritten
top instantiates `e200_gnss_regs` in the existing 100 MHz FCLK0 domain. For
this candidate the BD has two GP0 targets: the unchanged AD9361 aperture at
`0x43c00000` and the unified GNSS aperture at `0x43c10000`, each 64 KiB.
The eight legacy GPIO slaves are absent. No mailbox wire format, PL queue,
IQ interface, reference-clock crossing or reset wiring is changed. In
particular, a session disarm does not reset the reference-clock loop.

| Offset | Access | Register |
| --- | --- | --- |
| `0x00`, `0x08` | RO | Shell ID, clock profile (`0x434c4b02`) |
| `0x10`, `0x14` | RO | ABI version (`1`), features (`0x1f`: mailbox, session, trace, clock, clock snapshot in bits 0–4) |
| `0x20`, `0x28` | RW | Mailbox payload and command |
| `0x30`, `0x38` | RO | Mailbox acknowledgment and readback |
| `0x40`, `0x48` | RW, RO | Session command and status |
| `0x50`, `0x58` | RW, RO | Trace command and status |
| `0x60`, `0x68` | RO | Trace data words, stable after the trace index acknowledgment |
| `0x70`, `0x78` | RW, RO | Reference-clock command and flags |
| `0x80`, `0x88` | RO | Live reference cycles and DAC status |
| `0x90` | WO | Write bit 0 with byte lane 0 enabled to capture a clock snapshot |
| `0x94`, `0x98`, `0x9c` | RO | Captured flags, cycles and DAC status |

Use word-aligned 32-bit accesses. Writes to RW fields honor `WSTRB`;
unmapped, unaligned or wrong-direction accesses return `SLVERR`. The write
response confirms receipt by the register block. It is not the application
acknowledgment. For the mailbox, write the payload, write the command with
the existing sequence bit, then wait for its existing acknowledgment. PS
holds one exclusive UIO lock for mailbox, session and trace views. The
reference-clock tool serializes its snapshot requests with the clock lock.

## Build and verify

Run from the repository root. The `fpga/` tree remains local and ignored.
The unified BD is the default; `E200_GNSS_UNIFIED_REGS=0` selects the old
GPIO profile. For scratch builds, use a separate output directory. The main
project is `fpga/e200_gnss/vivado/project/e200_gnss/e200_gnss.xpr`. To regenerate
it in place, first archive its existing contents, then set `E200_GNSS_PROJECT_DIR`
to the directory containing the `.xpr` and `E200_GNSS_ROM_DIR` to its parent
(the directory containing the three `.mem` files).

```sh
repo=$PWD
src=$repo/fpga/e200_gnss/vivado/source
work=$(mktemp -d "$repo/build/e200-unified.XXXXXX")
cp "$repo/fpga/e200_gnss/vivado/project/"*.mem "$work/"
iverilog -g2012 -Wall -s tb_e200_gnss_regs -o "$work/tb_regs" \
  "$src/sim/tb_e200_gnss_regs.sv" "$src/rtl/e200_gnss_regs.v"
vvp "$work/tb_regs"
verilator --lint-only -Wall "$src/rtl/e200_gnss_regs.v"
(cd "$work" && E200_GNSS_UNIFIED_REGS=1 \
  /opt/Xilinx/Vivado/2022.2/bin/vivado -mode batch -source "$src/build.tcl" \
  -tclargs "$work" 6 v4-offset-iq)
```

Use `E200_GNSS_PROJECT_ONLY=1` as well for BD generation without launching
implementation. A full unified build applies post-route `phys_opt_design -directive Explore`
and reports timing from `e200_gnss_physopt.dcp`. The implementation run shown
inside the XPR describes the router's checkpoint; use the optimized checkpoint
and reports in the build output for qualification. Review `timing.rpt`,
`route-status.rpt`, `check-timing.rpt`, `cdc.rpt`, `drc.rpt` and `bus-skew.rpt`.
The hardware project does not generate a boot image.

For PS, reconstruct the baseline source using the linked release instructions
(or copy the verified `ps-src` snapshot), then apply `ps-unified.patch` to a
separate copy and use the same Vitis 2022.2 ARM flags. Compile `gnss-ps` and
`e200-lvds-check`. The runtime checks the ID, ABI, clock profile and features
before using its single UIO map. If using a tree reconstructed with
`ps-release.patch`, apply the candidate patch after that patch.

```sh
release=$repo/firmware/releases/e200-unified-regs
legacy=$repo/artifacts/e200-ps-pl/web12-session-nav-20261130
ps=$work/ps-src
mkdir "$ps"
cp -a "$legacy/ps-src/." "$ps/"
patch -d "$ps" -p1 < "$release/ps-unified.patch"
compiler=/opt/Xilinx/Vitis/2022.2/gnu/aarch32/lin/gcc-arm-linux-gnueabi/bin/arm-linux-gnueabihf-gcc
cmake -S "$ps" -B "$work/arm" -DCMAKE_C_COMPILER="$compiler" \
  -DCMAKE_BUILD_TYPE=Release -DGNSS_TESTS=OFF \
  -DCMAKE_C_FLAGS='-mcpu=cortex-a9 -mfpu=neon -DE200_WEB12' -DCMAKE_EXE_LINKER_FLAGS=-static
cmake --build "$work/arm" -j4 --target gnss-ps e200-lvds-check
cc -std=c11 -O2 -Wall -Wextra -Werror -DE200_WEB12 -ffunction-sections \
  -fdata-sections -Wl,--gc-sections -I"$ps/app/ps" -I"$ps/app/gnss/include" \
  "$release/test-map.c" -o "$work/test-map"
"$work/test-map"
python3 "$release/prepare-userspace.py" \
  "$legacy/install/rootfs-gnss-rf-ab-12-web-session-tx30.cpio.gz" \
  "$repo/artifacts/e200-ps-pl/deploy-12.UAEmLs/package/devicetree.dtb" \
  "$work/arm" "$ps" "$work/userspace"
(cd "$work/userspace" && sha256sum -c SHA256SUMS)
```

The offline packaging check does not generate a new boot selection or write
to the E200. On matching candidate hardware, the host clock tool accepts
`--unified-regs`; its status call latches a snapshot without writing the DAC.
The unified UIO window remains reserved for the privileged navigation
supervisor; the unprivileged web page cannot write it directly. The separate
GPIO-only bench runner is disabled in the candidate rootfs because it reads
retired addresses. The old clock-tool invocation and the existing boot
selection remain valid for the deployed GPIO baseline.

## Local verification, December 1, 2026

The main project reopened in Vivado 2022.2, with zero AXI GPIO cells and only
`0x43c00000` and `0x43c10000` on GP0. The routed netlist contains 12 carrier
lanes. The final reports in `build/e200-axil/canonical/` show +0.035 ns setup,
+0.011 ns hold, +0.264 ns pulse-width slack and zero routing errors. The
critical CDC endpoints and the board I/O timing exceptions match the GPIO
baseline; the reports still contain existing board and IP warnings.

The AXI register simulation and PS register map check passed, `make test`
passed 21/21, and the candidate ARM binaries, DTB and rootfs were built and
checked offline. The rootfs and merged DTB are in `build/e200-axil/userspace/`.
No bitstream was installed or tested on hardware. The original GPIO project
can be restored from the local archive recorded by
`build/e200-axil/archive-directory.txt`; the deployed release files are
still under `artifacts/` with their original checksums.
