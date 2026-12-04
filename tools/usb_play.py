#!/usr/bin/env python3
"""Play a stereo stream to the XOVER USB speaker and print the CRCs LOOPBACK-USB must report (V2-10c).

Windows only: plays through winmm waveOut (ctypes, nothing to install) as 48 kHz 24-bit stereo
PCM. The firmware hashes each playback with lbusb_meter (3-byte little-endian L,R samples, zlib
CRC-32, from the first to the last non-zero frame); this tool computes the same values for the
exact samples it sends:
  usb_crc     the 24-bit samples as played (equal on the device only at host volume 100 %)
  scaled_crc  the same samples >> 5, the -30.1 dB the firmware applies before the DSP (AGENTS S3)
The board ends a playback after one second of silence, so a file with longer silent gaps gives one
result per segment; the CRCs are printed per segment, split the same way. The last line is JSON for
tools/hil_loopback.py.

Input: a WAV file (PCM 16/24/32-bit, any rate; resampled to 48 kHz with scipy if needed; mono is
duplicated) or --synth SECONDS for a deterministic test signal (chirp left, two-tone right).
Needs numpy (and scipy only for resampling).
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
import sys
import time
import wave
import zlib

import numpy as np

FS = 48000
BITS = 24
CHANNELS = 2
S24_MAX = (1 << (BITS - 1)) - 1
S24_MIN = -(1 << (BITS - 1))
S3_SHIFT = 5
SEGMENT_GAP_FRAMES = FS        # the board's LBUSB_SILENCE_FRAMES: one second of zeros ends a result
AMBIGUOUS_GAP_FRAMES = FS // 2 # gaps this much either side of the split point may split either way
DEVICE_HINT = "XOVER"
SYNTH_PEAK_DBFS = -1.0
CHIRP_F0_HZ = 20.0
CHIRP_F1_HZ = 20000.0
TONE_A_HZ = 997.0
TONE_B_HZ = 3001.0
FADE_S = 0.01

WAVE_FORMAT_EXTENSIBLE = 0xFFFE
CALLBACK_NULL = 0
WHDR_DONE = 0x1
MMSYSERR_NOERROR = 0
KSDATAFORMAT_SUBTYPE_PCM = (0x00000001, 0x0000, 0x0010, (0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71))
SPEAKER_FRONT_LEFT = 0x1
SPEAKER_FRONT_RIGHT = 0x2
POLL_S = 0.05


class GUID(ctypes.Structure):
    _fields_ = [("Data1", wt.DWORD), ("Data2", wt.WORD), ("Data3", wt.WORD), ("Data4", ctypes.c_ubyte * 8)]


class WAVEFORMATEX(ctypes.Structure):
    _pack_ = 1
    _fields_ = [("wFormatTag", wt.WORD), ("nChannels", wt.WORD), ("nSamplesPerSec", wt.DWORD),
                ("nAvgBytesPerSec", wt.DWORD), ("nBlockAlign", wt.WORD), ("wBitsPerSample", wt.WORD),
                ("cbSize", wt.WORD)]


class WAVEFORMATEXTENSIBLE(ctypes.Structure):
    _pack_ = 1
    _fields_ = [("Format", WAVEFORMATEX), ("wValidBitsPerSample", wt.WORD), ("dwChannelMask", wt.DWORD),
                ("SubFormat", GUID)]


class WAVEHDR(ctypes.Structure):
    pass


WAVEHDR._fields_ = [("lpData", ctypes.c_void_p), ("dwBufferLength", wt.DWORD), ("dwBytesRecorded", wt.DWORD),
                    ("dwUser", ctypes.c_size_t), ("dwFlags", wt.DWORD), ("dwLoops", wt.DWORD),
                    ("lpNext", ctypes.POINTER(WAVEHDR)), ("reserved", ctypes.c_size_t)]


class WAVEOUTCAPSW(ctypes.Structure):
    _fields_ = [("wMid", wt.WORD), ("wPid", wt.WORD), ("vDriverVersion", wt.UINT), ("szPname", wt.WCHAR * 32),
                ("dwFormats", wt.DWORD), ("wChannels", wt.WORD), ("wReserved1", wt.WORD), ("dwSupport", wt.DWORD)]


def find_device(winmm, hint: str) -> tuple:
    names = []
    for i in range(winmm.waveOutGetNumDevs()):
        caps = WAVEOUTCAPSW()
        if winmm.waveOutGetDevCapsW(i, ctypes.byref(caps), ctypes.sizeof(caps)) == MMSYSERR_NOERROR:
            names.append(caps.szPname)
            if hint.lower() in caps.szPname.lower():
                return i, caps.szPname
    raise OSError(f"no output device matching {hint!r}; found: {names}")


def to_s24(x: np.ndarray, src_bits: int) -> np.ndarray:
    x = x.astype(np.int64)
    if src_bits < BITS:
        return x << (BITS - src_bits)
    return x >> (src_bits - BITS)


def load_wav(path: str) -> np.ndarray:
    with wave.open(path, "rb") as w:
        nch, width, rate, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if width == 3:
        b = np.frombuffer(raw, dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        v = np.where(v >= (1 << 23), v - (1 << 24), v)
    elif width in (2, 4):
        v = np.frombuffer(raw, dtype=np.int16 if width == 2 else np.int32)
    else:
        raise ValueError(f"unsupported sample width {width * 8} bit (PCM 16/24/32 only)")
    x = to_s24(v.reshape(-1, nch), width * 8)
    if nch == 1:
        x = np.repeat(x, CHANNELS, axis=1)
    elif nch > CHANNELS:
        x = x[:, :CHANNELS]
    if rate != FS:
        from math import gcd
        from scipy.signal import resample_poly
        g = gcd(FS, rate)
        y = resample_poly(x.astype(np.float64), FS // g, rate // g, axis=0)
        x = np.clip(np.rint(y), S24_MIN, S24_MAX).astype(np.int64)
        print(f"resampled {rate} Hz -> {FS} Hz (scipy resample_poly)")
    return x


def synth(seconds: float) -> np.ndarray:
    n = int(seconds * FS)
    t = np.arange(n) / FS
    k = np.log(CHIRP_F1_HZ / CHIRP_F0_HZ)
    left = np.sin(2 * np.pi * CHIRP_F0_HZ * seconds / k * (np.exp(t / seconds * k) - 1))
    right = 0.5 * np.sin(2 * np.pi * TONE_A_HZ * t) + 0.5 * np.sin(2 * np.pi * TONE_B_HZ * t)
    fade = np.minimum(1.0, np.minimum(t, t[-1] - t) / FADE_S)
    amp = S24_MAX * 10 ** (SYNTH_PEAK_DBFS / 20)
    x = np.stack([left * fade, right * fade], axis=1) * amp
    return np.clip(np.rint(x), S24_MIN, S24_MAX).astype(np.int64)


def pack_s24(x: np.ndarray) -> bytes:
    u = (x.astype(np.int64) & 0xFFFFFF).astype(np.uint32).reshape(-1)
    b = np.stack([u & 0xFF, (u >> 8) & 0xFF, (u >> 16) & 0xFF], axis=1).astype(np.uint8)
    return b.tobytes()


def meter_crc(x: np.ndarray) -> tuple:
    """CRC and frame count exactly as lbusb_meter: first to last frame with a non-zero sample."""
    nz = np.flatnonzero(np.any(x != 0, axis=1))
    if nz.size == 0:
        return 0, 0
    span = x[nz[0]:nz[-1] + 1]
    return zlib.crc32(pack_s24(span)) & 0xFFFFFFFF, int(span.shape[0])


def segments(x: np.ndarray) -> tuple:
    """Splits at runs of at least SEGMENT_GAP_FRAMES all-zero frames, as the board does.
    Returns (list of (start, end) frame indices, number of gaps close to the split length)."""
    idx = np.flatnonzero(np.any(x != 0, axis=1))
    if idx.size == 0:
        return [], 0
    gap = np.diff(idx) - 1
    cut = np.flatnonzero(gap >= SEGMENT_GAP_FRAMES)
    ambiguous = int(np.count_nonzero(np.abs(gap - SEGMENT_GAP_FRAMES) < AMBIGUOUS_GAP_FRAMES))
    starts = [int(idx[0])] + [int(idx[c + 1]) for c in cut]
    ends = [int(idx[c]) for c in cut] + [int(idx[-1])]
    return list(zip(starts, ends)), ambiguous


def play(x: np.ndarray, hint: str) -> str:
    winmm = ctypes.WinDLL("winmm")
    dev, name = find_device(winmm, hint)
    fmt = WAVEFORMATEXTENSIBLE()
    block = CHANNELS * BITS // 8
    fmt.Format = WAVEFORMATEX(WAVE_FORMAT_EXTENSIBLE, CHANNELS, FS, FS * block, block, BITS,
                              ctypes.sizeof(WAVEFORMATEXTENSIBLE) - ctypes.sizeof(WAVEFORMATEX))
    fmt.wValidBitsPerSample = BITS
    fmt.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT
    d1, d2, d3, d4 = KSDATAFORMAT_SUBTYPE_PCM
    fmt.SubFormat = GUID(d1, d2, d3, (ctypes.c_ubyte * 8)(*d4))
    h = wt.HANDLE()
    rc = winmm.waveOutOpen(ctypes.byref(h), dev, ctypes.byref(fmt), 0, 0, CALLBACK_NULL)
    if rc != MMSYSERR_NOERROR:
        raise OSError(f"waveOutOpen failed ({rc}) on {name!r}")
    data = pack_s24(x)
    buf = ctypes.create_string_buffer(data, len(data))
    hdr = WAVEHDR()
    hdr.lpData = ctypes.cast(buf, ctypes.c_void_p)
    hdr.dwBufferLength = len(data)
    try:
        if winmm.waveOutPrepareHeader(h, ctypes.byref(hdr), ctypes.sizeof(hdr)) != MMSYSERR_NOERROR:
            raise OSError("waveOutPrepareHeader failed")
        if winmm.waveOutWrite(h, ctypes.byref(hdr), ctypes.sizeof(hdr)) != MMSYSERR_NOERROR:
            raise OSError("waveOutWrite failed")
        while not hdr.dwFlags & WHDR_DONE:
            time.sleep(POLL_S)
        winmm.waveOutUnprepareHeader(h, ctypes.byref(hdr), ctypes.sizeof(hdr))
    finally:
        winmm.waveOutClose(h)
    return name


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--wav", help="WAV file to play")
    src.add_argument("--synth", type=float, metavar="SECONDS", help="play the built-in test signal")
    ap.add_argument("--device", default=DEVICE_HINT, help="part of the output device name")
    ap.add_argument("--dry-run", action="store_true", help="print the CRCs without playing")
    args = ap.parse_args()
    x = load_wav(args.wav) if args.wav else synth(args.synth)
    peak = int(np.max(np.abs(x))) if x.size else 0
    spans, ambiguous = segments(x)
    print(f"stream frames={x.shape[0]} ({x.shape[0] / FS:.1f} s) peak={peak} segments={len(spans)}")
    if ambiguous:
        print(f"warning: {ambiguous} silent gap(s) within 0.5 s of the 1 s split point; the board may split "
              "differently")
    segs = []
    for start, end in spans:
        part = x[start:end + 1]
        usb_crc, frames = meter_crc(part)
        scaled_crc, scaled_frames = meter_crc(part >> S3_SHIFT)
        print(f"segment {start / FS:.2f}-{end / FS:.2f} s usb_crc={usb_crc:08x} scaled_crc={scaled_crc:08x}")
        segs.append({"usb_crc": f"{usb_crc:08x}", "usb_frames": frames, "scaled_crc": f"{scaled_crc:08x}",
                     "scaled_frames": scaled_frames})
    name = "" if args.dry_run else play(x, args.device)
    if name:
        print(f"played to {name!r}")
    print(json.dumps({"segments": segs, "ambiguous_gaps": ambiguous, "device": name}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
