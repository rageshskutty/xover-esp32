#!/usr/bin/env python3
"""Build, flash and capture the LOOPBACK self-test (ADR 0024); --mode dsp runs LOOPBACK-DSP (V1-31).

Run from the ESP-IDF 5.5.6 environment (idf.py and pyserial available).
Exit code: 0 on PASS, 1 on FAIL, 2 on timeout or tool error.
The captured log is written as is; the firmware never prints credentials.
"""
import argparse
import os
import datetime
import pathlib
import subprocess
import sys
import time

REPO = pathlib.Path(__file__).resolve().parent.parent
FIRMWARE = REPO / "firmware"
BAUD = 115200
TIMEOUT_MARGIN_S = 60
# LOOPBACK-DSP: ramp up, three 500 ms settles and three 1 s measurements run before the soak result.
DSP_EXTRA_S = 15

MODES = {
    "raw": {
        "config": "CONFIG_XOVER_BRINGUP_MODE_LOOPBACK=y",
        "build_dir": "loopback",
        "result_mark": "LOOPBACK RESULT",
        "summary_marks": ("LOOPBACK lane0", "LOOPBACK lane1"),
        "log_prefix": "loopback",
        "extra_s": 0,
    },
    "dsp": {
        "config": "CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP=y",
        "build_dir": "loopback-dsp",
        "result_mark": "LOOPBACK-DSP RESULT",
        "summary_marks": ("LOOPBACK-DSP",),
        "log_prefix": "loopback-dsp",
        "extra_s": DSP_EXTRA_S,
    },
}


def build_and_flash(port: str, run_s: int, mode: dict) -> None:
    rel = f"build/{mode['build_dir']}"
    build = FIRMWARE / rel
    build.mkdir(parents=True, exist_ok=True)
    defaults = build / "mode.defaults"
    defaults.write_text(
        f"{mode['config']}\n"
        f"CONFIG_XOVER_LOOPBACK_RUN_S={run_s}\n",
        encoding="utf-8",
    )
    # idf.py is a shell function in the ESP-IDF PowerShell environment, so run
    # it through the environment's Python instead of relying on PATH.
    idf_path = os.environ.get("IDF_PATH")
    if not idf_path:
        raise OSError("IDF_PATH is not set: run from the ESP-IDF 5.5.6 environment")
    cmd = [
        sys.executable, str(pathlib.Path(idf_path) / "tools" / "idf.py"), "-B", rel, "-DIDF_TARGET=esp32s3",
        f"-DSDKCONFIG={rel}/sdkconfig",
        f"-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;{rel}/mode.defaults",
        "-p", port, "build", "flash",
    ]
    subprocess.run(cmd, cwd=FIRMWARE, check=True)


def capture(port: str, wait_s: int, lines: list, result_mark: str) -> None:
    import serial  # pyserial, from the ESP-IDF environment

    deadline = time.monotonic() + wait_s + TIMEOUT_MARGIN_S
    with serial.Serial(port, BAUD, timeout=1) as ser:
        while time.monotonic() < deadline:
            raw = ser.readline()
            if not raw:
                continue
            line = raw.decode("utf-8", errors="replace").rstrip()
            lines.append(line)
            if result_mark in line:
                return
    raise TimeoutError(f"no {result_mark} line before the deadline")


def write_log(path: pathlib.Path, lines: list) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", required=True)
    ap.add_argument("--run-s", type=int, default=60)
    ap.add_argument("--mode", choices=sorted(MODES), default="raw")
    ap.add_argument("--log", default=None)
    args = ap.parse_args()
    mode = MODES[args.mode]
    result_mark = mode["result_mark"]
    summary_marks = mode["summary_marks"] + (result_mark,)

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M")
    default_log = REPO / "docs" / "bringup-logs" / f"{mode['log_prefix']}-{stamp}.txt"
    log_path = pathlib.Path(args.log) if args.log else default_log
    lines: list = []
    try:
        build_and_flash(args.port, args.run_s, mode)
        capture(args.port, args.run_s + mode["extra_s"], lines, result_mark)
    except (subprocess.CalledProcessError, TimeoutError, OSError, ImportError) as exc:
        print(f"hil_loopback: error: {exc}", file=sys.stderr)
        if lines:
            write_log(log_path, lines)
        return 2

    write_log(log_path, lines)
    for line in lines:
        if any(m in line for m in summary_marks):
            print(line)
    print(f"log: {log_path}")
    return 0 if any(result_mark + " PASS" in line for line in lines) else 1


if __name__ == "__main__":
    sys.exit(main())
