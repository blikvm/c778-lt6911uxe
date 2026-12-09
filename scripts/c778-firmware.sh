#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
shopt -s nullglob
export PATH=/usr/sbin:/usr/bin:/sbin:/bin

project=$(cd -- "$(dirname -- "$0")/.." && pwd)
binary="$project/firmware/c778-flash"
[[ -x "$binary" ]] || binary="$(dirname -- "$0")/c778-flash"

usage() {
    cat >&2 <<USAGE
Usage: sudo $0 check IMAGE.bin
       sudo $0 update IMAGE.bin BACKUP.bin
USAGE
    exit 1
}

mode=${1:-}
case "$mode:$#" in
    check:2|update:3|ensure:4) ;;
    *) usage ;;
esac

[[ $EUID == 0 ]] || { echo 'Run with sudo.' >&2; exit 1; }
[[ -x "$binary" && -r "$2" ]] || { echo 'Build make firmware and supply a readable BIN.' >&2; exit 1; }
read -r -d '' model < /proc/device-tree/model || true
[[ $model == 'Raspberry Pi 5 Model B'* ]] || { echo 'Expected Raspberry Pi 5 Model B.' >&2; exit 1; }

image=$2
device=/sys/bus/i2c/devices/10-002b
driver=/sys/bus/i2c/drivers/c778_lt6911uxe
status_file=
[[ $mode != ensure ]] || status_file=$4
restore_bridge=0
restore_csi=0
hold_status=1

set_state() {
    [[ -n $status_file ]] || return 0
    printf '%s\n' "$1" > "$status_file.tmp"
    chmod 0644 "$status_file.tmp"
    mv -f -- "$status_file.tmp" "$status_file"
}

cleanup() {
    rc=$?
    trap - EXIT
    if (( restore_bridge )); then
        if ! printf '%s\n' 10-002b > "$driver/bind" ||
            [[ $(readlink -f "$device/driver" || true) != "$driver" ]]; then
            echo 'Could not restore C778 bridge driver.' >&2
            rc=1
        fi
    fi
    if (( restore_csi )) && ! modprobe rp1_cfe_downstream; then
        echo 'Could not restore CSI receiver driver.' >&2
        rc=1
    fi
    if [[ $mode == ensure ]]; then
        if (( rc == 0 && hold_status == 0 )); then
            set_state ready
        else
            set_state failed
        fi
    fi
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

set_state checking
exec 9>/run/lock/c778-firmware.lock
flock -n 9 || { echo 'Another C778 firmware operation is running.' >&2; exit 1; }
if [[ ! -r "$device/of_node/compatible" ]] ||
    ! grep -Fqx blicube,c778-lt6911uxe < <(tr '\0' '\n' < "$device/of_node/compatible"); then
    echo 'Load the C778 CSI0 overlay before using this tool.' >&2
    exit 1
fi
if [[ -L "$device/driver" && $(readlink -f "$device/driver") != "$driver" ]]; then
    echo 'Unexpected driver owns I2C 10-002b.' >&2
    exit 1
fi
capture_devices=(/dev/video* /dev/v4l-subdev* /dev/media*)
if (( ${#capture_devices[@]} )) && fuser -s "${capture_devices[@]}"; then
    echo 'Close capture applications before accessing C778 Flash.' >&2
    exit 1
fi
modprobe i2c-dev
# Remove the receiver first. Hot-rebinding only its sensor can Oops the Pi CFE.
if [[ -d /sys/module/rp1_cfe_downstream ]]; then
    rmmod rp1_cfe_downstream
    restore_csi=1
fi
if [[ -L "$device/driver" ]]; then
    printf '%s\n' 10-002b > "$driver/unbind"
    restore_bridge=1
fi

if [[ $mode != ensure ]]; then
    result=0
    "$binary" "$@" || result=$?
    case "$result" in
        2) echo 'The supplied image differs from Flash. No firmware was written.' ;;
        3|4) echo 'Flash verified. Reset or power-cycle the C778 module to activate.' ;;
    esac
    exit "$result"
fi

result=0
"$binary" check "$image" || result=$?
if (( result == 2 )); then
    backup_dir=$(mktemp -d -- "$3/flash-XXXXXXXX")
    set_state flashing
    result=0
    "$binary" update "$image" "$backup_dir/original.bin" || result=$?
fi

if (( result == 3 || result == 4 )); then
    set_state waiting-reset
    reset_seen=1
    if (( result == 4 )); then
        # The previous image had the same version bytes. Require a reset event.
        reset_seen=0
    fi
    reset_hook=/etc/c778-firmware/reset-module
    if [[ -e "$reset_hook" ]]; then
        if [[ ! -f "$reset_hook" || -L "$reset_hook" || ! -x "$reset_hook" ||
              $(stat -c %u "$reset_hook") != 0 ]] ||
            (( 8#$(stat -c %a "$reset_hook") & 022 )); then
            echo 'Reset hook must be root-owned and writable only by root.' >&2
            exit 1
        fi
        "$reset_hook"
        reset_seen=1
    fi
    echo 'Waiting for C778 to start the verified image.'
    while :; do
        result=0
        "$binary" runtime "$image" >/dev/null 2>&1 || result=$?
        case "$result" in
            0) (( reset_seen == 0 )) || break ;;
            3) ;;
            5) reset_seen=1 ;;
            *) echo 'Unable to read C778 runtime state.' >&2; exit 1 ;;
        esac
        sleep 1
    done
elif (( result != 0 )); then
    exit "$result"
fi

# A blank chip may not have bound when the overlay first loaded.
if [[ -d "$driver" ]]; then
    restore_bridge=1
else
    echo 'Expected C778 capture driver is unavailable.' >&2
    exit 1
fi
restore_csi=1
hold_status=0
