#!/bin/sh
set -eu
board_config=$(dirname "$0")
install -D -m 644 "$board_config/interfaces" "$1/etc/network/interfaces"
install -D -m 755 "${GNSS_BOARD_ID:?missing ID utility}" "$1/usr/bin/gnss-board-id"
install -D -m 755 "${GNSS_PS:?missing PS verifier}" "$1/usr/bin/gnss-ps"
install -D -m 755 "${GNSS_MAILBOX_TEST:?missing mailbox diagnostic}" "$1/usr/bin/gnss-mailbox-test"
printf 'firmware=e200-gnss-shell-v2\nprofile=%s\n' "$E200_PROFILE" > "$1/etc/e200-firmware-release"

if [ "$E200_PROFILE" = lab ]; then
    client_key=${E200_SSH_AUTHORIZED_KEY:?lab requires E200_SSH_AUTHORIZED_KEY}
    host_key=${E200_SSH_HOST_KEY:?lab requires E200_SSH_HOST_KEY}
    # Accept one OpenSSH Ed25519 public key; never embed a client private key.
    if ! awk 'NR == 1 && $1 == "ssh-ed25519" && NF >= 2 { ok=1 }
              END { exit !(NR == 1 && ok) }' "$client_key" ||
       ! ssh-keygen -lf "$client_key" >/dev/null; then
        echo 'E200_SSH_AUTHORIZED_KEY must be one OpenSSH Ed25519 public key' >&2
        exit 1
    fi
    host_pub=$(dropbearkey -y -f "$host_key" | awk '$1 == "ssh-ed25519" {print $1, $2}')
    if [ -z "$host_pub" ]; then
        echo 'E200_SSH_HOST_KEY must be a per-board Dropbear Ed25519 host key' >&2
        exit 1
    fi

    install -d -m 700 "$1/etc/e200-ssh" "$1/root/.ssh"
    install -m 600 "$client_key" "$1/root/.ssh/authorized_keys"
    install -m 600 "$host_key" "$1/etc/e200-ssh/host_key"
    printf '%s\n' "$host_pub" > "$1/etc/e200-ssh/host_key.pub"
    install -m 755 "$board_config/S50dropbear" "$1/etc/init.d/S50dropbear"
fi
