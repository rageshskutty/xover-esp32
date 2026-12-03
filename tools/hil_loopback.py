#!/usr/bin/env python3
"""Build, flash and capture the LOOPBACK self-test (ADR 0024).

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
RESULT_MARK = "LOOPBACK RESULT"
SUMMARY_MARKS = ("LOOPBACK lane0", "LOOPBACK lane1", RESULT_MARK)


def build_and_flash(port: str, run_s: int) -> None:
    build = FIRMWARE / "build" / "loopback"
    build.mkdir(parents=True, exist_ok=True)
    defaults = build / "mode.defaults"
    defaults.write_text(
        "CONFIG_XOVER_BRINGUP_MODE_LOOPBACK=y\n"
        f"CONFIG_XOVER_LOOPBACK_RUN_S={run_s}\n",
        encoding="utf-8",
    )
    # idf.py is a shell function in the ESP-IDF PowerShell environment, so run
    # it through the environment's Python instead of relying on PATH.
    idf_path = os.environ.get("IDF_PATH")
    if not idf_path:
        raise OSError("IDF_PATH is not set: run from the ESP-IDF 5.5.6 environment")
    cmd = [
        sys.executable, str(pathlib.Path(idf_path) / "tools" / "idf.py"), "-B", "build/loopback", "-DIDF_TARGET=esp32s3",
        "-DSDKCONFIG=build/loopback/sdkconfig",
        "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;build/loopback/mode.defaults",
        "-p", port, "build", "flash",
    ]
    subprocess.run(cmd, cwd=FIRMWARE, check=True)


def capture(port: str, run_s: int, lines: list) -> None:
    import serial  # pyserial, from the ESP-IDF environment

    deadline = time.monotonic() + run_s + TIMEOUT_MARGIN_S
    with serial.Serial(port, BAUD, timeout=1) as ser:
        while time.monotonic() < deadline:
            raw = ser.readline()
            if not raw:
                continue
            line = raw.decode("utf-8", errors="replace").rstrip()
            lines.append(line)
            if RESULT_MARK in line:
                return
    raise TimeoutError("no LOOPBACK RESULT line before the deadline")


def write_log(path: pathlib.Path, lines: list) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", required=True)
    ap.add_argument("--run-s", type=int, default=60)
    ap.add_argument("--log", default=None)
    args = ap.parse_args()

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M")
    log_path = pathlib.Path(args.log) if args.log else REPO / "docs" / "bringup-logs" / f"loopback-{stamp}.txt"
    lines: list = []
    try:
        build_and_flash(args.port, args.run_s)
        capture(args.port, args.run_s, lines)
    except (subprocess.CalledProcessError, TimeoutError, OSError, ImportError) as exc:
        print(f"hil_loopback: error: {exc}", file=sys.stderr)
        if lines:
            write_log(log_path, lines)
        return 2

    write_log(log_path, lines)
    for line in lines:
        if any(m in line for m in SUMMARY_MARKS):
            print(line)
    print(f"log: {log_path}")
    return 0 if any(RESULT_MARK + " PASS" in line for line in lines) else 1


if __name__ == "__main__":
    sys.exit(main())
