#!/usr/bin/env python3
"""Build, flash and capture the LOOPBACK self-test (ADR 0024); --mode dsp runs LOOPBACK-DSP (V1-31).

--mode usb runs LOOPBACK-USB (V2-10c): once the board reports ready, tools/usb_play.py plays
--wav FILE or --synth SECONDS to the XOVER USB speaker (run by --player-python, which needs
numpy), and the board's CRCs are compared with the ones the player computed for the samples it
sent, one result per segment (the board ends a result after one second of silence). The PC must
have the board's native USB port connected and its volume at 100 %.

Run from the ESP-IDF 5.5.6 environment (idf.py and pyserial available).
Exit code: 0 on PASS, 1 on FAIL, 2 on timeout or tool error.
The captured log is written as is; the firmware never prints credentials.
"""
import argparse
import json
import os
import re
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
USB_READY_S = 60          # boot, graph build and USB start
USB_ENUM_S = 3            # let Windows enumerate the speaker after the board is ready
USB_RESULT_S = 30         # one second of silence ends a playback; margin for the host to stop
RESET_PULSE_S = 0.1       # EN held low through RTS, as esptool's hard reset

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
    "usb": {
        "config": "CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_USB=y",
        "build_dir": "loopback-usb",
        "result_mark": "LOOPBACK-USB RESULT",
        "ready_mark": "LOOPBACK-USB ready",
        "summary_marks": ("LOOPBACK-USB taps", "LOOPBACK-USB stats"),
        "log_prefix": "loopback-usb",
        "extra_s": 0,
    },
}


def build_and_flash(port: str, run_s: int, mode: dict) -> None:
    rel = f"build/{mode['build_dir']}"
    build = FIRMWARE / rel
    build.mkdir(parents=True, exist_ok=True)
    defaults = build / "mode.defaults"
    text = f"{mode['config']}\n"
    if "ready_mark" not in mode:  # LOOPBACK-USB runs until reset, per playback
        text += f"CONFIG_XOVER_LOOPBACK_RUN_S={run_s}\n"
    defaults.write_text(text, encoding="utf-8")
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


def read_line(ser, lines: list) -> str:
    raw = ser.readline()
    if not raw:
        return ""
    line = raw.decode("utf-8", errors="replace").rstrip()
    lines.append(line)
    return line


def capture_usb(port: str, lines: list, mode: dict, player_cmd: list) -> dict:
    """Resets the board, waits for ready, runs the player and captures one result line per segment the
    player reports; returns the player's JSON."""
    import serial  # pyserial, from the ESP-IDF environment

    with serial.Serial(port, BAUD, timeout=1) as ser:
        # Reset the board so the ready line is printed again (needed with --no-flash).
        ser.dtr = False
        ser.rts = True
        time.sleep(RESET_PULSE_S)
        ser.rts = False
        deadline = time.monotonic() + USB_READY_S
        while mode["ready_mark"] not in read_line(ser, lines):
            if time.monotonic() > deadline:
                raise TimeoutError(f"no {mode['ready_mark']} line before the deadline")
        time.sleep(USB_ENUM_S)
        player = subprocess.Popen(player_cmd, cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  text=True)
        first = len(lines)
        while player.poll() is None:
            read_line(ser, lines)
        out = player.stdout.read() if player.stdout else ""
        lines.extend(f"[player] {ln}" for ln in out.splitlines())
        if player.returncode != 0:
            raise OSError(f"player failed ({player.returncode}): {out.strip()[-300:]}")
        expect = json.loads(out.strip().splitlines()[-1])
        want = len(expect["segments"])
        deadline = time.monotonic() + USB_RESULT_S
        while sum(mode["result_mark"] in ln for ln in lines[first:]) < want:
            read_line(ser, lines)
            if time.monotonic() > deadline:
                raise TimeoutError(f"fewer than {want} {mode['result_mark']} lines before the deadline")
    return expect


def judge_usb(lines: list, expect: dict, result_mark: str) -> tuple:
    """PASS only if, for every segment, the board passed (scaled == rx) and its CRCs equal the file's."""
    segs = expect["segments"]
    results = [ln for ln in lines if result_mark in ln and not ln.startswith("[player]")][-len(segs):]
    checks = [(len(segs) > 0 and len(results) == len(segs), f"{len(results)} board results for {len(segs)} segments")]
    for k, (res, want) in enumerate(zip(results, segs), start=1):
        got = dict(re.findall(r"(\w+_crc)=([0-9a-f]{8})", res))
        checks += [
            (result_mark + " PASS" in res, f"segment {k} board: scaled tap == rx tap"),
            (got.get("usb_crc") == want["usb_crc"], f"segment {k} usb_crc {got.get('usb_crc')} == file {want['usb_crc']}"),
            (got.get("scaled_crc") == want["scaled_crc"],
             f"segment {k} scaled_crc {got.get('scaled_crc')} == file>>5 {want['scaled_crc']}"),
            (got.get("rx_crc") == want["scaled_crc"],
             f"segment {k} rx_crc {got.get('rx_crc')} == file>>5 {want['scaled_crc']}"),
        ]
    report = [f"LOOPBACK-USB check {'ok  ' if ok else 'FAIL'} {what}" for ok, what in checks]
    return all(ok for ok, _ in checks), report


def write_log(path: pathlib.Path, lines: list) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", required=True)
    ap.add_argument("--run-s", type=int, default=60)
    ap.add_argument("--mode", choices=sorted(MODES), default="raw")
    ap.add_argument("--log", default=None)
    ap.add_argument("--wav", help="usb mode: WAV file to play")
    ap.add_argument("--synth", type=float, metavar="SECONDS", help="usb mode: play the built-in test signal")
    ap.add_argument("--player-python", default="python", help="usb mode: Python with numpy for usb_play.py")
    ap.add_argument("--no-flash", action="store_true", help="skip build and flash (firmware already on board)")
    args = ap.parse_args()
    if args.mode == "usb" and bool(args.wav) == (args.synth is not None):
        ap.error("--mode usb needs exactly one of --wav FILE or --synth SECONDS")
    mode = MODES[args.mode]
    result_mark = mode["result_mark"]
    summary_marks = mode["summary_marks"] + (result_mark,)

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M")
    default_log = REPO / "docs" / "bringup-logs" / f"{mode['log_prefix']}-{stamp}.txt"
    log_path = pathlib.Path(args.log) if args.log else default_log
    lines: list = []
    expect = None
    try:
        if not args.no_flash:
            build_and_flash(args.port, args.run_s, mode)
        if "ready_mark" in mode:
            src = ["--wav", args.wav] if args.wav else ["--synth", str(args.synth)]
            player = [args.player_python, str(REPO / "tools" / "usb_play.py"), *src]
            expect = capture_usb(args.port, lines, mode, player)
        else:
            capture(args.port, args.run_s + mode["extra_s"], lines, result_mark)
    except (subprocess.CalledProcessError, TimeoutError, OSError, ImportError, ValueError) as exc:
        print(f"hil_loopback: error: {exc}", file=sys.stderr)
        if lines:
            write_log(log_path, lines)
        return 2

    passed = any(result_mark + " PASS" in line for line in lines)
    if expect is not None:
        passed, report = judge_usb(lines, expect, result_mark)
        lines.extend(report)
        summary_marks += ("LOOPBACK-USB check", "[player]")
    write_log(log_path, lines)
    for line in lines:
        if any(m in line for m in summary_marks):
            print(line)
    print(f"log: {log_path}")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
