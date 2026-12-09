#!/bin/bash
set -euo pipefail
base=$(cd -- "$(dirname -- "$0")/.." && pwd)
cd "$base"
if [[ -f /etc/c778-firmware/production.bin.sha256 ]]; then
 bash scripts/load.sh --allow-unbound
else
 bash scripts/load.sh
fi
if ! grep -q C778I2S /proc/asound/cards; then
 dtoverlay "$base/factory/c778-audio.dtbo"
fi
