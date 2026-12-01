#!/usr/bin/env bash
# Stage diagnostics in RAM. Resident mode preserves the SD-booted clock PL.
set -euo pipefail
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$repo"
mode=${1:---baseline}
case "$mode" in --baseline|--bench|--fixed-iq|--7m68|--nav-iq|--nav-rf) [ "$#" -le 1 ] ;; *) echo "Usage: $0 [--baseline|--bench|--fixed-iq|--7m68|--nav-iq|--nav-rf]" >&2; exit 2 ;; esac
attenuation=${E200_NAV_RF_ATTEN_MDB:-}
conducted_min=${E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB:-}
valid_tx_attenuation_mdb() {
    [[ $1 =~ ^(0|[1-9][0-9]{0,4})$ ]] && (( $1 <= 89750 && $1 % 250 == 0 ))
}
if [[ -n $conducted_min || ( -n $attenuation && $mode == --nav-rf && ${E200_NAV_RF_CONDUCTED:-} == yes ) ]]; then
    if [[ $mode != --nav-rf || ${E200_NAV_RF_CONDUCTED:-} != yes || -z $attenuation ]] ||
       ! valid_tx_attenuation_mdb "$conducted_min"; then
        echo 'Conducted TX1 attenuation override requires a valid calibrated minimum (E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB).' >&2
        exit 2
    fi
    if ! valid_tx_attenuation_mdb "$attenuation"; then
        echo 'Conducted TX1 attenuation override must be 0 to 89750 mdB in 250 mdB steps.' >&2
        exit 2
    fi
    if (( attenuation < conducted_min )); then
        echo 'Conducted TX1 attenuation must not be lower than the calibrated minimum.' >&2
        exit 2
    fi
elif [[ -n $attenuation ]]; then
    if [[ $mode != --nav-rf || ${E200_NAV_RF_SHIELDED:-} != yes ||
          ! $attenuation =~ ^(89750|83750|77750|71750)$ ]]; then
        echo 'TX1 attenuation override requires shielded --nav-rf and a supported attenuation step.' >&2
        exit 2
    fi
fi
# Initialization runs chip calibrations before the LO power-down readback.
tx_path_env=
poll_count=55
if [[ $mode == --nav-rf && ${E200_NAV_RF_SHIELDED:-} == yes ]]; then
    if [[ ${E200_LVDS_TX_TERMINATED:-} == yes || ${E200_NAV_RF_CONDUCTED:-} == yes ]]; then
        echo 'Conflicting TX paths: select one physical TX path.' >&2
        exit 2
    fi
    tx_path_env='E200_NAV_RF_SHIELDED=yes '
    poll_count=90
    if [[ -n $attenuation ]]; then tx_path_env+="E200_NAV_RF_ATTEN_MDB=$attenuation "; fi
elif [[ $mode == --nav-rf && ${E200_NAV_RF_CONDUCTED:-} == yes ]]; then
    if [[ ${E200_LVDS_TX_TERMINATED:-} == yes ]]; then
        echo 'Conflicting TX paths: select either a load or the isolated conducted receiver link.' >&2
        exit 2
    fi
    tx_path_env='E200_NAV_RF_CONDUCTED=yes '
    if [[ -n $attenuation ]]; then
        tx_path_env+="E200_NAV_RF_ATTEN_MDB=$attenuation E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB=$conducted_min "
    fi
elif [[ ${E200_LVDS_TX_TERMINATED:-} == yes ]]; then
    tx_path_env='E200_LVDS_TX_TERMINATED=yes '
elif [[ $mode == --7m68 || $mode == --nav-iq || $mode == --nav-rf ]]; then
    echo 'Disconnect the GPS receiver and terminate the E200 TX port in 50 ohms before running this diagnostic.' >&2
    exit 2
fi
clock_profile=${E200_NAV_CLOCK_PROFILE:-}
clock_dac=${E200_NAV_CLOCK_DAC:-}
resident=${E200_NAV_CLOCK_RESIDENT:-no}
reference=${E200_NAV_CLOCK_REFERENCE:-10mhz}
tx_bw=${E200_NAV_TX_BW_HZ:-}
if [[ -n $tx_bw ]]; then
    if [[ $mode != --nav-rf || $resident != yes || $clock_profile != offset-iq ||
          ! $tx_bw =~ ^(36000000|56000000)$ ]]; then
        echo 'TX bandwidth override requires resident offset-iq --nav-rf and 36000000 or 56000000 Hz.' >&2
        exit 2
    fi
    tx_path_env+="E200_NAV_TX_BW_HZ=$tx_bw "
fi
if [[ $resident != no ]]; then
    if [[ $resident != yes || $mode != --nav-rf || ! $clock_profile =~ ^(clock-ref|offset-iq)$ || -n $clock_dac ||
          ! $reference =~ ^(10mhz|pps)$ ]]; then
        echo 'Resident clock requires --nav-rf, a clock profile, a valid reference, and no per-run DAC code.' >&2
        exit 2
    fi
    tx_path_env+="E200_NAV_CLOCK_RESIDENT=yes E200_NAV_CLOCK_REFERENCE=$reference "
fi
if [[ -n $clock_profile ]]; then
    [[ $mode == --nav-rf && $clock_profile =~ ^(clock-ref|offset-iq)$ ]] || exit 2
    case "$clock_profile" in
        clock-ref) tx_path_env+='E200_NAV_CLOCK_CAP=0x434C4B01 ' ;;
        offset-iq) tx_path_env+='E200_NAV_CLOCK_CAP=0x434C4B02 ' ;;
    esac
    if [[ -n $clock_dac ]]; then
        [[ $clock_dac =~ ^[1-9][0-9]{0,4}$ && $clock_dac -le 65535 ]] || exit 2
        tx_path_env+="E200_NAV_CLOCK_DAC=$clock_dac "
    fi
fi
board=${E200_LVDS_BOARD:-root@192.168.3.122}
opts=(-o "UserKnownHostsFile=${E200_LVDS_KNOWN_HOSTS:-$repo/images/e200-gnss-lab/known_hosts}"
      -o StrictHostKeyChecking=yes -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=5
      -o ServerAliveInterval=5 -o ServerAliveCountMax=2 -i "${E200_LVDS_IDENTITY:-$HOME/.ssh/id_ed25519}")
mkdir -p artifacts/e200-lvds
work=$(mktemp -d "$repo/artifacts/e200-lvds/${mode#--}.XXXXXX")
echo "Local evidence: $work"
spi=firmware/build/e200-tx-bench-spi
cp build/e200-lvds-arm/app/e200-lvds-check "$spi/module/spidev.ko" "$spi/ad9361-tx-bench.dtbo" \
   tools/e200/board-lvds-check.sh "$work/"
cp "${E200_LVDS_PS:-build/e200-lvds-arm/app/ps/gnss-ps}" "$work/gnss-ps-diag"
files=(e200-lvds-check spidev.ko ad9361-tx-bench.dtbo board-lvds-check.sh gnss-ps-diag)
if [[ $mode != --baseline ]]; then
    base=images/e200-gnss-v4/e200_gnss.bit
    candidate=build/e200-tx-bench-fixed
    if [[ $mode == --fixed-iq || $mode == --7m68 ]]; then
        candidate=build/e200-tx-loop
        if [[ $mode == --7m68 ]]; then
            printf '7m68\n' > "$work/fixed-iq.mode"
        else
            printf 'fixed-iq\n' > "$work/fixed-iq.mode"
        fi
        files+=(fixed-iq.mode)
    fi
    if [[ $mode == --nav-iq || $mode == --nav-rf ]]; then
        candidate=build/e200-nav-tx-loop
        if [[ $mode == --nav-rf && ${E200_NAV_RF_SHIELDED:-} == yes ]]; then
            candidate=build/e200-nav-tx-shielded
        fi
        if [[ -n $clock_profile ]]; then candidate="${E200_NAV_CLOCK_BUILD:-build/e200-$clock_profile}"; fi
        printf '%s\n' "${mode#--}" > "$work/nav-iq.mode"
        cp "${E200_NAV_RINEX:-reference/gps-sdr-sim/brdc0010.22n}" "$work/nav.rnx"
        if [[ $mode == --nav-rf ]]; then
            scene=scenarios/gps-v4-rf-bench.conf
        else
            scene=scenarios/gps-v4-trace.conf
        fi
        cp "${E200_NAV_CONFIG:-$scene}" "$work/nav.conf"
        cp "$candidate/gnss-nav-tx.dtbo" "$work/"
        files+=(nav-iq.mode nav.rnx nav.conf gnss-nav-tx.dtbo)
        # Legacy diagnostic provenance includes the original software build.
        if [[ -z $clock_profile ]]; then
        python3 - "$candidate/navigation-candidate.json" <<'PYHASH'
import hashlib, json, sys
from pathlib import Path
manifest = json.loads(Path(sys.argv[1]).read_text())
for name, expected in manifest['files'].items():
    if hashlib.sha256(Path(name).read_bytes()).hexdigest() != expected:
        raise SystemExit('Stale navigation candidate input: ' + name)
PYHASH
        fi
    fi
    (cd "$candidate" && sha256sum -c SHA256SUMS)
    grep -Fq 'All user specified timing constraints are met.' "$candidate/timing.rpt"
    for pad in enable txnrx; do grep -Fxq "TX_BENCH_PAD_DRIVER $pad GND" "$candidate/audit-pads.log"; done
    pa_driver=GND
    if [[ $candidate == build/e200-nav-tx-shielded || -n $clock_profile ]]; then pa_driver=FDRE; fi
    grep -Fxq "TX_BENCH_PAD_DRIVER tx_amp_en1 $pa_driver" "$candidate/audit-pads.log"
    remote_sum=$(ssh "${opts[@]}" "$board" 'set -eu
        sd=$(mktemp -d /tmp/e200-sd-ro.XXXXXX)
        trap "cd /; umount $sd 2>/dev/null || :; rmdir $sd" EXIT
        mount -r /dev/mmcblk0p1 "$sd"
        cd "$sd"
        [ "$(sed -n "s/^firmware_id=//p" uEnv.txt)" = e200-gnss-digital-v4 ]
        name=$(sed -n "s/^bitstream_image=//p" uEnv.txt)
        case "$name" in e200_gnss_v4.bit|e200_gnss.bit) ;; *) exit 1;; esac
        sha256sum "$name"')
    expected_bit=$base
    if [[ $resident == yes ]]; then expected_bit="$candidate/e200_gnss.bit"; fi
    local_sum=$(sha256sum "$expected_bit")
    if [[ ${remote_sum%% *} != "${local_sum%% *}" ]]; then
        echo "SD boot bitstream does not match $expected_bit." >&2
        exit 1
    fi
    printf 'SD (read-only) %s\n' "$remote_sum" > "$work/source-bitstreams.txt"
    sha256sum "$base" "$candidate/e200_gnss.bit" >> "$work/source-bitstreams.txt"
    if [[ $resident == no ]]; then
        cp "$base" "$work/baseline.bit"
        cp "$candidate/e200_gnss.bit" "$work/candidate.bit"
        set +u
        source "${VITIS_SETTINGS:-/opt/Xilinx/Vitis/2022.2/settings64.sh}"
        set -u
        for name in baseline candidate; do
            printf 'the_ROM_image: { %s.bit }\n' "$name" > "$work/$name.bif"
            (cd "$work" && bootgen -arch zynq -image "$name.bif" -process_bitstream bin -w)
        done
        files+=(baseline.bit.bin candidate.bit.bin)
    fi
fi
(cd "$work" && sha256sum "${files[@]}" > SHA256SUMS)
stage=$(ssh "${opts[@]}" "$board" 'umask 077; mktemp -d /tmp/e200-lvds.XXXXXX')
[[ $stage =~ ^/tmp/e200-lvds\.[[:alnum:]]{6}$ ]]
printf '%s\n' "$stage" > "$work/remote-stage.txt"
(cd "$work" && scp -O "${opts[@]}" "${files[@]}" SHA256SUMS "$board:$stage/")
ssh "${opts[@]}" "$board" "cd '$stage'; ${tx_path_env}nohup sh ./board-lvds-check.sh '$stage' > board.log 2>&1 < /dev/null &"
for ((i=0; i<poll_count; ++i)); do
    if ssh "${opts[@]}" "$board" "test -s '$stage/result'"; then break; fi
    sleep 2
done
for log in initial.log lvds-7m68.log lvds-30m72.log lvds-61m44.log restored.log result \
    fixed-7m68.log fixed-30m72.log fixed-61m44.log fixed-7m68.trace fixed-30m72.trace fixed-61m44.trace fixed-traces.sha256 \
    nav.log nav.gps1 nav.trace nav-traces.sha256; do
    if ssh "${opts[@]}" "$board" "test -f '$stage/$log'"; then
        scp -O "${opts[@]}" "$board:$stage/$log" "$work/"
    fi
done
scp -O "${opts[@]}" "$board:$stage/board.log" "$work/"
cat "$work/board.log"
grep -Fxq 'exit_code=0' "$work/result"
if [[ $mode == --fixed-iq || $mode == --7m68 ]]; then
    (cd "$work" && sha256sum -c fixed-traces.sha256)
    if [[ $mode == --7m68 ]]; then
        python3 tools/e200/check-tx-loop.py "$work/fixed-7m68.trace" --rate 7680000
    else
        python3 tools/e200/check-tx-loop.py "$work/fixed-30m72.trace" --rate 30720000
        python3 tools/e200/check-tx-loop.py "$work/fixed-61m44.trace" --rate 61440000
    fi | tee "$work/host-check.log"
fi

if [[ $mode == --nav-iq ]]; then
    (cd "$work" && sha256sum -c nav-traces.sha256)
    python3 tools/e200/check-nav-loop.py "$work/nav.trace" "$work/nav.gps1" \
        --renderer "${E200_NAV_RENDERER:-build/e200-nav-loop/radio-host/gnss-iq-reference}" \
        --ca-rom "${E200_NAV_CA_ROM:-build/e200-nav-trace-sim/gps_ca_v3.mem}" | tee "$work/nav-comparison.json"
fi

if [[ $mode == --nav-rf ]]; then
    (cd "$work" && sha256sum -c nav-traces.sha256)
    grep -Fq 'COMPLETED navigation RF bench sequence' "$work/nav.log"
    grep -Fq 'CLEANUP PASS:' "$work/nav.log"
    if [[ -n $attenuation ]] && ! grep -Fq "; TX1 attenuation=$attenuation mdB;" "$work/nav.log"; then
        echo "Expected TX1 attenuation $attenuation mdB in AD9361 driver readback." >&2
        exit 1
    fi
    if [[ $clock_profile == offset-iq ]]; then
        expected_tx_bw=${tx_bw:-36000000}
        if ! grep -Eq "^TX setup readback: LO=[0-9]+ Hz bandwidth=$expected_tx_bw Hz$" "$work/nav.log"; then
            echo "Expected TX bandwidth $expected_tx_bw Hz in AD9361 driver readback." >&2
            exit 1
        fi
    fi
    if [[ $resident == yes ]]; then
        grep -Fq 'PRESERVED resident clock PL' "$work/board.log"
    else
        grep -Fq 'RESTORED baseline v4 PL' "$work/board.log"
    fi
fi
