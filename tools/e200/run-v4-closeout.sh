#!/usr/bin/env bash
# Run from the workstation after the original v4 endurance baseline exits.
set -euo pipefail
project=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
work=$project/artifacts/e200-ps-pl/v4-closeout
base=$project/artifacts/e200-ps-pl/v4-endurance
opts=(-o "UserKnownHostsFile=$project/images/e200-gnss-lab/known_hosts" -o StrictHostKeyChecking=yes
      -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=6 -o ServerAliveInterval=15
      -o ServerAliveCountMax=3 -i "$HOME/.ssh/id_ed25519")
board=root@192.168.3.122
baseline=$(cat "$base/remote-stage.txt")
[[ $baseline =~ ^/tmp/e200-endurance\.[[:alnum:]]{6}$ ]]
# Wait without touching the running mailbox or putting a load on the board.
for ((attempt=0; attempt<240; attempt++)); do
    [[ -f $base/result.log ]] && break
    sleep 10
done
grep -Fx 'exit_code=0' "$base/result.log"
grep -F 'PASS: exact frame/sample counts' "$base/result.log"
ssh "${opts[@]}" "$board" "test \"\$(cat '$baseline/result')\" = exit_code=0"
stage=$(ssh "${opts[@]}" "$board" 'umask 077; mktemp -d /tmp/e200-v4-diag.XXXXXX')
[[ $stage =~ ^/tmp/e200-v4-diag\.[[:alnum:]]{6}$ ]]
printf '%s\n' "$stage" > "$work/remote-stage.txt"
files=(gnss-ps-diag brdc0010.22n gps-v4-static.conf board-check.sh board-mixed.sh SHA256SUMS)
(cd "$work" && scp -O "${opts[@]}" "${files[@]}" "$board:$stage/")
ssh "${opts[@]}" "$board" "sh '$stage/board-check.sh' '$stage'" 2>&1 | tee "$work/board-check.log"

drive_network() {
    local stop=$1 limit=$2
    python3 - "$stop" "$limit" <<'PY'
import os, sys, time
stop, limit = sys.argv[1], float(sys.argv[2])
interval, payload = .0625, bytes(65536)
start = time.monotonic()
count = 0
try:
    while time.monotonic()-start < limit and not os.path.exists(stop):
        sys.stdout.buffer.write(payload)
        sys.stdout.buffer.flush()
        count += 1
        time.sleep(max(0, start+count*interval - time.monotonic()))
except BrokenPipeError:
    pass
PY
}

mixed() {
    local ms=$1 name=$2 dir=$stage/$2 tx local_stop=$work/$2-network-stop rc=0
    rm -f -- "$local_stop"
    ssh "${opts[@]}" "$board" "cd '$stage' && mkdir '$name' && cp gnss-ps-diag brdc0010.22n gps-v4-static.conf board-check.sh board-mixed.sh SHA256SUMS '$name'/ && cd '$name' && (nohup sh ./board-mixed.sh '$dir' '$ms' </dev/null > mixed.log 2>&1 & echo \$! > job.pid)"
    for i in {1..20}; do
        if ssh "${opts[@]}" "$board" "test -e '$dir/mixed.ready' || test -e '$dir/mixed.result'"; then break; fi
        sleep .1
    done
    if ! ssh "${opts[@]}" "$board" "test -e '$dir/mixed.ready'"; then
        ssh "${opts[@]}" "$board" "cd '$dir' && cat mixed.log dd-preflight.log mixed.result" | tee "$work/$name.log"
        return 1
    fi
    (drive_network "$local_stop" "$((ms/1000+20))" | ssh "${opts[@]}" "$board" \
        "cd '$dir' && touch network.ready && dd of=/dev/null bs=65536 2> network.log") > "$work/$name-network.log" 2>&1 &
    tx=$!
    timeout "$((ms/1000+30))" ssh "${opts[@]}" "$board" "cd '$dir' && sh -s" <<'REMOTE' | tee "$work/$name.log" || rc=$?
set -eu
while [ ! -f mixed.result ]; do
    kill -0 "$(cat job.pid)" || { cat mixed.log; exit 1; }
    sleep 1
done
cat mixed.result mixed.log
[ "$(cat mixed.result)" = exit_code=0 ]
REMOTE
    touch "$local_stop"
    wait "$tx" || rc=1
    return "$rc"
}

mixed 10005 mixed-short
printf 'Starting the 30-minute mixed-load run\n'
mixed 1800000 mixed-30min
