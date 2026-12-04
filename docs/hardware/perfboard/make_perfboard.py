#!/usr/bin/env python3
"""Generate the xover perfboard (2.54 mm dotted board) layout.

Outputs, next to this script:
  schematic.svg  circuit diagram, net-label style (no crossing connections)
  circuit.svg    circuit diagram with drawn wires, checked for crossings
  placement.svg  top (component) side: sockets, pin 1, parts, hole grid
  wiring.svg     top side with every wire drawn as a numbered air-wire
  bottom.svg     solder side, mirrored left-right, as you see it when soldering
  README.md      wiring table, placement table, solder and test order, BOM, open items
  xover-perfboard.pdf  all of the above in one printable file (A4 landscape)

Stdlib only, so no new dependency (AGENTS X4). Output is deterministic (no dates).
Every pin and net is taken from the repo sources in SOURCES. A fact that the repo
does not hold is printed as TO CONFIRM and listed in docs/questions.md (Q25).

Run from the repo root:  python docs/hardware/perfboard/make_perfboard.py
"""

import math
import os
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))

SOURCES = [
    ("BC", "firmware/main/board_config.h", "GPIO numbers, I2C addresses, lane split"),
    ("PM", "docs/hw-pinmap.md", "header label order, DAC wiring, straps, 33 ohm and 470 ohm rule, mute maths"),
    ("SW", "docs/hardware/shield-wiring.md", "netlist incl. PCM1808, part refs R1-R12, wire-length rules"),
    ("AD", "docs/hardware/adafruit-pcm5122-breakout.md", "DAC pad names, JP3 pad 7 = MUTE, strap pads"),
    ("HA", "docs/hardware/header-pin-availability.md", "header order, free pins, wire-length estimates"),
    ("BOM", "docs/bom.md", "parts A1-A10, test equipment"),
    ("PB", "docs/prebringup.md", "bring-up phases P0-P6"),
    ("AG", "AGENTS.md", "safety rules S2, S3, S7"),
]

# ---------------------------------------------------------------------------
# Board geometry (hole coordinates; x to the right, y down, on the TOP side,
# USB-C edge at the bottom). Hole (0,0) is the top-left hole.
# ---------------------------------------------------------------------------
W, H = 64, 40
PITCH_MM = 2.54

# ESP32-S3 dev board, face up, USB-C ports toward the bottom edge.
# Header label order from [PM] section 1 / [HA] section 1 (left then right header,
# read from the 3V3 end). The row spacing in holes is NOT in the repo: TO CONFIRM.
# ADR 0035: the ESP32 sits in the middle. Its left header (lane 0, I2C, MUTE) faces DAC0 and
# DAC1, its right header (lane 1, ADC data) faces DAC2 and the PCM1808.
ESP_A_X, ESP_B_X, ESP_Y0 = 27, 37, 17
ROW_A = ["3V3", "3V3", "RST", "4", "5", "6", "7", "15", "16", "17", "18", "8", "3",
         "46", "9", "10", "11", "12", "13", "14", "5Vin", "GND"]
ROW_B = ["GND", "TX", "RX", "1", "2", "42", "41", "40", "39", "38", "37", "36", "35",
         "0", "45", "48", "47", "21", "20", "19", "GND", "GND"]


def pa(i):
    """ESP32 left-header (row A) pin i, 1-based, as a hole."""
    return (ESP_A_X, ESP_Y0 + i - 1)


def pb(i):
    return (ESP_B_X, ESP_Y0 + i - 1)


def gpio_a(n):
    return pa(ROW_A.index(str(n)) + 1)


def gpio_b(n):
    return pb(ROW_B.index(str(n)) + 1)


# Adafruit PCM5122 breakout. JP3 order = table order in [AD] 2.1, which puts MUTE at
# pad 7 as the Adafruit netlist says ([AD] 6.1). Config-row order = [AD] 2.2 table
# order: TO CONFIRM against the silk. Row spacing (7 holes here): TO CONFIRM.
JP3 = ["VIN", "GND", "WSEL", "DIN", "BCK", "MCK", "MUTE", "Lout", "AGND", "Rout"]
CFG = ["MOD1", "MOD2", "A1", "A2", "SDA", "SCL", "ATT0", "AGN", "FMT", "FILT", "DEEM"]
DACS = [  # name, I2C address [BC], config-row column, JP3 column, straps to 3V3 [PM 3]
    ("DAC0", "0x4C", 1, 8, ["MOD2"], "lane 0, slots 0-1"),
    ("DAC1", "0x4D", 12, 19, ["MOD2", "A1"], "lane 0, slots 2-3"),
    ("DAC2", "0x4E", 44, 51, ["MOD2", "A2"], "lane 1, plain I2S"),
]


def jp3(d, name):
    """JP3 pad as a hole. Pad 1 (VIN) is at the bottom (y=10), pad 10 (Rout) at the top."""
    k = JP3.index(name) + 1
    return (DACS[d][3], 11 - k)


def cfg(d, name):
    k = CFG.index(name) + 1
    return (DACS[d][2], 12 - k)


# PCM1808 ADC module: footprint and pin order are NOT in the repo (TO CONFIRM).
# The zone is reserved; wires end at labelled tie points on its top edge, and are
# moved to the real module pads by function once the module is in hand.
ADC_ZONE = (46, 24, 63, 37)  # x0, y0, x1, y1 (holes), right of the ESP32 (ADR 0035)
ADC_TIE = {"VDD": (48, 24), "GND": (50, 24), "VCC": (52, 24), "SCKI": (54, 24),
           "BCK": (56, 24), "LRCK": (58, 24), "DOUT": (60, 24)}

TRUNK_3V3_Y, TRUNK_GND_Y = 12, 13
TRUNK_X1 = 53  # trunks run above the ESP32 from column 1 to DAC2
STAR = (26, 38)  # bridged to ESP32 row A pin 22 (GND)
STAR_TAP = (25, 38)  # bridged to the star; R9 returns here
GND_DROP_X = 24  # GND trunk down to the star

# Resistors on the top side, lying flat, 4-hole span. (ref, value, net, a, b, note)
RES = []
# Left header resistors point left (columns 26 to 22), right header ones point right (38 to 42).
for ref, net, gp in (("R1", "MCLK0", 4), ("R2", "BCLK0", 5), ("R3", "WS0", 6), ("R4", "DOUT0", 7)):
    y = gpio_a(gp)[1]
    RES.append((ref, "33 ohm", net, (ESP_A_X - 1, y), (ESP_A_X - 5, y), "series, at the ESP32 end [PM 6] [SW 2]"))
for ref, net, gp in (("R10", "MCLK1", 1), ("R11", "BCLK1", 2), ("R12", "WS1", 42), ("R5", "DOUT2", 41)):
    y = gpio_b(gp)[1]
    RES.append((ref, "33 ohm", net, (ESP_B_X + 1, y), (ESP_B_X + 5, y), "series, at the ESP32 end [PM 6] [SW 2]"))
_y17 = gpio_a(17)[1]
RES.append(("R9", "470 ohm", "MUTE", (ESP_A_X - 1, _y17), (ESP_A_X - 5, _y17),
            "MUTE pull-down to GND, exactly one [PM 6.1]"))
_y21 = gpio_b(21)[1]
RES.append(("R13", "470 ohm", "LED", (ESP_B_X + 1, _y21), (ESP_B_X + 5, _y21),
            "admin LED series resistor [PM 6] (ref new here)"))
LED = ("D1", (ESP_B_X + 6, _y21), (ESP_B_X + 7, _y21))  # anode, cathode


def _out(r):
    """+1 for a resistor that points right of the ESP32, -1 for one that points left."""
    return 1 if r[4][0] > r[3][0] else -1


# Solder bridges on the bottom side between adjacent pads.
BRIDGES = []
for r in RES:
    BRIDGES.append(((r[3][0] - _out(r), r[3][1]), r[3]))     # ESP32 pin -> resistor lead
for r in RES:
    if r[2] in ("BCLK1", "WS1", "MCLK1"):
        BRIDGES.append((r[4], (r[4][0] + _out(r), r[4][1])))  # second wire point for the ADC branch
BRIDGES.append((RES[-1][4], LED[1]))
BRIDGES.append((pa(22), STAR))
BRIDGES.append((STAR, STAR_TAP))

# ---------------------------------------------------------------------------
# Nets and wires. Colour = suggested insulated-wire colour.
# ---------------------------------------------------------------------------
NET_COLOUR = {
    "3V3": ("red", (0.85, 0.10, 0.10)), "5V": ("orange", (0.95, 0.55, 0.05)),
    "GND": ("black", (0.10, 0.10, 0.10)),
    "MCLK0": ("yellow", (0.80, 0.70, 0.00)), "MCLK1": ("yellow", (0.80, 0.70, 0.00)),
    "BCLK0": ("green", (0.10, 0.60, 0.20)), "BCLK1": ("green", (0.10, 0.60, 0.20)),
    "WS0": ("blue", (0.10, 0.30, 0.85)), "WS1": ("blue", (0.10, 0.30, 0.85)),
    "DOUT0": ("purple", (0.55, 0.15, 0.70)), "DOUT2": ("purple", (0.55, 0.15, 0.70)),
    "ADC_DOUT": ("brown", (0.50, 0.30, 0.10)),
    "SDA": ("grey", (0.50, 0.50, 0.50)), "SCL": ("white (draw: cyan)", (0.00, 0.65, 0.70)),
    "MUTE": ("white + marker stripe (draw: pink)", (0.90, 0.30, 0.60)),
    "LED": ("black", (0.10, 0.10, 0.10)),
    "LED_A": ("(on board: R13 leads)", (0.60, 0.00, 0.00)),
    "LINE": ("(not wired; DAC jack)", (0.35, 0.35, 0.35)),
}
LANE1 = {"MCLK1", "BCLK1", "WS1", "DOUT2", "ADC_DOUT"}


def hole(q):
    return "(%d,%d)" % q


def esp_txt(pin):
    x, y = pin
    if x == ESP_A_X:
        lab = ROW_A[y - ESP_Y0]
        side, num = "left header (row A)", y - ESP_Y0 + 1
    else:
        lab = ROW_B[y - ESP_Y0]
        side, num = "right header (row B)", y - ESP_Y0 + 1
    name = ("GPIO" + lab) if lab.isdigit() else lab
    return "ESP32 %s, %s pin %d" % (name, side, num)


WIRES = []  # (net, kind, pts, from_txt, to_txt, src)


def wire(net, a, b, ft, tt, src, kind="air", pts=None):
    WIRES.append((net, kind, pts or [a, b], ft, tt, src))


# Power trunks and star ground.
wire("3V3", None, None, "3V3 trunk end (1,12)", "3V3 trunk end (%d,12)" % TRUNK_X1,
     "PM 3, SW 1", "trunk", [(1, TRUNK_3V3_Y), (TRUNK_X1, TRUNK_3V3_Y)])
wire("3V3", pa(2), (ESP_A_X, TRUNK_3V3_Y), esp_txt(pa(2)), "3V3 trunk", "PM 3, SW 1")
wire("GND", None, None, "GND trunk end (1,13)", "GND trunk end (%d,13)" % TRUNK_X1, "PM 3 (star ground)", "trunk",
     [(1, TRUNK_GND_Y), (TRUNK_X1, TRUNK_GND_Y)])
wire("GND", None, None, "GND trunk (%d,13)" % GND_DROP_X, "star %s = ESP32 GND row A pin 22" % hole(STAR),
     "PM 3, PM 5", "trunk", [(GND_DROP_X, TRUNK_GND_Y), (GND_DROP_X, STAR[1]), STAR])
for d, (nm, addr, cx, jx, straps, lane) in enumerate(DACS):
    wire("3V3", jp3(d, "VIN"), (jx, TRUNK_3V3_Y), "%s VIN (JP3 pad 1)" % nm, "3V3 trunk", "PM 3")
    wire("GND", jp3(d, "GND"), (jx + 1, TRUNK_GND_Y), "%s GND power side (JP3 pad 2)" % nm, "GND trunk",
         "PM 3, SW 3")
    for k, s in enumerate(straps):
        wire("3V3", cfg(d, s), (cx + 1 + k, TRUNK_3V3_Y), "%s %s strap" % (nm, s), "3V3 trunk (ESP32 3V3)",
             "PM 3 strap table")
# Lane 0: ESP32 -> R -> DAC1 -> DAC0 (daisy chain).
for net, pad, ref in (("MCLK0", "MCK", "R1"), ("BCLK0", "BCK", "R2"), ("WS0", "WSEL", "R3"), ("DOUT0", "DIN", "R4")):
    r = [x for x in RES if x[0] == ref][0]
    wire(net, r[4], jp3(1, pad), "%s far end (ESP32 %s side)" % (ref, net), "DAC1 %s" % pad, "BC, PM 3, SW 1")
    wire(net, jp3(1, pad), jp3(0, pad), "DAC1 %s" % pad, "DAC0 %s" % pad, "BC, PM 3, SW 1")
# Lane 1: ESP32 -> R -> DAC2, and the bridged neighbour hole -> PCM1808.
r5 = [x for x in RES if x[0] == "R5"][0]
wire("DOUT2", r5[4], jp3(2, "DIN"), "R5 far end (GPIO41)", "DAC2 DIN", "BC, PM 3, SW 1")
for net, pad, ref, adc in (("MCLK1", "MCK", "R10", "SCKI"), ("BCLK1", "BCK", "R11", "BCK"), ("WS1", "WSEL", "R12", "LRCK")):
    r = [x for x in RES if x[0] == ref][0]
    wire(net, r[4], jp3(2, pad), "%s far end" % ref, "DAC2 %s" % pad, "BC, PM 3, SW 1")
    q = (r[4][0] + _out(r), r[4][1])
    wire(net, q, ADC_TIE[adc], "%s far end, bridged hole %s" % (ref, hole(q)), "PCM1808 %s" % adc, "BC, SW 1")
wire("ADC_DOUT", gpio_b(40), ADC_TIE["DOUT"], esp_txt(gpio_b(40)), "PCM1808 DOUT (R6 33 ohm optional, at the ADC)",
     "BC, SW 1-2")
# I2C and MUTE (ADR 0035): ESP32 left header -> DAC1 -> DAC0, and DAC1 -> DAC2 across the top.
for net, pin in (("SDA", 15), ("SCL", 16)):
    wire(net, gpio_a(pin), cfg(1, net), esp_txt(gpio_a(pin)), "DAC1 %s" % net, "BC, PM 3")
    wire(net, cfg(1, net), cfg(0, net), "DAC1 %s" % net, "DAC0 %s" % net, "BC, PM 3")
    wire(net, cfg(1, net), cfg(2, net), "DAC1 %s" % net, "DAC2 %s" % net, "BC, PM 3")
wire("MUTE", gpio_a(17), jp3(1, "MUTE"), esp_txt(gpio_a(17)), "DAC1 MUTE (JP3 pad 7)", "BC, PM 6.1")
wire("MUTE", jp3(1, "MUTE"), jp3(0, "MUTE"), "DAC1 MUTE", "DAC0 MUTE", "PM 6.1")
wire("MUTE", jp3(1, "MUTE"), jp3(2, "MUTE"), "DAC1 MUTE", "DAC2 MUTE", "PM 6.1")
r9 = [x for x in RES if x[0] == "R9"][0]
wire("GND", r9[4], STAR_TAP, "R9 far end", "star tap %s, bridged to %s" % (hole(STAR_TAP), hole(STAR)), "PM 6.1")
# ADC power.
wire("3V3", (ADC_TIE["VDD"][0], TRUNK_3V3_Y), ADC_TIE["VDD"], "3V3 trunk", "PCM1808 VDD (3.3 V digital)",
     "SW 1, SW 3")
wire("GND", (ADC_TIE["GND"][0], TRUNK_GND_Y), ADC_TIE["GND"], "GND trunk", "PCM1808 GND (+ MD0, MD1, FMT tied to GND)",
     "SW 1, SW 3")
wire("5V", gpio_a("5Vin"), ADC_TIE["VCC"], esp_txt(gpio_a("5Vin")), "PCM1808 VCC (5 V analog)", "SW 1, SW 3")
# Admin LED return.
wire("LED", LED[2], pb(21), "D1 cathode", esp_txt(pb(21)), "PM 6")


def manhattan(pts):
    return sum(abs(a[0] - b[0]) + abs(a[1] - b[1]) for a, b in zip(pts, pts[1:]))


# ---------------------------------------------------------------------------
# Tiny vector canvas with SVG and PDF back ends (y down, units = points).
# ---------------------------------------------------------------------------
HELV = {32: 278, 33: 278, 34: 355, 35: 556, 36: 556, 37: 889, 38: 667, 39: 191, 40: 333, 41: 333, 42: 389,
        43: 584, 44: 278, 45: 333, 46: 278, 47: 278, 58: 278, 59: 278, 60: 584, 61: 584, 62: 584, 63: 556,
        64: 1015, 65: 667, 66: 667, 67: 722, 68: 722, 69: 667, 70: 611, 71: 778, 72: 722, 73: 278, 74: 500,
        75: 667, 76: 556, 77: 833, 78: 722, 79: 778, 80: 667, 81: 778, 82: 722, 83: 667, 84: 611, 85: 722,
        86: 667, 87: 944, 88: 667, 89: 667, 90: 611, 91: 278, 92: 278, 93: 278, 94: 469, 95: 556, 96: 333,
        97: 556, 98: 556, 99: 500, 100: 556, 101: 556, 102: 278, 103: 556, 104: 556, 105: 222, 106: 222,
        107: 500, 108: 222, 109: 833, 110: 556, 111: 556, 112: 556, 113: 556, 114: 333, 115: 500, 116: 278,
        117: 556, 118: 500, 119: 722, 120: 500, 121: 500, 122: 500, 123: 334, 124: 260, 125: 334, 126: 584}
for _c in range(48, 58):
    HELV[_c] = 556


def text_width(s, size, bold=False, mono=False):
    if mono:
        return 0.6 * size * len(s)
    w = sum(HELV.get(ord(c), 556) for c in s) * size / 1000.0
    return w * (1.07 if bold else 1.0)


class Canvas:
    def __init__(self, w, h):
        self.w, self.h, self.ops = w, h, []

    def line(self, pts, color=(0, 0, 0), width=0.5, dash=None):
        self.ops.append(("line", pts, color, width, dash))

    def curve(self, p0, c1, c2, p3, color, width=0.5, dash=None):
        self.ops.append(("curve", (p0, c1, c2, p3), color, width, dash))

    def rect(self, x, y, w, h, stroke=(0, 0, 0), fill=None, width=0.5, dash=None):
        self.ops.append(("rect", (x, y, w, h), stroke, fill, width, dash))

    def circle(self, cx, cy, r, stroke=None, fill=(0, 0, 0), width=0.4):
        self.ops.append(("circle", (cx, cy, r), stroke, fill, width))

    def text(self, x, y, s, size=8, color=(0, 0, 0), anchor="start", bold=False, mono=False):
        for ch in s:
            if ord(ch) > 126 or (ord(ch) < 32):
                raise ValueError("non-ASCII text: %r" % s)
        self.ops.append(("text", (x, y), s, size, color, anchor, bold, mono))

    def clip(self, x, y, w, h):
        self.ops.append(("clip", (x, y, w, h)))

    def unclip(self):
        self.ops.append(("unclip",))

    # ---- SVG
    def svg(self):
        def col(c):
            return "none" if c is None else "#%02x%02x%02x" % tuple(int(round(v * 255)) for v in c)

        def da(d):
            return "" if not d else ' stroke-dasharray="%s"' % " ".join("%.2f" % v for v in d)
        out = ['<?xml version="1.0" encoding="UTF-8"?>',
               '<svg xmlns="http://www.w3.org/2000/svg" width="%.0f" height="%.0f" viewBox="0 0 %.2f %.2f">'
               % (self.w * 1.5, self.h * 1.5, self.w, self.h),
               '<rect x="0" y="0" width="%.2f" height="%.2f" fill="#ffffff"/>' % (self.w, self.h)]
        nclip = 0
        for op in self.ops:
            k = op[0]
            if k == "line":
                pts = " ".join("%.2f,%.2f" % p for p in op[1])
                out.append('<polyline points="%s" fill="none" stroke="%s" stroke-width="%.2f" '
                           'stroke-linejoin="round" stroke-linecap="round"%s/>' % (pts, col(op[2]), op[3], da(op[4])))
            elif k == "curve":
                p0, c1, c2, p3 = op[1]
                out.append('<path d="M%.2f %.2f C%.2f %.2f %.2f %.2f %.2f %.2f" fill="none" stroke="%s" '
                           'stroke-width="%.2f"%s/>' % (p0 + c1 + c2 + p3 + (col(op[2]), op[3], da(op[4]))))
            elif k == "rect":
                x, y, w, h = op[1]
                out.append('<rect x="%.2f" y="%.2f" width="%.2f" height="%.2f" fill="%s" stroke="%s" '
                           'stroke-width="%.2f"%s/>' % (x, y, w, h, col(op[3]), col(op[2]), op[4], da(op[5])))
            elif k == "circle":
                cx, cy, r = op[1]
                out.append('<circle cx="%.2f" cy="%.2f" r="%.2f" fill="%s" stroke="%s" stroke-width="%.2f"/>'
                           % (cx, cy, r, col(op[3]), col(op[2]), op[4]))
            elif k == "text":
                (x, y), s, size, c, anchor, bold, mono = op[1:]
                s = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
                fam = "Courier, monospace" if mono else "Helvetica, Arial, sans-serif"
                out.append('<text x="%.2f" y="%.2f" font-family="%s" font-size="%.2f" fill="%s" '
                           'text-anchor="%s"%s>%s</text>' % (x, y, fam, size, col(c), anchor,
                                                              ' font-weight="bold"' if bold else "", s))
            elif k == "clip":
                x, y, w, h = op[1]
                nclip += 1
                out.append('<clipPath id="c%d"><rect x="%.2f" y="%.2f" width="%.2f" height="%.2f"/></clipPath>'
                           '<g clip-path="url(#c%d)">' % (nclip, x, y, w, h, nclip))
            elif k == "unclip":
                out.append("</g>")
        out.append("</svg>")
        return "\n".join(out) + "\n"

    # ---- PDF content stream
    def pdf_stream(self):
        H_ = self.h
        o = []

        def rgb(c, stroke):
            return "%.3f %.3f %.3f %s" % (c[0], c[1], c[2], "RG" if stroke else "rg")

        def dash(d):
            return "[%s] 0 d" % (" ".join("%.2f" % v for v in d) if d else "")
        for op in self.ops:
            k = op[0]
            if k == "line":
                pts = op[1]
                o.append("%s %.2f w 1 J 1 j %s" % (rgb(op[2], True), op[3], dash(op[4])))
                o.append("%.2f %.2f m" % (pts[0][0], H_ - pts[0][1]))
                for p in pts[1:]:
                    o.append("%.2f %.2f l" % (p[0], H_ - p[1]))
                o.append("S")
            elif k == "curve":
                p0, c1, c2, p3 = op[1]
                o.append("%s %.2f w %s" % (rgb(op[2], True), op[3], dash(op[4])))
                o.append("%.2f %.2f m %.2f %.2f %.2f %.2f %.2f %.2f c S" % (
                    p0[0], H_ - p0[1], c1[0], H_ - c1[1], c2[0], H_ - c2[1], p3[0], H_ - p3[1]))
            elif k == "rect":
                x, y, w, h = op[1]
                stroke, fill, width, d = op[2], op[3], op[4], op[5]
                o.append("%.2f w %s" % (width, dash(d)))
                if fill is not None:
                    o.append(rgb(fill, False))
                if stroke is not None:
                    o.append(rgb(stroke, True))
                o.append("%.2f %.2f %.2f %.2f re %s" % (x, H_ - y - h, w, h,
                                                       "B" if fill is not None and stroke is not None
                                                       else ("f" if fill is not None else "S")))
            elif k == "circle":
                cx, cy, r = op[1]
                stroke, fill, width = op[2], op[3], op[4]
                kk = 0.5523 * r
                Y = H_ - cy
                path = ("%.2f %.2f m %.2f %.2f %.2f %.2f %.2f %.2f c %.2f %.2f %.2f %.2f %.2f %.2f c "
                        "%.2f %.2f %.2f %.2f %.2f %.2f c %.2f %.2f %.2f %.2f %.2f %.2f c" % (
                            cx + r, Y, cx + r, Y + kk, cx + kk, Y + r, cx, Y + r,
                            cx - kk, Y + r, cx - r, Y + kk, cx - r, Y,
                            cx - r, Y - kk, cx - kk, Y - r, cx, Y - r,
                            cx + kk, Y - r, cx + r, Y - kk, cx + r, Y))
                o.append("%.2f w [] 0 d" % width)
                if fill is not None:
                    o.append(rgb(fill, False))
                if stroke is not None:
                    o.append(rgb(stroke, True))
                o.append(path + (" B" if fill is not None and stroke is not None else (" f" if fill is not None else " S")))
            elif k == "text":
                (x, y), s, size, c, anchor, bold, mono = op[1:]
                tw = text_width(s, size, bold, mono)
                if anchor == "middle":
                    x -= tw / 2
                elif anchor == "end":
                    x -= tw
                font = "F3" if mono else ("F2" if bold else "F1")
                es = s.replace("\\", "\\\\").replace("(", "\\(").replace(")", "\\)")
                o.append("BT /%s %.2f Tf %s %.2f %.2f Td (%s) Tj ET" % (font, size, rgb(c, False), x, H_ - y, es))
            elif k == "clip":
                x, y, w, h = op[1]
                o.append("q %.2f %.2f %.2f %.2f re W n" % (x, H_ - y - h, w, h))
            elif k == "unclip":
                o.append("Q")
        return "\n".join(o).encode("latin-1")


def write_pdf(pages, path):
    objs = []

    def add(b):
        objs.append(b)
        return len(objs)
    fonts = [add(b"<< /Type /Font /Subtype /Type1 /BaseFont /%s /Encoding /WinAnsiEncoding >>" % f)
             for f in (b"Helvetica", b"Helvetica-Bold", b"Courier")]
    pages_id = add(b"")  # placeholder
    kids = []
    for pg in pages:
        data = zlib.compress(pg.pdf_stream(), 9)
        cid = add(b"<< /Length %d /Filter /FlateDecode >>\nstream\n" % len(data) + data + b"\nendstream")
        res = b"<< /Font << /F1 %d 0 R /F2 %d 0 R /F3 %d 0 R >> >>" % tuple(fonts)
        kids.append(add(b"<< /Type /Page /Parent %d 0 R /MediaBox [0 0 %.0f %.0f] /Resources %s /Contents %d 0 R >>"
                        % (pages_id, pg.w, pg.h, res, cid)))
    objs[pages_id - 1] = b"<< /Type /Pages /Kids [%s] /Count %d >>" % (
        b" ".join(b"%d 0 R" % k for k in kids), len(kids))
    info = add(b"<< /Title (xover-esp32 perfboard build guide) /Producer (make_perfboard.py) >>")
    cat = add(b"<< /Type /Catalog /Pages %d 0 R >>" % pages_id)
    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offs = []
    for i, b in enumerate(objs, 1):
        offs.append(len(out))
        out += b"%d 0 obj\n" % i + b + b"\nendobj\n"
    xref = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)
    for off in offs:
        out += b"%010d 00000 n \n" % off
    out += b"trailer\n<< /Size %d /Root %d 0 R /Info %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (
        len(objs) + 1, cat, info, xref)
    with open(path, "wb") as fh:
        fh.write(bytes(out))


# ---------------------------------------------------------------------------
# Board drawing
# ---------------------------------------------------------------------------
GREY = (0.75, 0.75, 0.75)
DARK = (0.25, 0.25, 0.25)
ACC = (0.80, 0.10, 0.10)
CONF = (0.85, 0.40, 0.00)


WIRE_GROUPS = [
    ("power", "power trunks, DAC power taps, straps, ADC power", {"3V3", "GND", "5V", "LED"}),
    ("lane 0", "lane 0: MCLK0, BCLK0, WS0, DOUT0 to DAC1 and DAC0", {"MCLK0", "BCLK0", "WS0", "DOUT0"}),
    ("lane 1", "lane 1: DOUT2, MCLK1, BCLK1, WS1 to DAC2 and the ADC, ADC DOUT", {"DOUT2", "MCLK1", "BCLK1", "WS1", "ADC_DOUT"}),
    ("control", "I2C (SDA, SCL) and MUTE", {"SDA", "SCL", "MUTE"}),
]


def draw_board(cv, ox, oy, p, view, region=None, title=None, nets=None):
    """view: 'placement' | 'wiring' | 'bottom'. region: (x0, y0, x1, y1) holes to show.
    nets: if given, only wires of these nets are drawn (others omitted)."""
    bottom = view == "bottom"
    x0, y0, x1, y1 = region or (0, 0, W - 1, H - 1)

    def X(x):
        xx = (W - 1 - x) if bottom else x
        xa = (W - 1 - x1) if bottom else x0
        return ox + (xx - xa + 0.5) * p

    def Y(y):
        return oy + (y - y0 + 0.5) * p

    def P(pt):
        return (X(pt[0]), Y(pt[1]))
    vw, vh = (x1 - x0 + 1) * p, (y1 - y0 + 1) * p
    if title:
        cv.text(ox, oy - 8, title, 11, bold=True)
    cv.clip(ox - 2, oy - 2, vw + 4, vh + 4)
    cv.rect(min(X(0), X(W - 1)) - 0.5 * p, Y(0) - 0.5 * p,
            W * p, H * p, stroke=(0.4, 0.3, 0.1), fill=(0.97, 0.93, 0.82) if not bottom else (0.93, 0.90, 0.84),
            width=1.0)
    for x in range(W):
        for y in range(H):
            cv.circle(X(x), Y(y), 0.16 * p, stroke=None, fill=GREY if not bottom else (0.80, 0.60, 0.35))
    fs = max(4.0, 0.42 * p)
    # coordinate rulers every 5 holes
    for x in range(0, W, 5):
        if x0 <= x <= x1:
            cv.text(X(x), Y(y0) - 0.15 * p, str(x), fs * 0.8, DARK, "middle")
    for y in range(0, H, 5):
        if y0 <= y <= y1:
            lx = (X(x0) - 0.35 * p) if not bottom else (X(x1) - 0.35 * p)
            cv.text(lx, Y(y) + fs * 0.3, str(y), fs * 0.8, DARK, "end")

    # Module outlines (top side only, dashed on the bottom view as reference)
    dsh = None if not bottom else [2, 2]
    def box(xa, ya, xb, yb, label, color=(0.2, 0.2, 0.6), sub=None, lw=1.0, d=None):
        xs = sorted([X(xa), X(xb)])
        cv.rect(xs[0] - 0.5 * p, Y(ya) - 0.5 * p, xs[1] - xs[0] + p, Y(yb) - Y(ya) + p, stroke=color, fill=None,
                width=lw, dash=d or dsh)
        if label:
            cv.text((xs[0] + xs[1]) / 2, Y(ya) - 0.5 * p + fs * 1.2, label, fs * 1.15, color, "middle", bold=True)
        if sub:
            cv.text((xs[0] + xs[1]) / 2, Y(ya) - 0.5 * p + fs * 2.4, sub, fs * 0.85, color, "middle")

    # ESP32 dev board outline: body extends past the header ends (TO CONFIRM: real size)
    box(ESP_A_X - 1, ESP_Y0 - 3, ESP_B_X + 1, H - 1, "ESP32-S3-WROOM-1-N16R8 dev board", (0.1, 0.35, 0.6),
        "face up; antenna end up; header spacing drawn as 10 holes (TO CONFIRM)", d=[4, 2])
    cv.text((X(ESP_A_X) + X(ESP_B_X)) / 2, Y(H - 1) + 0.35 * p, "USB-C ports overhang this edge (TO CONFIRM end)",
            fs * 0.85, (0.1, 0.35, 0.6), "middle")
    for d, (nm, addr, cx, jx, straps, lane) in enumerate(DACS):
        box(cx - 0.4, 0.4, jx + 0.4, 11.4, "%s  %s" % (nm, addr), (0.15, 0.45, 0.15), lane, d=[4, 2])
    ax0, ay0, ax1, ay1 = ADC_ZONE
    box(ax0, ay0 + 0.6, ax1, ay1, "PCM1808 ADC zone", CONF,
        "footprint and pin order TO CONFIRM", d=[4, 2])
    cv.text(X(ax1), Y(ay0 + 4), "AUX line in (analog) ->", fs * 0.9, CONF,
            "end" if not bottom else "start")
    cv.text(X(ax0 + 1), Y(ay0 + 6), "MD0, MD1, FMT -> GND on the module [SW 3]",
            fs * 0.8, CONF, "start" if not bottom else "end")
    cv.text(X(ax0 + 1), Y(ay0 + 7), "set before power-on; check module pull-ups",
            fs * 0.8, CONF, "start" if not bottom else "end")

    # Header strips (female sockets)
    def strip(pts, label_side, labels, pin1=True, color=(0.15, 0.15, 0.15)):
        xs = [X(q[0]) for q in pts]
        ys = [Y(q[1]) for q in pts]
        cv.rect(min(xs) - 0.42 * p, min(ys) - 0.42 * p, max(xs) - min(xs) + 0.84 * p, max(ys) - min(ys) + 0.84 * p,
                stroke=color, fill=(0.2, 0.2, 0.2) if not bottom else None, width=0.6)
        for i, q in enumerate(pts):
            if i == 0 and pin1:
                cv.rect(X(q[0]) - 0.3 * p, Y(q[1]) - 0.3 * p, 0.6 * p, 0.6 * p, stroke=ACC,
                        fill=(0.9, 0.75, 0.2) if not bottom else (0.75, 0.75, 0.78), width=1.0)
            else:
                cv.circle(X(q[0]), Y(q[1]), 0.27 * p, stroke=(0.4, 0.4, 0.4) if bottom else None,
                          fill=(0.9, 0.75, 0.2) if not bottom else (0.75, 0.75, 0.78))
            if labels:
                lab = labels[i]
                side = label_side if not bottom else -label_side
                cv.text(X(q[0]) + side * 0.5 * p, Y(q[1]) + fs * 0.35, lab, fs, (0.1, 0.1, 0.1),
                        "start" if side > 0 else "end", bold=lab in ("3V3", "5Vin", "GND", "VIN"))

    def lab_a(s):
        return s if not s.isdigit() else "IO" + s
    strip([pa(i) for i in range(1, 23)], +1, [lab_a(s) for s in ROW_A])
    strip([pb(i) for i in range(1, 23)], -1, [lab_a(s) for s in ROW_B])
    for d, (nm, addr, cx, jx, straps, lane) in enumerate(DACS):
        strip([jp3(d, n) for n in JP3], -1, ["%d %s" % (i + 1, n) for i, n in enumerate(JP3)])
        strip([cfg(d, n) for n in CFG], +1, [n + ("*" if n in straps else "") for n in CFG], color=CONF)

    # Parts (top side bodies; leads shown on both)
    for ref, val, net, a, b, note in RES:
        (xa, ya), (xb, yb) = P(a), P(b)
        if not bottom:
            cv.line([(xa, ya), (xb, yb)], (0.4, 0.4, 0.4), 0.8)
            lo, hi = sorted([xa, xb])
            cv.rect(lo + 0.8 * p, ya - 0.3 * p, hi - lo - 1.6 * p, 0.6 * p, stroke=(0.3, 0.2, 0.1),
                    fill=(0.95, 0.85, 0.65) if val.startswith("33") else (0.75, 0.85, 0.95), width=0.6)
            cv.text((xa + xb) / 2, ya + fs * 0.3, "%s %s" % (ref, val.replace(" ohm", "R")), fs * 0.75,
                    (0.1, 0.1, 0.1), "middle")
        for q in (a, b):
            cv.circle(X(q[0]), Y(q[1]), 0.24 * p, stroke=(0.3, 0.3, 0.3), fill=(0.75, 0.75, 0.78), width=0.4)
        if bottom:
            cv.text((xa + xb) / 2, ya - 0.32 * p, ref, fs * 0.75, DARK, "middle")
    nm_, an, ca = LED
    for q, lab in ((an, "A+"), (ca, "K-")):
        cv.circle(X(q[0]), Y(q[1]), 0.26 * p, stroke=(0.6, 0.0, 0.0), fill=(1.0, 0.6, 0.6), width=0.6)
        cv.text(X(q[0]), Y(q[1]) + 0.85 * p, lab, fs * 0.8, (0.6, 0, 0), "middle")
    cv.text((X(an[0]) + X(ca[0])) / 2, Y(an[1]) - 0.5 * p, "D1 admin LED", fs * 0.85, (0.6, 0, 0), "middle")

    # Bridges (bottom-side solder bridges; shown dotted on the top views)
    for a, b in BRIDGES:
        cv.line([P(a), P(b)], (0.45, 0.45, 0.5) if bottom else (0.55, 0.55, 0.6), 0.45 * p if bottom else 1.2,
                None if bottom else [1.5, 1.5])


    if view in ("wiring", "bottom"):
        bow = 1
        for n, (net, kind, pts, ft, tt, src) in enumerate(WIRES, 1):
            if nets is not None and net not in nets:
                continue
            cname, c = NET_COLOUR[net]
            dsh2 = [3, 1.5] if net in LANE1 else None
            sp = [P(q) for q in pts]
            if kind == "trunk":
                cv.line(sp, c, 0.28 * p)
                mx, my = sp[0][0] * 0.5 + sp[1][0] * 0.5, sp[0][1] * 0.5 + sp[1][1] * 0.5
            else:
                (xa, ya), (xb, yb) = sp
                dx, dy = xb - xa, yb - ya
                L = math.hypot(dx, dy) or 1.0
                off = min(0.18 * L, 2.2 * p) * bow
                bow = -bow
                nx, ny = -dy / L * off, dx / L * off
                c1 = (xa + dx * 0.25 + nx, ya + dy * 0.25 + ny)
                c2 = (xa + dx * 0.75 + nx, ya + dy * 0.75 + ny)
                cv.curve((xa, ya), c1, c2, (xb, yb), c, 0.14 * p, dsh2)
                mx, my = xa + dx * 0.5 + nx * 0.75, ya + dy * 0.5 + ny * 0.75
                for q in sp:
                    cv.circle(q[0], q[1], 0.12 * p, None, c)
            cv.circle(mx, my, 0.36 * p, stroke=c, fill=(1, 1, 1), width=0.6)
            cv.text(mx, my + fs * 0.3, str(n), fs * 0.75, (0, 0, 0), "middle", bold=True)
    cv.unclip()
    # legend strip under the board
    ly = oy + vh + 10
    if view == "placement":
        items = ["square pad = pin 1", "* = strap pad tied to 3V3", "orange row = DAC config row (order TO CONFIRM)",
                 "dotted grey = solder bridge on the bottom", "R xx = resistor on top, lying flat"]
    elif view == "wiring":
        items = ["numbered circle = wire # in the wiring table", "dashed = lane 1 (I2S1) net",
                 "thick line = power trunk", "all wires run on the solder side"]
    else:
        items = ["MIRRORED: this is the solder side, board flipped left-right", "grey bars = solder bridges",
                 "numbered circle = wire # in the wiring table", "labels are the socket pin seen from below"]
    xx = ox
    for it in items:
        cv.text(xx, ly, it, 7, DARK)
        xx += text_width(it, 7) + 16
    return vw, vh



# ---------------------------------------------------------------------------
# Circuit diagram (net-label style: no connection line crosses another)
# ---------------------------------------------------------------------------
def net_flag(cv, x, y, net, side):
    """Net label at the end of a pin stub. side=+1 flag to the right of x, -1 to the left."""
    c = NET_COLOUR.get(net, ("", (0.3, 0.3, 0.3)))[1]
    w = text_width(net, 7, True) + 10
    x0 = x if side > 0 else x - w
    cv.rect(x0, y - 5, w, 10, stroke=c, fill=(1, 1, 1), width=0.9)
    cv.text(x0 + w / 2, y + 2.5, net, 7, c, "middle", bold=True)
    return x0 + w if side > 0 else x0


def resistor_h(cv, x0, x1, y, ref, val):
    cv.line([(x0, y), (x0 + 8, y)], (0, 0, 0), 0.8)
    cv.rect(x0 + 8, y - 3.5, x1 - x0 - 16, 7, stroke=(0, 0, 0), fill=(1, 1, 1), width=0.8)
    cv.line([(x1 - 8, y), (x1, y)], (0, 0, 0), 0.8)
    cv.text((x0 + x1) / 2, y - 5.5, "%s %s" % (ref, val), 6, DARK, "middle")


def module_box(cv, x, y, w, title, sub, left, right, pitch=13.0):
    """left/right: lists of (pin label, net or None, resistor or None). Returns height."""
    n = max(len(left), len(right))
    h = (n + 1) * pitch
    cv.rect(x, y, w, h, stroke=(0.1, 0.2, 0.45), fill=(0.95, 0.96, 1.0), width=1.2)
    cv.text(x + w / 2, y - 12, title, 9, (0.1, 0.2, 0.45), "middle", bold=True)
    if sub:
        cv.text(x + w / 2, y - 3, sub, 6.5, DARK, "middle")
    for side, pins in ((-1, left), (+1, right)):
        for i, (lab, net, res) in enumerate(pins):
            py = y + (i + 1) * pitch
            bx = x if side < 0 else x + w
            cv.text(bx - side * 3, py + 2.5, lab, 7, (0, 0, 0), "end" if side > 0 else "start")
            if net is None:
                cv.line([(bx, py), (bx + side * 10, py)], (0.6, 0.6, 0.6), 0.6)
                cv.text(bx + side * 12, py + 2.5, "open", 6, (0.5, 0.5, 0.5), "start" if side > 0 else "end")
                continue
            end = bx + side * 18
            cv.line([(bx, py), (end, py)], (0, 0, 0), 0.8)
            if res:
                r0, r1 = sorted([end, end + side * 46])
                resistor_h(cv, r0, r1, py, res[0], res[1])
                end = end + side * 46
            cv.circle(end, py, 1.3, None, (0, 0, 0))
            net_flag(cv, end, py, net, side)
    return h


def draw_schematic(cv):
    P_ = 15.0
    cv.text(MARG, MARG + 4, "Circuit diagram of the dotted board (net-label style)", 13, (0.1, 0.2, 0.45), bold=True)
    cv.text(MARG, MARG + 17, "Pins that carry the SAME coloured label are wired together, so no connection line crosses another. "
            "Resistors sit where they are drawn: R1-R5 and R10-R12 at the ESP32 pin (columns 22-26 and 38-42).", 7.5, DARK)
    cv.text(MARG, MARG + 27, "Sources: firmware/main/board_config.h, docs/hw-pinmap.md sections 3 and 6, "
            "docs/hardware/shield-wiring.md section 1. Status: PROPOSED, UNVERIFIED.", 7.5, DARK)
    r = {x[2]: (x[0], x[1].replace(" ohm", "R")) for x in RES}
    esp_left = [("3V3 (A2)", "3V3", None), ("5Vin (A21)", "5V", None), ("GND (A22, star)", "GND", None)]
    esp_right = [("IO4 (A4)", "MCLK0", r["MCLK0"]), ("IO5 (A5)", "BCLK0", r["BCLK0"]), ("IO6 (A6)", "WS0", r["WS0"]),
                 ("IO7 (A7)", "DOUT0", r["DOUT0"]), ("IO15 (A8)", "SDA", None), ("IO16 (A9)", "SCL", None),
                 ("IO17 (A10)", "MUTE", None),
                 ("IO1 (B4)", "MCLK1", r["MCLK1"]), ("IO2 (B5)", "BCLK1", r["BCLK1"]), ("IO42 (B6)", "WS1", r["WS1"]),
                 ("IO41 (B7)", "DOUT2", r["DOUT2"]), ("IO40 (B8)", "ADC_DOUT", None), ("IO21 (B18)", "LED_A", None)]
    Y0 = 100
    module_box(cv, 80, Y0, 130, "ESP32-S3 dev board", "A = left header, B = right header (pin number)",
               esp_left, esp_right, P_)
    cv.text(145, Y0 + 14 * P_ + 12, "IO0 = BOOT key on the board (admin button), not wired", 6.5, DARK, "middle")
    cv.text(145, Y0 + 14 * P_ + 21, "USB-C (CH343 UART) = the only power entry", 6.5, DARK, "middle")

    xs = [420, 560, 700]
    for d, (nm, addr, cx, jx, straps, lane) in enumerate(DACS):
        lanes0 = d < 2
        left = [("VIN", "3V3", None), ("GND", "GND", None),
                ("MCK", "MCLK0" if lanes0 else "MCLK1", None), ("BCK", "BCLK0" if lanes0 else "BCLK1", None),
                ("WSEL", "WS0" if lanes0 else "WS1", None), ("DIN", "DOUT0" if lanes0 else "DOUT2", None),
                ("MUTE", "MUTE", None), ("SDA", "SDA", None), ("SCL", "SCL", None),
                ("MOD1", None, None), ("MOD2", "3V3", None),
                ("A1", "3V3" if "A1" in straps else None, None), ("A2", "3V3" if "A2" in straps else None, None)]
        bw = 62
        module_box(cv, xs[d], Y0, bw, "%s %s" % (nm, addr), lane, left, [], P_)
        for i, lab in enumerate(("Lout", "AGND", "Rout")):
            py = Y0 + (i + 1) * P_
            cv.text(xs[d] + bw - 3, py + 2.5, lab, 7, (0, 0, 0), "end")
            cv.line([(xs[d] + bw, py), (xs[d] + bw + 6, py)], (0, 0, 0), 0.8)
        cv.text(xs[d] + bw / 2, Y0 + 14 * P_ + 26, "Lout AGND Rout + jack: line out,", 6, (0.6, 0, 0), "middle")
        cv.text(xs[d] + bw / 2, Y0 + 14 * P_ + 34, "scope or line-in only (not wired)", 6, (0.6, 0, 0), "middle")
        cv.text(xs[d] + bw / 2, Y0 + 14 * P_ + 10, "FMT AGN ATT0 FILT DEEM: open", 6, DARK, "middle")
        cv.text(xs[d] + bw / 2, Y0 + 14 * P_ + 18, "CLK Dir Sel jumper: open", 6, DARK, "middle")

    adc_left = [("VDD", "3V3", None), ("VCC", "5V", None), ("GND", "GND", None), ("SCKI", "MCLK1", None),
                ("BCK", "BCLK1", None), ("LRCK", "WS1", None), ("DOUT", "ADC_DOUT", ("R6", "33R opt")),
                ("MD0", "GND", None), ("MD1", "GND", None), ("FMT", "GND", None)]
    AY = 375
    module_box(cv, 420, AY, 62, "PCM1808 ADC module", "slave of lane 1; pin order TO CONFIRM", adc_left, [], 14.0)
    cv.text(487, AY + 14 + 2.5, "<- AUX L/R in (analog)", 6.5, DARK)
    cv.text(487, AY + 8 * 14 + 2.5, "MD0, MD1, FMT low = slave, I2S [SW 3];", 6, DARK)
    cv.text(487, AY + 9 * 14 + 2.5, "set before power-on", 6, DARK)

    y = 395
    cv.text(80, y - 18, "Shield parts", 9, (0.1, 0.2, 0.45), bold=True)
    x = net_flag(cv, 80, y, "MUTE", +1)
    cv.line([(x, y), (x + 10, y)], (0, 0, 0), 0.8)
    resistor_h(cv, x + 10, x + 56, y, "R9", "470R")
    cv.line([(x + 56, y), (x + 66, y)], (0, 0, 0), 0.8)
    net_flag(cv, x + 66, y, "GND", +1)
    cv.text(80, y + 14, "exactly one; holds all DACs muted at boot (AGENTS S2) [PM 6.1]", 6.5, DARK)
    y = 435
    x = net_flag(cv, 80, y, "LED_A", +1)
    cv.line([(x, y), (x + 10, y)], (0, 0, 0), 0.8)
    resistor_h(cv, x + 10, x + 56, y, "R13", "470R")
    lx = x + 66
    cv.line([(x + 56, y), (lx, y)], (0, 0, 0), 0.8)
    cv.line([(lx, y - 5), (lx, y + 5), (lx + 9, y), (lx, y - 5)], (0.6, 0, 0), 0.9)
    cv.line([(lx + 9, y - 5), (lx + 9, y + 5)], (0.6, 0, 0), 0.9)
    cv.text(lx + 4, y - 8, "D1", 6, (0.6, 0, 0), "middle")
    cv.line([(lx + 9, y), (lx + 19, y)], (0, 0, 0), 0.8)
    net_flag(cv, lx + 19, y, "GND", +1)
    cv.text(80, y + 14, "admin LED on GPIO21; anode toward R13 [PM 6]", 6.5, DARK)
    y = 475
    x = net_flag(cv, 80, y, "3V3", +1)
    cv.text(x + 6, y + 2.5, "optional 10 uF + 100 nF to GND at the trunk entry [SW 2]", 6.5, DARK)

    nx, ny = 80, 515
    cv.text(nx, ny - 12, "Net index", 9, (0.1, 0.2, 0.45), bold=True)
    idx = [("MCLK0 BCLK0 WS0 DOUT0", "IO4-7 -> R1-R4 -> DAC0 + DAC1 (lane 0, TDM)"),
           ("MCLK1 BCLK1 WS1", "IO1, 2, 42 -> R10-R12 -> DAC2 + PCM1808 (lane 1)"),
           ("DOUT2", "IO41 -> R5 -> DAC2 DIN only"),
           ("ADC_DOUT", "PCM1808 DOUT -> (R6) -> IO40"),
           ("SDA SCL", "IO15, IO16 -> all three DACs; pull-ups are on the DAC boards"),
           ("MUTE", "IO17 -> all three DAC MUTE pads; R9 to GND"),
           ("3V3 / 5V / GND", "ESP32 3V3 pin, 5Vin pin, GND star (left header pin 22)")]
    for i, (a_, b_) in enumerate(idx):
        cv.text(nx, ny + i * 10, a_, 6.8, (0, 0, 0), bold=True)
        cv.text(nx + 110, ny + i * 10, b_, 6.8, DARK)


# ---------------------------------------------------------------------------
# Wired circuit diagram: every signal is a drawn line and no two lines cross.
# Three modules that all share the same nets cannot be wired without crossings
# (that graph contains K3,3), so chains are drawn pad to pad as they are built:
# a pin with a line on both sides of a module is one pad, one wire in, one out.
# Power uses symbols, not lines. check_wired() proves the "no crossing" claim.
# ---------------------------------------------------------------------------
WD_PITCH, WD_ROW0 = 14.0, 220.0


def wd_row(k):
    return WD_ROW0 + WD_PITCH * k


# (row, pin) of each module; DAC0 and DAC1 share one order, DAC2 puts I2C and MUTE on top.
WD_DAC01 = [(-2, "VIN"), (-1, "GND"), (0, "MCK"), (1, "BCK"), (2, "WSEL"), (3, "DIN"), (4, "SDA"),
            (5, "SCL"), (6, "MUTE"), (7, "MOD1"), (8, "MOD2"), (9, "A1"), (10, "A2")]
WD_DAC2 = [(-5, "VIN"), (-4, "GND"), (-3, "SDA"), (-2, "SCL"), (-1, "MUTE"), (0, "MCK"), (1, "BCK"),
           (2, "WSEL"), (3, "DIN"), (4, "MOD1"), (5, "MOD2"), (6, "A1"), (7, "A2")]
WD_ADC = [(10, "VDD"), (11, "VCC"), (12, "GND"), (13, "LRCK"), (14, "BCK"), (15, "SCKI"), (16, "DOUT"),
          (17, "MD0"), (18, "MD1"), (19, "FMT")]
WD_ESP_L = [(-2, "3V3 (A2)"), (0, "IO4 (A4)"), (1, "IO5 (A5)"), (2, "IO6 (A6)"), (3, "IO7 (A7)"),
            (4, "IO15 (A8)"), (5, "IO16 (A9)"), (6, "IO17 (A10)"), (8, "5Vin (A21)"), (9, "GND (A22)")]
WD_ESP_R = [(-2, "GND (B1)"), (0, "IO1 (B4)"), (1, "IO2 (B5)"), (2, "IO42 (B6)"), (3, "IO41 (B7)"),
            (4, "IO40 (B8)"), (5, "IO21 (B18)"), (9, "GND (B21)")]
WD_BOX = {  # name: (x0, x1, rows, title, sub)
    "DAC0": (80.0, 136.0, WD_DAC01, "DAC0 0x4C", "lane 0, slots 0-1"),
    "DAC1": (196.0, 252.0, WD_DAC01, "DAC1 0x4D", "lane 0, slots 2-3"),
    "ESP": (340.0, 460.0, WD_ESP_L + WD_ESP_R, "ESP32-S3 dev board", "I2S0 and I2S1 both master"),
    "DAC2": (620.0, 676.0, WD_DAC2, "DAC2 0x4E", "lane 1, plain I2S"),
    "ADC": (620.0, 676.0, WD_ADC, "PCM1808 ADC", "clock slave of I2S1"),
}
WD_TOP = {"SDA": (60.0, 112.0, 724.0), "SCL": (50.0, 102.0, 736.0), "MUTE": (40.0, 92.0, 748.0)}
WD_L1 = {"WS1": (2, 690.0, 13), "BCLK1": (1, 700.0, 14), "MCLK1": (0, 710.0, 15)}
WD_ADC_X = 560.0  # ADC DOUT runs down here, right of the LED parts
WD_R9_X = 68.0


def wd_box_rect(name):
    x0, x1, rows = WD_BOX[name][:3]
    ks = [k for k, _ in rows]
    return x0, wd_row(min(ks)) - 10.0, x1, wd_row(max(ks)) + 10.0


def wd_wires():
    """(net, polyline) for every signal line of the wired diagram."""
    w = []
    d0, d1, esp, d2 = WD_BOX["DAC0"], WD_BOX["DAC1"], WD_BOX["ESP"], WD_BOX["DAC2"]
    lane0 = ("MCLK0", "BCLK0", "WS0", "DOUT0", "SDA", "SCL", "MUTE")
    for k, net in enumerate(lane0):
        y = wd_row(k)
        w.append((net, [(esp[0], y), (d1[1], y)]))   # ESP32 left header -> DAC1
        w.append((net, [(d1[0], y), (d0[1], y)]))    # DAC1 -> DAC0
    for net, (xv, ytop, xr) in WD_TOP.items():    # DAC0 -> around the top -> DAC2
        y0 = wd_row(lane0.index(net))
        y2 = wd_row([k for k, n in WD_DAC2 if n == net][0])
        w.append((net, [(d0[0], y0), (xv, y0), (xv, ytop), (xr, ytop), (xr, y2), (d2[1], y2)]))
    w.append(("MUTE", [(WD_R9_X, wd_row(6)), (WD_R9_X, wd_row(9))]))  # R9 to GND
    for k, net in enumerate(("MCLK1", "BCLK1", "WS1", "DOUT2")):
        w.append((net, [(esp[1], wd_row(k)), (d2[0], wd_row(k))]))
    for net, (k, xv, ka) in WD_L1.items():        # DAC2 -> PCM1808
        w.append((net, [(d2[1], wd_row(k)), (xv, wd_row(k)), (xv, wd_row(ka)), (d2[1], wd_row(ka))]))
    w.append(("ADC_DOUT", [(esp[1], wd_row(4)), (WD_ADC_X, wd_row(4)), (WD_ADC_X, wd_row(16)),
                           (WD_BOX["ADC"][0], wd_row(16))]))
    w.append(("LED", [(esp[1], wd_row(5)), (535.0, wd_row(5))]))
    return w


def wd_symbols():
    """(kind, x, y, dx, dy, label) power symbols and open pads; dx, dy = stub direction."""
    s = []
    d0, d1, esp, d2, adc = (WD_BOX[n] for n in ("DAC0", "DAC1", "ESP", "DAC2", "ADC"))
    for box, side, straps in ((d0, 1, ["MOD2"]), (d1, 1, ["MOD2", "A1"])):
        x = box[1]
        for k, pin in WD_DAC01:
            if pin == "VIN" or pin in straps:
                s.append(("3V3", x, wd_row(k), side, 0, "3V3"))
            elif pin == "GND":
                s.append(("GND", x, wd_row(k), side, 0, ""))
            elif pin in ("MOD1", "A1", "A2"):
                s.append(("open", x, wd_row(k), side, 0, "open"))
    for k, pin in WD_DAC2:
        if pin in ("VIN", "MOD2", "A2"):
            s.append(("3V3", d2[0], wd_row(k), -1, 0, "3V3"))
        elif pin == "GND":
            s.append(("GND", d2[0], wd_row(k), -1, 0, ""))
        elif pin in ("MOD1", "A1"):
            s.append(("open", d2[0], wd_row(k), -1, 0, "open"))
    for k, pin in WD_ADC:
        if pin == "VDD":
            s.append(("3V3", adc[0], wd_row(k), -1, 0, "3V3"))
        elif pin == "VCC":
            s.append(("5V", adc[0], wd_row(k), -1, 0, "5V"))
        elif pin in ("GND", "MD0", "MD1", "FMT"):
            s.append(("GND", adc[0], wd_row(k), -1, 0, ""))
    s.append(("3V3", esp[0], wd_row(-2), -1, 0, "3V3"))
    s.append(("5V", esp[0], wd_row(8), -1, 0, "5V"))
    s.append(("GND", esp[0], wd_row(9), -1, 0, ""))
    s.append(("GND", esp[1], wd_row(-2), 1, 0, ""))
    s.append(("GND", esp[1], wd_row(9), 1, 0, ""))
    s.append(("GND", 535.0, wd_row(5), 1, 0, ""))           # D1 cathode
    s.append(("GND", WD_R9_X, wd_row(9), 0, 1, ""))         # R9 bottom
    return s


WD_STUB = 10.0


def check_wired():
    """No two lines of different nets touch, and no line runs through a module box."""
    segs, ends = [], {}
    for net, pts in wd_wires():
        ends[pts[0]], ends[pts[-1]] = net, net
        for a, b in zip(pts, pts[1:]):
            if a[0] != b[0] and a[1] != b[1]:
                raise SystemExit("wired diagram: %s segment %s-%s is not straight" % (net, a, b))
            segs.append((net, a, b))
    for i, (kind, x, y, dx, dy, lab) in enumerate(wd_symbols()):
        if kind != "open":
            owner = ends.get((x, y), "sym%d" % i)  # a symbol on a wire end belongs to that wire
            segs.append((owner, (x, y), (x + dx * (WD_STUB + 6), y + dy * (WD_STUB + 6))))

    def span(a, b):
        return min(a[0], b[0]), min(a[1], b[1]), max(a[0], b[0]), max(a[1], b[1])
    for i in range(len(segs)):
        for j in range(i + 1, len(segs)):
            if segs[i][0] == segs[j][0]:
                continue
            ax0, ay0, ax1, ay1 = span(segs[i][1], segs[i][2])
            bx0, by0, bx1, by1 = span(segs[j][1], segs[j][2])
            if ax0 <= bx1 and bx0 <= ax1 and ay0 <= by1 and by0 <= ay1:
                raise SystemExit("wired diagram: %s and %s cross or touch" % (segs[i][0], segs[j][0]))
    for name in WD_BOX:
        rx0, ry0, rx1, ry1 = wd_box_rect(name)
        for net, a, b in segs:
            x0, y0, x1, y1 = span(a, b)
            if x0 < rx1 and rx0 < x1 and y0 < ry1 and ry0 < y1:
                raise SystemExit("wired diagram: %s runs through %s" % (net, name))
    return len(segs)


def wd_res_h(cv, xc, y, ref, val):
    cv.rect(xc - 13, y - 3.5, 26, 7, stroke=(0, 0, 0), fill=(1, 1, 1), width=0.8)
    cv.text(xc, y - 5.5, "%s %s" % (ref, val), 5.5, DARK, "middle")


def draw_wired(cv):
    cv.text(MARG, MARG + 4, "Circuit diagram with wires (no line crosses another)", 13, (0.1, 0.2, 0.45), bold=True)
    cv.text(MARG, MARG + 17, "Every signal is a drawn line; make_perfboard.py checks that no two lines cross or touch. "
            "Power uses symbols. A pin with a line on both sides of a module is one pad (wire in, wire out).", 7.5, DARK)
    cv.text(MARG, MARG + 27, "Sources: firmware/main/board_config.h (ADR 0035 pins), docs/hw-pinmap.md, "
            "docs/hardware/shield-wiring.md. Status: PROPOSED, UNVERIFIED.", 7.5, DARK)
    blue = (0.1, 0.2, 0.45)
    for name, (x0, x1, rows, title, sub) in WD_BOX.items():
        rx0, ry0, rx1, ry1 = wd_box_rect(name)
        cv.rect(rx0, ry0, rx1 - rx0, ry1 - ry0, stroke=blue, fill=(0.95, 0.96, 1.0), width=1.2)
        cv.text((rx0 + rx1) / 2, ry0 - 11, title, 8.5, blue, "middle", bold=True)
        cv.text((rx0 + rx1) / 2, ry0 - 3, sub, 5.8, DARK, "middle")
        if name == "ESP":
            for k, lab in WD_ESP_L:
                cv.text(rx0 + 4, wd_row(k) + 2.3, lab, 6.5, (0, 0, 0))
            for k, lab in WD_ESP_R:
                cv.text(rx1 - 4, wd_row(k) + 2.3, lab, 6.5, (0, 0, 0), "end")
        else:
            for k, lab in rows:
                cv.text((rx0 + rx1) / 2, wd_row(k) + 2.3, lab, 6.5, (0, 0, 0), "middle")
    for net, pts in wd_wires():
        c = NET_COLOUR[net][1]
        cv.line(pts, c, 1.0, [3, 1.5] if net in LANE1 else None)
        for q in (pts[0], pts[-1]):
            cv.circle(q[0], q[1], 1.5, None, c)
    for kind, x, y, dx, dy, lab in wd_symbols():
        if kind == "open":
            cv.text(x + dx * 4, y + 2.3, lab, 5.5, (0.5, 0.5, 0.5), "start" if dx > 0 else "end")
            continue
        c = NET_COLOUR["GND" if kind == "GND" else kind][1]
        ex, ey = x + dx * WD_STUB, y + dy * WD_STUB
        cv.line([(x, y), (ex, ey)], c, 0.9)
        px, py = -dy, dx  # bar direction, perpendicular to the stub
        if kind == "GND":
            for n, half in enumerate((4.5, 3.0, 1.5)):
                bx, by = ex + dx * 2.2 * n, ey + dy * 2.2 * n
                cv.line([(bx - px * half, by - py * half), (bx + px * half, by + py * half)], c, 0.9)
        else:
            cv.line([(ex - px * 4, ey - py * 4), (ex + px * 4, ey + py * 4)], c, 1.2)
            cv.text(ex + dx * 3, ey + 2.3, lab, 6, c, "start" if dx > 0 else "end", bold=True)
    for k, ref in enumerate(("R1", "R2", "R3", "R4")):
        wd_res_h(cv, 296.0, wd_row(k), ref, "33R")
    for k, ref in enumerate(("R10", "R11", "R12", "R5")):
        wd_res_h(cv, 500.0, wd_row(k), ref, "33R")
    wd_res_h(cv, 488.0, wd_row(5), "R13", "470R")
    wd_res_h(cv, 590.0, wd_row(16), "R6", "33R opt")
    y9 = (wd_row(6) + wd_row(9)) / 2
    cv.rect(WD_R9_X - 3.5, y9 - 11, 7, 22, stroke=(0, 0, 0), fill=(1, 1, 1), width=0.8)
    cv.text(WD_R9_X - 6, y9 + 2, "R9 470R", 5.5, DARK, "end")
    cv.circle(WD_R9_X, wd_row(6), 1.8, None, NET_COLOUR["MUTE"][1])
    ly, lx = wd_row(5), 515.0  # D1, anode toward R13
    red = (0.6, 0, 0)
    cv.line([(lx - 5, ly - 5), (lx - 5, ly + 5), (lx + 4, ly), (lx - 5, ly - 5)], red, 0.9)
    cv.line([(lx + 4, ly - 5), (lx + 4, ly + 5)], red, 0.9)
    cv.text(lx, ly - 7, "D1", 5.5, red, "middle")
    adc = wd_box_rect("ADC")
    cv.text(adc[2] + 4, wd_row(18) + 2.3, "<- AUX L/R in", 6, DARK)
    notes = [
        "I2S0 (lane 0, TDM, 4 slots) and I2S1 (lane 1, plain I2S) are both clock masters (ADR 0018). The DACs and the",
        "PCM1808 are clock slaves; the PCM1808 data comes back into I2S1 RX on IO40.",
        "On the board the SDA, SCL and MUTE run to DAC2 starts at DAC1 (wiring table); it is the same net as drawn here.",
        "R9 holds MUTE low at boot (AGENTS S2); on the board it sits at the ESP32 pin. R6 is optional, at the ADC.",
        "Power: 3V3 = ESP32 3V3 pin, 5V = ESP32 5Vin pin (PCM1808 VCC only), GND = star at left header pin 22.",
        "DAC Lout, AGND, Rout and jacks: line out to a scope or line-in only (not wired here).",
    ]
    for i, n in enumerate(notes):
        cv.text(40, 425 + i * 11, n, 6.8, DARK)
    cv.text(40, 425 + len(notes) * 11 + 4, "dashed = lane 1 (I2S1) net", 6.8, DARK)


# ---------------------------------------------------------------------------
# Tables shared by README.md and the PDF
# ---------------------------------------------------------------------------
def wiring_rows():
    rows = []
    for n, (net, kind, pts, ft, tt, src) in enumerate(WIRES, 1):
        L = manhattan(pts) * PITCH_MM
        rows.append([str(n), net, ft, hole(pts[0]), tt, hole(pts[-1]), NET_COLOUR[net][0],
                     "%.0f" % (L / 10.0 + 0.5) if L else "-", src])
    return rows


WIRING_HDR = ["#", "Net", "From", "Hole", "To", "Hole", "Wire colour", "~cm", "Source"]


def placement_rows():
    rows = [["ESP32 dev board, left header (row A)", "22", "%s to %s" % (hole(pa(1)), hole(pa(22))),
             "pin 1 = 3V3 at %s; GND (pin 22) at %s, USB end" % (hole(pa(1)), hole(pa(22))), "PM 1, HA 1"],
            ["ESP32 dev board, right header (row B)", "22", "%s to %s" % (hole(pb(1)), hole(pb(22))),
             "pin 1 = GND at %s; spacing to row A TO CONFIRM (drawn 10)" % hole(pb(1)), "PM 1, HA 1"]]
    for d, (nm, addr, cx, jx, straps, lane) in enumerate(DACS):
        rows.append(["%s (%s) JP3 row" % (nm, addr), "10", "%s to %s" % (hole(jp3(d, "Rout")), hole(jp3(d, "VIN"))),
                     "pad 1 VIN at %s (bottom), pad 10 Rout at top edge" % hole(jp3(d, "VIN")), "AD 2.1, AD 6.1"])
        rows.append(["%s config row" % nm, "11", "%s to %s" % (hole(cfg(d, "DEEM")), hole(cfg(d, "MOD1"))),
                     "order and spacing TO CONFIRM; straps %s to 3V3" % ", ".join(straps), "AD 2.2, PM 3"])
    rows.append(["PCM1808 ADC module", "TO CONFIRM", "zone (%d,%d)-(%d,%d)" % ADC_ZONE,
                 "analog input toward the right edge; tie points on the zone top edge", "SW 1, SW 3"])
    return rows


PLACEMENT_HDR = ["Socket", "Pins", "Holes (x,y)", "Pin 1 / orientation", "Source"]


def parts_rows():
    rows = []
    for ref, val, net, a, b, note in RES:
        rows.append([ref, val, net, "%s - %s" % (hole(a), hole(b)), note])
    rows.append(["D1", "LED", "admin LED (GPIO21)", "A %s, K %s" % (hole(LED[1]), hole(LED[2])), "anode (long lead) toward R13 [PM 6]"])
    for a, b in BRIDGES:
        rows.append(["bridge", "solder", "", "%s - %s" % (hole(a), hole(b)), "bottom side, adjacent pads"])
    return rows


PARTS_HDR = ["Ref", "Value", "Net / use", "Holes", "Note"]


def mute_volts(n):
    """Shared MUTE idle voltage with n DAC boards plugged, from the [PM 6.1] model."""
    if n == 0:
        return 0.0
    rpu = 10000.0 / n
    return 3.3 * 470.0 / (rpu + 470.0)


SAFETY = [
    "Outputs stay muted: R9 (470 ohm MUTE pull-down) is fitted BEFORE any DAC is plugged in; the firmware keeps GPIO17 low until a valid protection block and config are committed (AGENTS S2, S7).",
    "Test signals are capped at -30 dBFS (Kconfig XOVER_BRINGUP_MAX_DBFS, AGENTS S3).",
    "Line level only: DAC outputs go to a scope or a line-in capture device (load 1 kohm or more, [AD] 6). No headphones, no amplifiers, no speakers until a human records HW-VERIFIED protection limits in docs/bringup-log.md.",
    "Plug and unplug modules only with USB unplugged (power off).",
    "Every result from this build is UNVERIFIED until a human measures it and records it in docs/bringup-log.md.",
]

STEPS_BUILD = [
    ("B0", "Check parts", "ESP32 module reads N16R8 [PB P0.2]; all three DACs have the rear CLK Dir Sel jumper open [PB P0.4]. Resolve the TO CONFIRM items on the last page with the boards in hand (header spacing, USB end, pad order, ADC pinout) and correct the hole numbers before soldering."),
    ("B1", "Mark the board", "Use a board of at least 64 x 40 holes. Component side up, USB edge toward you: hole (0,0) is top-left. Mark columns 0, 10, 20, 30, 40, 50, 60 and rows 0, 10, 20, 30 with a pen."),
    ("B2", "ESP32 sockets", "Push two 22-pin female headers onto the dev-board pins. Set the assembly on the board so the 3V3 pin of the left header lands on (27,17) and the left header runs down column 27 to (27,38). Solder the 4 end pins, pull the dev board off, then solder the rest. This sets the true row spacing automatically."),
    ("B3", "DAC sockets (x3)", "Male headers on each DAC first if missing [BOM A8]. Push a 10-pin female header on JP3 and an 11-pin on the config row. DAC face up, JP3 pad 1 (VIN) at the bottom: DAC0 VIN at (8,10), DAC1 at (19,10), DAC2 at (51,10); the config row falls left of JP3. DAC0 and DAC1 sit left of the ESP32, DAC2 right of it (ADR 0035). Solder ends, remove the DAC, finish. Label the sockets DAC0/1/2 on the board."),
    ("B4", "ADC socket", "Place the PCM1808 module in its zone right of the ESP32 with its analog input toward the right edge; solder female headers the same way. Write its real pad order down, then move the PCM1808 wires (VDD, GND, VCC, SCKI, BCK, LRCK, DOUT) from the tie points to the matching pads."),
    ("B5", "Resistors and LED", "Top side, flat: R1-R5, R10-R12 (33 ohm), R9 and R13 (470 ohm), D1 (long lead = anode toward R13). Then the solder bridges on the bottom (parts table)."),
    ("B6", "Power trunks", "Wire 1 (3V3 trunk, row 12), 2 (ESP32 3V3 to the trunk), 3 (GND trunk, row 13), 4 (GND trunk to star). Both trunks pass above the ESP32 to DAC2. The two trunks are on neighbouring rows: use INSULATED wire and strip a short window only where a tap wire is soldered on (holes listed in the wiring table). Fit the optional 10 uF + 100 nF across the trunks near column 27 if you use them. Run test T1 now."),
    ("B7", "Power taps and straps", "Wires for each DAC VIN and GND and the strap wires (MOD2 on all three, A1 on DAC1, A2 on DAC2). Run T2 now."),
    ("B8", "Signals", "Lane 0 (MCLK0, BCLK0, WS0, DOUT0), lane 1 (DOUT2, MCLK1, BCLK1, WS1), I2C (SDA, SCL), MUTE, ADC. Keep each wire short, lay a ground wire beside each clock bundle [PM 6], route all wires on the solder side. Run T3."),
]

STEPS_TEST = [
    ("T1", "No modules, no power", "Ohmmeter: 3V3 trunk to GND trunk, 5Vin pin to GND, 3V3 to 5Vin: all open (no short). Each DAC VIN socket to the ESP32 3V3 socket pin: about 0 ohm. Each DAC GND (JP3 pad 2) socket to the ESP32 GND socket pin 22: about 0 ohm."),
    ("T2", "Straps", "MOD2 socket of every DAC to 3V3: 0 ohm. DAC1 A1 and DAC2 A2 to 3V3: 0 ohm. DAC0 A1/A2, DAC1 A2, DAC2 A1 and every MOD1: open (not connected) [PM 3]."),
    ("T3", "Every signal", "For each wire in the table: ESP32 socket pin to each far pad. Through a 33 ohm resistor expect about 33 ohm; direct wires about 0 ohm. Lane 0 pins must NOT reach DAC2, lane 1 pins must NOT reach DAC0/DAC1 [PM 3]. MUTE socket to GND: about 470 ohm (R9). Check neighbouring socket pins for shorts, especially GPIO17 with 18 and GPIO40 with 39 [PM 2]."),
    ("T4", "ESP32 alone, powered", "Plug only the ESP32. USB on the UART (CH343) port. Measure 3V3 at each DAC VIN socket: 3.2 to 3.4 V [PB P5.2]. 5 V at the ADC VCC tie point. Flash per docs/prebringup.md phase 2. MUTE socket: about 0 V (no DAC pull-ups yet). Nothing gets hot."),
    ("T5", "Add DAC0", "Power off, plug DAC0, power on. I2C scan finds 0x4C only. MUTE idle about %.2f V (calculated from [PM 6.1], one 10 kohm pull-up against 470 ohm; measure, do not assume)." % mute_volts(1)),
    ("T6", "Add DAC1", "Power off, plug DAC1. Scan finds 0x4C and 0x4D. MUTE idle about %.2f V (calculated)." % mute_volts(2)),
    ("T7", "Add DAC2", "Power off, plug DAC2. Scan finds 0x4C, 0x4D, 0x4E and nothing else [PB P5.6]. MUTE idle about %.2f V (calculated, [PM 6.1] says about 0.41 V)." % mute_volts(3)),
    ("T8", "Add the ADC", "Power off. MD0, MD1, FMT set to GND on the module before power-on [SW 3]. Plug the ADC, power on: VDD 3.3 V, VCC 5 V on the module."),
    ("T9", "Clocks (scope)", "MCLK 18.432 MHz on GPIO4 and GPIO1; BCK 6.144 MHz on GPIO5, 3.072 MHz on GPIO2; WS 48 kHz on GPIO6 and GPIO42 [PM 7]. Measure at the DAC pads too."),
    ("T10", "Tones", "Only now: six tones at no more than -30 dBFS, outputs into a scope or line-in capture only, amplifiers and speakers disconnected [PB phase 6, AGENTS S3]. The human who measures records the results in docs/bringup-log.md."),
]

BOM_ROWS = [
    ["Perfboard, 2.54 mm, single-sided dots", "1", ">= 64 x 40 holes (a 12 x 18 cm board is enough); [BOM A6] suggested 7 x 9 cm, which is too small for sockets", "BOM A6"],
    ["Female header 1 x 22", "2", "ESP32 sockets (or cut from 1 x 40 strips)", "BOM A7"],
    ["Female header 1 x 10", "3", "DAC JP3 sockets (pad count from [AD] 2.1: TO CONFIRM on the board)", "BOM A7"],
    ["Female header 1 x 11", "3", "DAC config-row sockets (pad count from [AD] 2.2: TO CONFIRM)", "BOM A7"],
    ["Female header for PCM1808", "TO CONFIRM", "as many as the module has pins", "SW 1"],
    ["Male header strip", "1", "for DAC boards if not supplied", "BOM A8"],
    ["Resistor 33 ohm, 1 %, 0.25 W", "8 (+1)", "R1-R5, R10-R12; optional R6 at the ADC DOUT", "BOM A3"],
    ["Resistor 470 ohm, 1 %, 0.25 W", "2", "R9 MUTE pull-down, R13 LED", "BOM A4"],
    ["LED 3 or 5 mm", "1", "D1 admin LED on GPIO21", "BOM A5"],
    ["Capacitors 10 uF + 100 nF (optional)", "1 + 1", "across 3V3 and GND at the trunk entry; optional per [SW 2], not a datasheet requirement", "SW 2"],
    ["Insulated solid wire 24-26 AWG", "about 2 m", "red, orange, black, yellow, green, blue, purple, brown, grey, white", "BOM A9"],
    ["Tinned copper wire or resistor off-cuts", "-", "solder bridges between adjacent pads", "-"],
    ["USB-C data cable", "1", "UART (CH343) port for flash and console", "BOM A10"],
]
BOM_HDR = ["Item", "Qty", "Use / spec", "Source"]

CONFIRM = [
    ["C1", "Dev-board header row spacing (holes) and outline size", "not in the repo; drawn as 10 holes (row B at column 37). Socket trick B2 sets it; then shift row B, the lane 1 resistors and the LED parts if needed", "Q25a"],
    ["C2", "Which end of the dev board the USB-C ports are on", "drawing assumes the 3V3 end (header list start, [PM 1]) is away from USB, so the ports overhang the bottom edge. If USB is at the 3V3 end, keep the sockets exactly as drawn: the ports then point up toward the trunks over rows 14-16, columns 26-38; check they clear the trunk wires", "Q25a"],
    ["C3", "DAC JP3 physical order", "taken from the [AD] 2.1 table order, consistent with JP3 pad 7 = MUTE in the Adafruit netlist; check the silk", "Q25b"],
    ["C4", "DAC config-row order, pad count and spacing to JP3", "taken from the [AD] 2.2 table order; not a cited physical order. Wire by silk label", "Q25b"],
    ["C5", "DAC outline size", "not in the repo; DACs drawn 11 holes apart. Check the three fit side by side", "Q25b"],
    ["C6", "PCM1808 module: pinout, size, analog-input side, on-board MD0/MD1/FMT ties and resistors", "not in the repo ([SW 3]: pad names differ by module). Zone reserved, wires end at tie points", "Q25c"],
    ["C7", "R13 reference designator", "the LED resistor has no ref in [SW 2]; R13 is new here", "Q25d"],
    ["C8", "GPIO17 high drive into R9", "about 7 mA by [PM 6.1]; already an open check there (P5.8)", "PM 6.1"],
]
CONFIRM_HDR = ["Id", "Item", "What the layout does meanwhile", "Ref"]


# ---------------------------------------------------------------------------
# PDF text layout
# ---------------------------------------------------------------------------
PW, PH = 842.0, 595.0
MARG = 36.0


class Flow:
    def __init__(self):
        self.pages = []
        self.new_page()

    def new_page(self):
        self.cv = Canvas(PW, PH)
        self.pages.append(self.cv)
        self.y = MARG + 6
        n = len(self.pages)
        self.cv.text(PW - MARG, PH - 16, "xover-esp32 perfboard build guide - page %d - PROPOSED, UNVERIFIED" % n,
                     7, DARK, "end")

    def need(self, h):
        if self.y + h > PH - MARG:
            self.new_page()

    def wrap(self, s, size, width, bold=False, mono=False):
        words, lines, cur = s.split(" "), [], ""
        for w in words:
            t = (cur + " " + w) if cur else w
            if text_width(t, size, bold, mono) <= width or not cur:
                cur = t
            else:
                lines.append(cur)
                cur = w
        lines.append(cur)
        return lines

    def h1(self, s):
        self.need(40)
        self.y += 10
        self.cv.text(MARG, self.y + 12, s, 16, (0.1, 0.2, 0.45), bold=True)
        self.y += 24

    def h2(self, s):
        self.need(30)
        self.y += 6
        self.cv.text(MARG, self.y + 10, s, 11.5, (0.1, 0.2, 0.45), bold=True)
        self.y += 18

    def para(self, s, size=9, bold=False, color=(0, 0, 0), indent=0.0):
        for ln in self.wrap(s, size, PW - 2 * MARG - indent, bold):
            self.need(size + 3)
            self.cv.text(MARG + indent, self.y + size, ln, size, color, bold=bold)
            self.y += size + 3
        self.y += 3

    def bullets(self, items, size=9, color=(0, 0, 0)):
        for it in items:
            lines = self.wrap(it, size, PW - 2 * MARG - 14)
            self.need((size + 3) * len(lines))
            self.cv.text(MARG + 4, self.y + size, "-", size, color)
            for ln in lines:
                self.cv.text(MARG + 14, self.y + size, ln, size, color)
                self.y += size + 3
        self.y += 3

    def table(self, hdr, rows, widths, size=7.2):
        total = PW - 2 * MARG
        ws = [w * total / sum(widths) for w in widths]
        pad = 2.5

        def row_lines(cells, bold):
            return [self.wrap(c, size, ws[i] - 2 * pad, bold) for i, c in enumerate(cells)]

        def draw_row(cells, bold, fill):
            ls = row_lines(cells, bold)
            h = max(len(x) for x in ls) * (size + 2) + 2 * pad
            x = MARG
            for i, lines in enumerate(ls):
                self.cv.rect(x, self.y, ws[i], h, stroke=(0.6, 0.6, 0.6), fill=fill, width=0.4)
                for j, ln in enumerate(lines):
                    self.cv.text(x + pad, self.y + pad + size + j * (size + 2) - 1, ln, size, bold=bold)
                x += ws[i]
            self.y += h
        self.need(30)
        draw_row(hdr, True, (0.88, 0.9, 0.95))
        for r in rows:
            ls = row_lines(r, False)
            h = max(len(x) for x in ls) * (size + 2) + 2 * pad
            if self.y + h > PH - MARG:
                self.new_page()
                draw_row(hdr, True, (0.88, 0.9, 0.95))
            draw_row(r, False, None)
        self.y += 8


def board_page(flow, view, title, region=None, nets=None):
    flow.new_page()
    x0, y0, x1, y1 = region or (0, 0, W - 1, H - 1)
    cols, rows = x1 - x0 + 1, y1 - y0 + 1
    p = min((PW - 2 * MARG - 20) / cols, (PH - 2 * MARG - 50) / rows)
    draw_board(flow.cv, MARG + 18, MARG + 22, p, view, region, title, nets)
    flow.y = PH


def build_pdf(path):
    f = Flow()
    f.h1("xover-esp32 perfboard: socketed build of ESP32-S3 + 3 x PCM5122 + PCM1808")
    f.para("Status: PROPOSED layout, UNVERIFIED. Generated by docs/hardware/perfboard/make_perfboard.py; "
           "every pin comes from the repo sources below. Items marked TO CONFIRM are not in the repo and are listed on the last page "
           "and in docs/questions.md (Q25). Nothing in this guide changes firmware.", 9.5)
    f.para("Every module plugs into female headers soldered to a 2.54 mm dotted board, so each one can be removed. "
           "Each socket has a fixed position and orientation (pin 1 marked with a square). All wiring runs on the solder side; "
           "resistors and the LED sit on the component side. The board is %d x %d holes (%.1f x %.1f cm)."
           % (W, H, W * PITCH_MM / 10, H * PITCH_MM / 10), 9.5)
    f.h2("Safety rules (read first)")
    f.bullets(SAFETY, 9.5, (0.6, 0.0, 0.0))
    f.h2("Placement idea")
    f.bullets([
        "ESP32 in the middle, face up, USB-C ports overhanging the bottom edge so both stay reachable (TO CONFIRM C2).",
        "Header split (ADR 0035): the left header (row A) carries lane 0, SDA, SCL and MUTE (GPIO4-7, 15-17) toward DAC0 and DAC1; "
        "the right header (row B) carries lane 1 and the ADC data (GPIO1, 2, 42, 41, 40) toward DAC2 and the ADC. The 33 ohm "
        "resistors sit right beside those pins (columns 22-26 and 38-42) so the clocks leave the ESP32 through them [PM 6].",
        "Three DACs in a row along the top, rotated so JP3 pad 1 (VIN) is at the bottom and Lout/AGND/Rout plus the jacks are "
        "at the top edge: all analog outputs on one edge.",
        "Lane 0 (DAC0, DAC1) wires leave R1-R4 to the left; lane 1 (DAC2, ADC) leaves R5, R10-R12 to the right. I2C and MUTE "
        "go to DAC1, then on to DAC0 and across the top to DAC2.",
        "3V3 trunk (row 12) and GND trunk (row 13) under the DACs and above the ESP32; one GND star at ESP32 GND (left header pin 22). Power comes only "
        "from the ESP32 USB: 3V3 from its regulator, 5V from its 5Vin pin for the ADC analog side [PM 5, SW 1].",
        "PCM1808 ADC zone bottom-right, analog input at the right edge, clock and data tie points on its top edge.",
        "Coordinates: (x,y) = (column, row) on the component side, (0,0) top-left, USB edge at the bottom.",
    ])
    f.h2("Sources")
    f.table(["Tag", "File", "Used for"], [list(s) for s in SOURCES], [1, 5, 8], 8)

    f.new_page()
    draw_schematic(f.cv)
    f.new_page()
    draw_wired(f.cv)
    f.y = PH
    board_page(f, "placement", "1. Placement, component side (sockets, pin 1, parts)")
    board_page(f, "wiring", "2. Wiring, component side view (wires are on the solder side; numbers = wiring table)")
    board_page(f, "bottom", "3. Solder side, MIRRORED left-right (board flipped over, USB edge still toward you)")
    board_page(f, "wiring", "4. Detail: ESP32 right header, lane 1, DAC2, ADC (component side)", (30, 0, 63, 39))
    board_page(f, "bottom", "5. Detail: solder side of the ESP32 right header, DAC2 and ADC (mirrored)", (30, 0, 63, 39))
    board_page(f, "wiring", "6. Detail: DAC0, DAC1, lane 0, I2C, MUTE and trunks (component side)", (0, 0, 33, 39))
    board_page(f, "bottom", "7. Detail: solder side of DAC0, DAC1 and the ESP32 left header (mirrored)", (0, 0, 33, 39))
    for k, (gid, gdesc, gnets) in enumerate(WIRE_GROUPS):
        board_page(f, "bottom", "%d. Solder side, one group at a time (%d of 4): %s (mirrored)" % (8 + k, k + 1, gdesc),
                   None, gnets)

    f.new_page()
    f.h1("Socket placement")
    f.table(PLACEMENT_HDR, placement_rows(), [4, 1, 3, 6, 2])
    f.h2("Parts and solder bridges")
    f.table(PARTS_HDR, parts_rows(), [1.2, 1.2, 2.5, 3, 6])
    f.new_page()
    f.h1("Wiring table")
    f.para("One row per wire, in build order. Holes are component-side coordinates. ~cm = route length along the grid "
           "(Manhattan, 2.54 mm per hole); a direct wire is shorter. Rules: clock and data wires 10 cm or less, a ground wire "
           "beside each clock bundle, ADC DOUT 10 cm or less [SW 3, HA 5]. Daisy chains (lane 0: DAC1 -> DAC0; I2C and MUTE: DAC1 -> DAC0 and DAC1 -> DAC2) are "
           "two or three wires in one pad.", 8.5)
    f.table(WIRING_HDR, wiring_rows(), [0.5, 1.2, 4, 1, 3.6, 1, 1.8, 0.6, 1.5], 6.8)
    f.h2("Power and decoupling")
    f.bullets([
        "3V3: ESP32 dev-board AMS1117 via the 3V3 pin feeds all three DAC VIN pads, the MOD2/A1/A2 straps and the ADC VDD [PM 3, PM 5]. "
        "Straps go to ESP32 3V3, never to VIN [PM 3].",
        "5V: ESP32 5Vin pin feeds only the PCM1808 VCC (analog) [SW 1].",
        "GND: one star at ESP32 left-header pin 22. Use the DAC power-side GND (JP3 pad 2); the audio-side AGND stays with the "
        "line outputs [SW 3]. The LED returns to the ESP32 right-header GND (LED current only).",
        "Decoupling: each DAC board has its own regulator [PM 5]. The repo cites no datasheet decoupling value for the shield; "
        "[SW 2] lists 10 uF + 100 nF across 3V3 and GND at the entry as optional. Check the supply with the real load [PM 5].",
        "No I2C pull-ups on the shield (the DAC boards have them) and no ESP32 internal pull-ups [PM 6].",
    ])
    f.new_page()
    f.h1("Solder order")
    f.table(["Step", "What", "How"], [list(s) for s in STEPS_BUILD], [0.6, 1.6, 10])
    f.h1("Test order")
    f.para("Do the tests in order and stop at the first failure.", 9)
    f.table(["Test", "Setup", "Check (pass)"], [list(s) for s in STEPS_TEST], [0.6, 1.6, 10])
    f.new_page()
    f.h1("Bill of materials (perfboard build)")
    f.table(BOM_HDR, BOM_ROWS, [3, 1, 7, 1])
    f.h1("TO CONFIRM (not in the repo)")
    f.table(CONFIRM_HDR, CONFIRM, [0.6, 4, 7, 0.8])
    write_pdf(f.pages, path)
    return len(f.pages)


# ---------------------------------------------------------------------------
# Markdown
# ---------------------------------------------------------------------------
def md_table(hdr, rows):
    out = ["| " + " | ".join(hdr) + " |", "|" + "---|" * len(hdr)]
    for r in rows:
        out.append("| " + " | ".join(c.replace("|", "/") for c in r) + " |")
    return "\n".join(out)


def build_md(path, npages):
    s = []
    s.append("# Perfboard build: ESP32-S3 + 3 x PCM5122 + PCM1808 on sockets\n")
    s.append("Status: PROPOSED, UNVERIFIED. Generated by `make_perfboard.py` in this folder (stdlib only); do not edit "
             "by hand, edit the script and re-run `python docs/hardware/perfboard/make_perfboard.py`. The printable guide "
             "is [xover-perfboard.pdf](xover-perfboard.pdf) (%d pages). Pins come from `firmware/main/board_config.h` "
             "and the docs listed under Sources; anything not in the repo is marked TO CONFIRM (docs/questions.md Q25).\n" % npages)
    s.append("Every module plugs into female headers soldered to a 2.54 mm dotted board, at a fixed position and "
             "orientation (pin 1 = square pad). Wiring runs on the solder side. Board: %d x %d holes. "
             "Coordinates (x,y) = (column, row) on the component side, (0,0) top-left, USB edge at the bottom.\n" % (W, H))
    s.append("## Safety\n")
    s.extend("- " + x for x in SAFETY)
    s.append("\n## Drawings\n")
    s.append("Circuit diagram (net-label style: same label = same wire; no crossing lines):\n\n![schematic](schematic.svg)\n")
    s.append("Circuit diagram with wires (no line crosses another; checked by the script):\n\n![circuit](circuit.svg)\n")
    s.append("Placement (component side):\n\n![placement](placement.svg)\n")
    s.append("Wiring (component-side view; numbers = wire # below):\n\n![wiring](wiring.svg)\n")
    s.append("Solder side, mirrored left-right:\n\n![bottom](bottom.svg)\n")
    s.append("## Sources\n")
    s.append(md_table(["Tag", "File", "Used for"], [list(x) for x in SOURCES]))
    s.append("\n## Socket placement\n")
    s.append(md_table(PLACEMENT_HDR, placement_rows()))
    s.append("\n## Parts and solder bridges\n")
    s.append(md_table(PARTS_HDR, parts_rows()))
    s.append("\n## Wiring table\n")
    s.append("~cm is the route length along the grid (2.54 mm per hole).\n")
    s.append(md_table(WIRING_HDR, wiring_rows()))
    s.append("\n## Solder order\n")
    s.append(md_table(["Step", "What", "How"], [list(x) for x in STEPS_BUILD]))
    s.append("\n## Test order\n")
    s.append(md_table(["Test", "Setup", "Check (pass)"], [list(x) for x in STEPS_TEST]))
    s.append("\n## Bill of materials\n")
    s.append(md_table(BOM_HDR, BOM_ROWS))
    s.append("\n## TO CONFIRM\n")
    s.append(md_table(CONFIRM_HDR, CONFIRM))
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(s) + "\n")


def check_layout():
    """Sanity checks: no two items in one hole, everything on the board, wire lengths."""
    used = {}

    def take(q, what):
        if not (0 <= q[0] < W and 0 <= q[1] < H):
            raise SystemExit("off board: %s %s" % (what, q))
        if q in used:
            raise SystemExit("hole %s used by %s and %s" % (q, used[q], what))
        used[q] = what
    for i in range(1, 23):
        take(pa(i), "ESP32 A%d" % i)
        take(pb(i), "ESP32 B%d" % i)
    for d in range(3):
        for n in range(len(JP3)):
            take((DACS[d][3], 10 - n), "DAC%d JP3" % d)
        for n in CFG:
            take(cfg(d, n), "DAC%d %s" % (d, n))
    for r in RES:
        take(r[3], r[0])
        take(r[4], r[0])
    take(LED[1], "D1A")
    take(LED[2], "D1K")
    longest = 0.0
    for net, kind, pts, ft, tt, src in WIRES:
        if net not in ("3V3", "GND", "5V", "LED") and kind == "air":
            longest = max(longest, manhattan(pts) * PITCH_MM)
    print("holes used: %d, wires: %d, longest signal route: %.1f cm" % (len(used), len(WIRES), longest / 10))
    if longest > 100.0:
        raise SystemExit("a signal route is longer than 10 cm [SW 3]")


def main():
    check_layout()
    print("wired diagram: %d line segments, none cross" % check_wired())
    for view, name in (("placement", "placement.svg"), ("wiring", "wiring.svg"), ("bottom", "bottom.svg")):
        p = 14.0
        cv = Canvas(W * p + 60, H * p + 70)
        draw_board(cv, 30, 30, p, view)
        with open(os.path.join(HERE, name), "w", encoding="utf-8", newline="\n") as fh:
            fh.write(cv.svg())
    cv = Canvas(PW, PH)
    draw_schematic(cv)
    with open(os.path.join(HERE, "schematic.svg"), "w", encoding="utf-8", newline="\n") as fh:
        fh.write(cv.svg())
    cv = Canvas(PW, PH)
    draw_wired(cv)
    with open(os.path.join(HERE, "circuit.svg"), "w", encoding="utf-8", newline="\n") as fh:
        fh.write(cv.svg())
    n = build_pdf(os.path.join(HERE, "xover-perfboard.pdf"))
    build_md(os.path.join(HERE, "README.md"), n)
    print("MUTE idle (calculated): " + ", ".join("%d DAC %.3f V" % (k, mute_volts(k)) for k in (1, 2, 3)))
    print("wrote circuit.svg placement.svg wiring.svg bottom.svg README.md xover-perfboard.pdf (%d pages)" % n)


if __name__ == "__main__":
    main()
