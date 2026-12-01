#!/usr/bin/env bash
# Temporarily load the digital-only v4-dma design; capture and verify on the host.
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
pl=$repo/build/e200-gnss-v4-dma
sw=$repo/firmware/build/e200-gnss-v4-dma
base=$repo/images/e200-gnss-v4
render=$sw/host/gnss-iq-reference
ps_diag=${E200_IQ_PS:-$sw/arm/app/ps/gnss-ps}
board=${E200_IQ_BOARD:-root@192.168.3.122}
opts=(-o "UserKnownHostsFile=${E200_IQ_KNOWN_HOSTS:-$repo/images/e200-gnss-lab/known_hosts}"
      -o StrictHostKeyChecking=yes -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=5
      -o ServerAliveInterval=5 -o ServerAliveCountMax=2 -i "${E200_IQ_IDENTITY:-$HOME/.ssh/id_ed25519}")

grep -Fq 'All user specified timing constraints are met.' "$pl/timing.rpt"
test -x "$render" && test -x "$ps_diag" && test -r "$pl/gps_ca_v3.mem"
work=$repo/artifacts/e200-ps-pl/v4-dma
mkdir -p "$work"
work=$(mktemp -d "$work/run.XXXXXX")
printf 'Local artifacts: %s\n' "$work"
cp "$base/e200_gnss.bit" "$work/baseline.bit"
# Read and verify the SD baseline, using a read-only mount; all trial files go to RAM.
remote_sum=$(ssh "${opts[@]}" "$board" 'set -eu
    sd=$(mktemp -d /tmp/e200-sd-ro.XXXXXX)
    trap "cd /; umount $sd 2>/dev/null || :; rmdir $sd" EXIT
    mount -r /dev/mmcblk0p1 "$sd"
    cd "$sd"
    [ "$(sed -n "s/^firmware_id=//p" uEnv.txt)" = e200-gnss-digital-v4 ]
    name=$(sed -n "s/^bitstream_image=//p" uEnv.txt)
    case "$name" in e200_gnss_v4.bit|e200_gnss.bit) ;; *) exit 1;; esac
    sha256sum "$name"')
local_sum=$(sha256sum "$work/baseline.bit")
[[ ${remote_sum%% *} == "${local_sum%% *}" ]]
python3 "$repo/firmware/scripts/package_sd.py" extract-bit "$pl/e200_gnss.xsa" "$work/candidate.bit"
# Source the vendor environment with dependency variables that may be unset.
set +u
source "${VITIS_SETTINGS:-/opt/Xilinx/Vitis/2022.2/settings64.sh}"
set -u
for file in baseline candidate; do
    printf 'the_ROM_image: { %s.bit }\n' "$file" > "$work/$file.bif"
    (cd "$work"; bootgen -arch zynq -image "$file.bif" -process_bitstream bin -w)
done
cp "$sw/module/gnss_iq.ko" "$sw/gnss-iq-capture" "$sw/gnss-iq-runtime.dtbo" \
   "$repo/reference/gps-sdr-sim/brdc0010.22n" "$repo/scenarios/gps-v4-static.conf" \
   "$repo/tools/e200/board-iq-dma.sh" "$work/"
cp "$ps_diag" "$work/gnss-ps-diag"
files=(baseline.bit.bin candidate.bit.bin gnss_iq.ko gnss-iq-capture gnss-iq-runtime.dtbo
       brdc0010.22n gps-v4-static.conf board-iq-dma.sh gnss-ps-diag)
(cd "$work"; sha256sum "${files[@]}" > SHA256SUMS)
stage=$(ssh "${opts[@]}" "$board" 'umask 077; mktemp -d /tmp/e200-iq-dma.XXXXXX')
[[ $stage =~ ^/tmp/e200-iq-dma\.[[:alnum:]]{6}$ ]]
printf '%s\n' "$stage" > "$work/remote-stage.txt"
(cd "$work"; scp -O "${opts[@]}" "${files[@]}" SHA256SUMS "$board:$stage/")
ssh "${opts[@]}" "$board" "cd '$stage'; nohup sh ./board-iq-dma.sh '$stage' > board.log 2>&1 < /dev/null &"
for ((i=0; i<40; ++i)); do
    if ssh "${opts[@]}" "$board" "test -s '$stage/result'"; then break; fi
    sleep 2
done
scp -O "${opts[@]}" "$board:$stage/board.log" "$board:$stage/result" "$work/"
cat "$work/board.log"
grep -Fxq 'exit_code=0' "$work/result"
for file in ramp.iqcap recovery.iqcap gps.iqcap frames.gps1 captures.sha256 interrupts.log dmesg.log; do
    scp -O "${opts[@]}" "$board:$stage/$file" "$work/"
done
(cd "$work"; sha256sum -c captures.sha256)
"$render" "$work/frames.gps1" "$pl/gps_ca_v3.mem" 1536000 > "$work/reference.sc16le"
checker=$repo/tools/e200/check-iq-dma.py
{
    python3 "$checker" "$work/ramp.iqcap" --expect-samples 1536000
    python3 "$checker" "$work/recovery.iqcap" --expect-samples 65538
    python3 "$checker" "$work/gps.iqcap" --expect-samples 1536000 \
        --expect-first 0 --reference "$work/reference.sc16le" --extract "$work/gps.sc16le"
} | tee "$work/host-check.log"
