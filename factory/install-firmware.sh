#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run with sudo from the factory checkout. The image is supplied by the operator.
set -euo pipefail
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
base=$(cd -- "$(dirname -- "$0")/.." && pwd)

if [[ $EUID != 0 || $# != 2 ]]; then
    echo "Usage: sudo $0 DESKTOP_USER PRODUCTION.hex" >&2
    exit 1
fi
user=$1
[[ $user =~ ^[a-z_][a-z0-9_-]*$ ]] && id "$user" >/dev/null
[[ $user != root ]] || exit 1
for command in zenity fuser flock visudo sha256sum; do command -v "$command" >/dev/null; done
[[ -x "$base/firmware/c778-flash" ]] || { echo 'Run make firmware first.' >&2; exit 1; }

temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
python3 "$base/scripts/c778-hex-to-bin.py" "$2" "$temp/production.bin"
(cd "$temp" && sha256sum production.bin > production.bin.sha256)

lib=/usr/local/lib/c778-firmware
conf=/etc/c778-firmware
install -d -m 0755 "$lib" "$conf"
install -m 0755 "$base/firmware/c778-flash" "$base/scripts/c778-firmware.sh" "$lib/"
install -m 0644 "$temp/production.bin" "$conf/production.bin"
cat > "$temp/c778-factory-firmware.service" <<'UNIT'
[Unit]
Description=Check or program C778 production firmware before factory testing
Requires=c778-factory-hardware.service
After=c778-factory-hardware.service

[Service]
Type=oneshot
WorkingDirectory=/etc/c778-firmware
ExecStartPre=/usr/bin/sha256sum -c production.bin.sha256
ExecStart=/usr/local/lib/c778-firmware/c778-firmware.sh ensure /etc/c778-firmware/production.bin /var/lib/c778-firmware /run/c778-firmware/state
RuntimeDirectory=c778-firmware
RuntimeDirectoryPreserve=yes
StateDirectory=c778-firmware
StateDirectoryMode=0700
TimeoutStartSec=infinity
RemainAfterExit=yes
UNIT
printf '%s ALL=(root) NOPASSWD: /usr/bin/systemctl start --no-block c778-factory-firmware.service\n' "$user" > "$temp/c778-factory-firmware"
visudo -c -f "$temp/c778-factory-firmware"
install -m 0644 "$temp/c778-factory-firmware.service" /etc/systemd/system/
install -m 0440 "$temp/c778-factory-firmware" /etc/sudoers.d/
install -m 0644 "$temp/production.bin.sha256" "$conf/production.bin.sha256"
# This also permits installing into an offline mounted image with chroot.
if [[ -d /run/systemd/system ]]; then
    systemctl daemon-reload
fi
echo 'Production firmware preflight installed. It runs on the next factory desktop startup.'
