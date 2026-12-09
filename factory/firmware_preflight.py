# SPDX-License-Identifier: GPL-2.0-only
"""Display the production firmware gate before starting the factory test."""
import subprocess
import time
from pathlib import Path

CONFIG = Path("/etc/c778-firmware/production.bin.sha256")
STATE = Path("/run/c778-firmware/state")
SERVICE = "c778-factory-firmware.service"
MESSAGES = {
    "checking": "正在检查 C778 生产固件",
    "flashing": "正在烧录 C778 固件，请勿断电",
    "waiting-reset": "正在等待 C778 启动已校验固件。若模块未自动复位，请将 C778 断电再上电。",
}


def run():
    if not CONFIG.is_file():
        return True

    progress = subprocess.Popen(
        ["zenity", "--progress", "--pulsate", "--no-cancel", "--auto-close",
         "--title=C778 工厂测试", "--width=530", f"--text={MESSAGES['checking']}"],
        stdin=subprocess.PIPE, text=True,
    )
    previous = None
    success = False
    try:
        subprocess.run(
            ["sudo", "-n", "/usr/bin/systemctl", "start", "--no-block", SERVICE],
            check=True,
        )
        deadline = time.monotonic() + 20
        while True:
            try:
                state = STATE.read_text().strip()
            except FileNotFoundError:
                if time.monotonic() > deadline:
                    raise RuntimeError("未收到烧录服务状态")
                state = "checking"

            if state == "failed":
                raise RuntimeError("生产固件检查或烧录失败")
            if state == "ready":
                if progress.poll() is None:
                    progress.stdin.write("100\n")
                    progress.stdin.flush()
                success = True
                return True
            if state in MESSAGES and state != previous and progress.poll() is None:
                progress.stdin.write(f"# {MESSAGES[state]}\n")
                progress.stdin.flush()
                previous = state
            time.sleep(0.25)
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        subprocess.run(
            ["zenity", "--error", "--title=C778 工厂测试", "--width=530",
             f"--text={error}\n请查看 journalctl -u {SERVICE}"],
            check=False,
        )
        return False
    finally:
        progress.stdin.close()
        if not success and progress.poll() is None:
            progress.terminate()
        progress.wait()
