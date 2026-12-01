#!/usr/bin/env bash
# Run the original and optimized PS under the same idle board conditions.
# The two binaries are staged in RAM; neither replaces the SD boot payload.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
work=$root/artifacts/e200-ps-pl/v4-closeout
out=$work/latency-ab
binary=${1:?usage: run-v4-latency-ab.sh ARM_OPTIMIZED_BINARY}
opts=(-o "UserKnownHostsFile=$root/images/e200-gnss-lab/known_hosts" -o StrictHostKeyChecking=yes
      -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=6 -o ServerAliveInterval=15
      -o ServerAliveCountMax=3 -i "$HOME/.ssh/id_ed25519")
board=root@192.168.3.122
install -d -m 700 "$out"
install -m 700 -- "$binary" "$out/gnss-ps-optimized"
(cd "$out" && sha256sum gnss-ps-optimized > PS.sha256)
for ((i=0; i<360; ++i)); do
    [[ -s $work/runner.result ]] && break
    sleep 10
done
grep -Fx 'exit_code=0' "$work/runner.result"
grep -Fx 'PASS: GPS8 mixed CPU, SSH ingress and SD read load' "$work/mixed-30min.log"
stage=$(cat "$work/remote-stage.txt")
[[ $stage =~ ^/tmp/e200-v4-diag\.[[:alnum:]]{6}$ ]]
scp -O "${opts[@]}" "$out/gnss-ps-optimized" "$out/PS.sha256" "$board:$stage/"
timeout 290 ssh "${opts[@]}" "$board" "cd '$stage' && sh -s" <<'REMOTE' | tee "$out/board-ab.log"
set -eu
radio=/sys/firmware/devicetree/base/amba_pl/axi_ad9361@43c00000/status
[ "$(head -n 1 /etc/e200-firmware-release)" = firmware=e200-gnss-digital-v4 ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
boot=$(cat /proc/sys/kernel/random/boot_id)
sha256sum -c SHA256SUMS
sha256sum -c PS.sha256
for name in gnss-ps-diag gnss-ps-optimized; do
    echo "E200 latency comparison: $name duration_ms=120005"
    rc=0
    ./"$name" run-v4-diag brdc0010.22n 120005 8 > "$name.ab.log" 2>&1 || rc=$?
    cat "$name.ab.log"
    [ "$rc" = 0 ]
    grep -Eq '^E200 v4 DONE: committed=1201 sample=921638400 expected=921638400 .*channels=8 clipped=0$' "$name.ab.log"
    grep -Eq '^E200 v4 DIAG: .*saw_nonzero_iq=1 terminal_iq=00000000 .*frame_count=1195 ' "$name.ab.log"
    grep -qFx 'E200 v4 CLEAR: state=IDLE pending=0 committed=0' "$name.ab.log"
done
[ "$(cat /proc/sys/kernel/random/boot_id)" = "$boot" ]
[ "$(tr -d '\000' < "$radio")" = disabled ]
echo 'PASS: both PS builds produced the expected digital stream'
awk '
/^E200 v4 DIAG:/ {
    for(i=1;i<=NF;i++) {
        split($i,v,"="); if(v[1]=="frame_p999_us") p=v[2]; if(v[1]=="frame_max_us") m=v[2];
    }
}
END {
    printf "Optimized target: p999_upper_us=%d max_us=%d\n", p, m;
    if(p>0 && p<20000 && m>0 && m<50000) {print "PASS: optimized idle timing target"; exit 0}
    print "OPEN: optimized idle timing target not demonstrated"; exit 1
}' gnss-ps-optimized.ab.log
REMOTE
