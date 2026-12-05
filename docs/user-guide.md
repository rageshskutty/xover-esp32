# xover user guide (V1)

Status of this guide: it describes the V1 behaviour written in the merged code
and ADR 0023 (`docs/adr/0023-v1-application-integration.md`, including the D7
amendment). Nothing here is verified on hardware. Digital-path results from
agent loopback runs are listed in `docs/bringup-log.md` and cover only what
they say there. Analog output, protection limits, speaker safety and listening
are UNVERIFIED until a human records them in `docs/bringup-log.md`.

## 1. What the device does

xover is an active crossover for a 2.1 speaker system. An ESP32-S3 drives three
PCM5122 DACs over I2S TDM at 48 kHz, with six outputs. A JSON configuration
wires precompiled DSP blocks into one chain per output. You upload the
configuration from a phone or laptop over Wi-Fi, so changing speakers does not
need a firmware rebuild.

Not in V1: FIR filters, 96 kHz, feedback graphs, Bluetooth or AirPlay input.

## 2. Safety rules (read before you connect anything)

- **Outputs are muted by default.** They stay muted at boot until a committed
  protection block covers every configured output and a configuration has
  passed validation. No code path unmutes earlier.
- **Bring-up cap.** Until a human records HW-VERIFIED protection limits in
  `docs/bringup-log.md`, test signals are capped at -30 dBFS (the Kconfig
  value `XOVER_BRINGUP_MAX_DBFS`). Play them only with speakers and amplifiers
  disconnected.
- **The protection block is locked.** It changes only inside an admin window.
  A normal network upload must carry a protection block identical to the
  committed one. Otherwise it is rejected with `E_PROTECT_LOCKED` (HTTP 423) and
  nothing changes.
- **The admin window is armed only locally.** It opens when you hold the admin
  button for 5 seconds (after boot has finished), or when you type `admin arm`
  on the USB console. No web request, JSON field or timer opens it.
- **The admin window is short and single use.** While it is open the outputs
  stay muted. It closes on the first successful commit, after a 5-minute
  timeout, on reboot, on a second 5-second button hold, or after 5 failed
  authentication attempts. It also closes if no station joins within the
  connect timeout (default 120 s; ADR 0022).
- **The admin access point has no Wi-Fi password.** Anyone in radio range can
  join it while the window is open, and the admin traffic is plain HTTP. The
  upload token protects every commit, but it does not protect the traffic from
  a passive listener. Keep the window open only as long as you need it.
- **The upload token is set only from the USB console** (`token set` or
  `token gen`). The device never echoes or logs the token or the Wi-Fi password.
- **Faults are latched.** A fault mutes the outputs until the device reboots
  (power cycle or the console `reboot` command). No web call clears it.
- **Fail closed.** If the device is unsure of a state transition, it stays
  muted.

## 3. Serial console

Where the console is depends on the build:
- **Product build (USB speaker on, the default):** the console is on the UART port (on the
  ESP32-S3 DevKit the connector labelled "COM" or "UART", the one used for flashing; 115200 baud).
  The native "USB" connector is the USB speaker (section 6a).
- **Bring-up builds:** the console is on the native "USB" connector (USB Serial/JTAG); the UART
  port carries the boot log and flashing only.

Open the serial port in a terminal. Each
line is one command, at most 160 bytes. Commands on main (`xocons_help_text`):

| command | what it does |
|---|---|
| `help` | lists the commands |
| `status` | prints the status |
| `wifi set <ssid> [<pass>]` | stores the station Wi-Fi network |
| `wifi clear` | removes the stored Wi-Fi network |
| `token set <hex64>` | stores the upload token (64 hex characters) |
| `token gen` | generates a new upload token and prints it once |
| `token clear` | removes the upload token |
| `admin arm` | opens the admin window (same as holding the admin button) |
| `userap set <pass>` | sets the user access point passphrase (8 to 63 characters, no spaces) |
| `userap show` | prints the user access point name, passphrase and state |
| `userap off` / `userap on` | turns the user access point off or on (remembered; off by default) |
| `userap setup` | opens the setup network `xover-connect` for 5 minutes (section 6.0) |
| `prov start` | reboots into the Bluetooth Wi-Fi provisioning mode (section 4a) |
| `prov pop` | prints the provisioning proof of possession (a secret; do not share it) |
| `reboot` | restarts the device |

The console does not echo the Wi-Fi password or the token. Record the token
when `token gen` prints it, because it is shown once.

## 4. First boot

1. Connect the USB console (section 3).
2. Run `token gen` and store the printed token in a password manager.
3. Run `wifi set <ssid> <pass>` with your home network name and password.
4. Run `reboot`.
5. Find the device's address on your router. Open `http://<device-ip>/` from a
   browser on the same network.

Until a protection block is committed (section 5), the device reports
`UNPROVISIONED`, keeps the outputs muted and still serves the web page. You
cannot upload a configuration that changes protection until a protection block
is committed.

## 4a. Wi-Fi from your phone (Bluetooth)

Use this instead of `wifi set`. The outputs stay muted the whole time and the device plays nothing.

1. Run `prov pop` on the USB console and note the code (10 characters). It is per device and does
   not change.
2. Hold the BOOT button for 2 seconds (the LED double-blinks), release, then within 3 seconds press and
   hold it 2 seconds again. The LED turns steady and the device reboots into provisioning mode.
   Alternatively run `prov start` on the console. Holding the button for 5 seconds is the admin window,
   not this.
3. Open the Espressif "ESP BLE Provisioning" app (Android or iOS), choose the device
   `xover-prov-XXXX`, security 2, user name `wifiprov`, and enter the code from step 1. On a laptop
   use `esp-prov`.
4. Pick your network and enter its password. The LED blinks while the phone is connected.
5. On success the device stores the network and restarts into normal mode. After 180 seconds without
   success, or on any error, it restarts with the old network unchanged.

Provisioning can only set the Wi-Fi name and password. Not yet verified on hardware.

## 5. Provisioning protection (admin window)

Protection values come from the speaker and amplifier data. The maintainer
records the protection limits for each real driver, and the device does not
ship with verified limits. Do not invent values. The table for them is in
`docs/bringup-log.md` ("Protected block and per-output curves"), and it is
still empty.

1. Hold the admin button for 5 seconds. The LED blinks fast (5 Hz) while the
   device waits for you to join. Releasing the button early cancels the open.
   To do the same from the console, type `admin arm`.
2. On your phone or laptop, join the hidden network `xover-admin-XXXX`. `XXXX`
   is the last two bytes of the device's access point MAC address in hex. The
   network is open, with no password. Type its name in manually, because it is
   hidden. The LED blinks slowly (1 Hz) once a station has joined.
3. Open `http://192.168.4.1:8080/` in a browser.
4. Tick the acknowledgement checkbox. The upload controls then appear.
5. Enter the upload token (64 hex characters), choose the JSON configuration
   file that contains the protection block, and press "Upload configuration".
6. On success the page shows "Saved. The admin window is now closed." The
   device then runs its normal boot-like path with the new protection record.
   Outputs stay muted until a valid configuration is active (section 2).

**Configuration template.** The admin page also offers "Download documented template (.jsonc)":
a complete example (2-way stereo plus a sub) where every key has a comment with its meaning,
type, unit, allowed range or values and array limits, plus the rules the schema alone does not show.
Its protection numbers are examples only, not limits for your drivers. The device accepts strict JSON
only, so delete every line that starts with `//` before uploading, or press "Download as plain JSON",
which does that for you. The same file is in the repository as `web/config-template.jsonc`, and
without comments as `configs/example_template.json`.

If the upload is rejected, the page shows the error code (section 7). A failed
attempt counts toward the 5-attempt limit, and rate limiting allows one
attempt per second. If the window has closed, hold the admin button for 5
seconds again (or run `admin arm` on the console) to open a new one.

## 6. Normal use

Browse to `http://<device-ip>/` on the station network (port 80). The page
shows:

- **Status:** app state, engine state, mute pin, committed sequence, unsaved
  changes, fault count, underrun, resync and TX-timeout counters, whether the
  admin window is open, and the firmware version.
- **Upload token:** paste the token. It stays in this browser tab only
  (sessionStorage) and is sent only to this device.
- **Validate and apply:** sends the configuration (from file or paste). The
  device validates it and applies it live through a gain ramp. Applying does
  not write to flash.
- **Commit to flash:** enabled only when there are unsaved changes. It stores
  the active configuration in flash. The device allows one commit per 10 seconds.
- **Download active:** downloads the active configuration.

A configuration that is applied but not committed is lost at reboot. At boot the
device activates only the committed configuration, after validation.

### 6.0 User access point

Normally the speaker shows no Wi-Fi network of its own. Put it on your home Wi-Fi
once (below), then open `http://xover.local/` from a phone on your home network to
pick the source and volume. If your phone does not find that name (some older
Android phones, guest networks), use the device address from your router's list of
connected devices.

Without a home router you can turn on a private network `xover-XXXX` (XXXX from
the board address), protected with WPA2: `userap on` on the console (remembered;
`userap off` turns it off again). Read its random passphrase with `userap show`, or
set your own with `userap set <pass>`. Join it and open `http://192.168.4.1/`.

**Connect the speaker to your home Wi-Fi (easiest).** When the speaker has no home
Wi-Fi saved, or cannot reach the saved one for about 2 minutes, it opens an open
network called **`xover-connect`** by itself, and its light blinks fast. You can also
open it at any time: hold the BOOT button for 2 seconds, let go, and wait 3 seconds
without pressing (the light double-blinks while it waits; then it blinks fast). Do
not hold BOOT while powering on. Then:

1. On your phone or laptop, join **`xover-connect`** (no password).
2. The setup page opens by itself. If it does not, open `http://192.168.4.1/`.
3. Tap your home network in the list (or type its name), type its password, tap **Save**.

The setup network closes and the speaker joins your home Wi-Fi without a restart.
Its light stays on steadily once it is connected. If the light starts blinking fast
again after about 2 minutes, the password was wrong: join `xover-connect` again.
Only 2.4 GHz networks work. The setup network takes one device at a time, closes
after 5 minutes, and is open, so your password crosses the air unencrypted during
that time; for a locked-down setup use the card below or the console. While it is
up, the `xover-XXXX` network (if turned on) is off. Audio is not interrupted. Not yet verified on
hardware.

**Home Wi-Fi from the page (with the setup code).** While your phone or laptop is on `xover-XXXX`,
the page shows a **Home Wi-Fi** card. Enter your home network name, its password
and the 10-character setup code (console `prov pop`, the same code as the
Bluetooth setup), then **Join this network**. The device stores the network and
joins it without a restart; the card then shows its home address, and
`http://xover.local/` works from your home Wi-Fi. Only 2.4 GHz networks work.
After 5 wrong codes the card refuses until the device restarts. The card is
not shown on your home network, so nobody there can move the device to another
network. Not yet verified on hardware.

To use the page like an app, add it to the home screen once while on that
network: on iPhone, Safari > Share > **Add to Home Screen**; on Android, Chrome >
menu > **Add to Home screen** (or **Install app**). The xover icon then opens the
page full screen, without the address bar. The theme and accent colour are kept
in that browser (settings button at the top right), not on the device. The volume
knob sets the listening level: drag around it or up and down, use the arrow keys or
the wheel, or tap **-** / **+**. Its 60 steps go from -60 dB (**Min**) up to 0 dB,
the level the admin configured; it can only turn down, never above that. Each change
fades smoothly (about 20 ms) and is kept across a power cycle.

The **Sound** card opens the EQ page. Pick a style (Flat, Warm, Clear voice, Bright,
Bass+, Night), then fine-tune: the **Sub** card has Rumble, Punch and Sub level (its
lowest step is **Off**), the **Speakers** card has Body, Boxiness, Mids, Presence,
Sibilance and Air. Each moves a few worded steps from "less" to "more"; moving one
turns the style into **Custom**. The switch at the top turns the whole EQ off for a
quick compare. **Advanced** holds three extra bands (frequency, width Q, amount
-6 to +3 dB), off by default. Changes are heard while you move a control, and the
device saves them 3 seconds after the last change (ADR 0038). The EQ can only lower
the level, so it never makes the system louder than with the EQ flat. On firmware
without the EQ the page stays disabled; **Preview the controls** in the settings lets
you try it without changing anything. The page needs no token for these
controls; configuration upload still needs the token. While an admin window is
open the user network is switched off, and it comes back when the window closes.

### 6.1 Input source

The device has an input source list; this version has one source, `aux` (the
line input). The selected source is chosen from the web page (the `src` field of
`PUT /api/user`, from the Source box of the web page) and is
remembered across reboots. At boot the stored source is used if it is still
available, otherwise the first available source. Selecting the source that is
already active does nothing. Changing to another source fades the sound out and
back in (at least 5 ms down, 20 ms up); it never unmutes anything that the
protection and configuration rules keep muted. An unknown or unavailable source
name is refused with `E_RANGE` and nothing changes.

### 6.2 Listening check: AUX stereo on all three DACs

Goal: hear (or scope) the AUX line input on all six DAC outputs, left on slots 0, 2, 4 and right on
slots 1, 3, 5. The rules from section 2 apply throughout this section.

**S3 rule.** Until a human records HW-VERIFIED protection limits in `docs/bringup-log.md`, play
nothing above -30 dBFS. Keep speakers and amplifiers disconnected. Listen only through a line-level
input of at least 1 kOhm (for example a PC sound-card line-in) or measure on a scope. Never plug
headphones into the Adafruit PCM5122 breakout jack: it cannot drive them
(`docs/hardware/adafruit-pcm5122-breakout.md`).

**DAC setup.** Both paths below set up all three DACs over I2C at boot: DAC0 and DAC1 for TDM,
DAC2 (slots 4 and 5) for plain I2S, 32 bit (V1-18b). If a DAC does not answer on I2C, the product
firmware stays in FAULT and keeps the outputs muted. Record what you see.

Both paths use the ESP-IDF 5.5.6 PowerShell. Flash through the board's UART connector ("COM"). Use
the COM port that connector creates; it was COM4 on the bench laptop.

#### Quick path: PASSTHRU bring-up build (no protection block needed)

PASSTHRU plays AUX L on slots 0/2/4 and R on 1/3/5. Its fixed gain keeps a full-scale input at or
below `CONFIG_XOVER_BRINGUP_MAX_DBFS`, which is never above -30 dBFS. It has no DSP and no protection
stage. Without `CONFIG_XOVER_BRINGUP_PASSTHRU_UNMUTE=y`, the DAC mute pin stays low and you hear
nothing. Do a first run without it and check the log line. Then rebuild with it to listen.

1. Build. Leave out the second line in `mode.defaults` for the muted first run.

   ```powershell
   cd firmware
   New-Item -ItemType Directory -Force build\passthru | Out-Null
   Set-Content -Path build\passthru\mode.defaults -Value "CONFIG_XOVER_BRINGUP_MODE_PASSTHRU=y`nCONFIG_XOVER_BRINGUP_PASSTHRU_UNMUTE=y"
   idf.py -B build\passthru -DIDF_TARGET=esp32s3 "-DSDKCONFIG=$PWD\build\passthru\sdkconfig" "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;build\passthru\mode.defaults" build
   ```

   If you change `mode.defaults`, delete `build\passthru\sdkconfig` before you build again.
2. Flash and watch the log:

   ```powershell
   idf.py -B build\passthru -p COM4 flash monitor
   ```

3. Every 10 s the log prints `PASSTHRU frames=... underruns=... dropped=... in_peak_dbfs=...
   write_err=... muted=...`. Check that `in_peak_dbfs` follows your AUX source, that `underruns`
   and `write_err` stay at 0, and that `muted=0` appears only in the unmute build.
4. To return to the product app, flash the normal build (step 1 of the full path).

#### Full path: product app with the stereo configuration

The configuration `configs/examples/stereo_all_dacs.json` has inputs L and R and six outputs: slots
0/2/4 = L and 1/3/5 = R. It is full range, with no crossover filters and no EQ. Every output gain is
-30 dB, so a full-scale input stays at -30 dBFS. Do not raise these gains while the S3 rule applies.
The file has no protection block. The product app keeps the outputs muted until a protection block
is committed (section 2), and those values are the maintainer's to supply (step 3).

1. Build and flash the product firmware. If you built a bring-up mode in the default folder
   before, delete `firmware\sdkconfig` first, so the mode returns to NONE (the product app).

   ```powershell
   cd firmware
   idf.py set-target esp32s3
   idf.py build
   idf.py -p COM4 flash monitor
   ```

2. If you have not done so yet, do the first boot steps in section 4. You need an upload token from
   `token gen`.
3. Fill in the protection block. Copy `configs/examples/stereo_all_dacs.json` to a working file
   outside the repository (do not commit it). Add the `protection` block below, with one record per
   output, using values from your driver, amplifier and supply data. Every `<FILL>` must become a
   number from that data. The agent does not supply these values (AGENTS S1, S4).

   | field (per output) | meaning | your value |
   |---|---|---|
   | `weighting.filters` | up to 4 filters weighting the detector (may be `[]`); group delay at 20 Hz at most 10 ms | `<FILL>` |
   | `peak_threshold_dbfs` | peak limiter threshold, -120 to 0 | `<FILL>` |
   | `hold_ms` | peak hold, 0 to 100 | `<FILL>` |
   | `release_ms` | release, 20 to 5000 | `<FILL>` |
   | `ceiling_dbfs` | hard ceiling, -120 to 0 | `<FILL>` |
   | `thermal` | 1 or 2 stages of `rms_threshold_dbfs` (-120 to 0) and `rms_tau_ms` (100 to 60000, increasing) | `<FILL>` |
   | `peak_gain_cap_db` (optional) | largest allowed static chain gain, at most 18; must not be below this chain's -30 dB peak | `<FILL>` or omit |

   ```json
   "protection": {
     "outputs": [
       {"id": "dac0_l", "weighting": {"filters": []}, "peak_threshold_dbfs": "<FILL>",
        "hold_ms": "<FILL>", "release_ms": "<FILL>", "ceiling_dbfs": "<FILL>",
        "thermal": [{"rms_threshold_dbfs": "<FILL>", "rms_tau_ms": "<FILL>"}]}
     ]
   }
   ```

   Repeat the record for `dac0_r`, `dac1_l`, `dac1_r`, `dac2_l` and `dac2_r`. The records must cover
   exactly these six ids. Check the file before uploading; it must print no errors:

   ```powershell
   python -c "import json,sys; sys.path.insert(0,'tools'); import check; c=json.load(open(sys.argv[1])); print(check.schema_errors(c, json.load(open('configs/schema.json'))) or check.semantic_errors(c) or 'OK')" C:\path\to\your-stereo.json
   ```

4. Open the admin window. Hold the BOOT (admin) button for 5 s after boot has finished, or type
   `admin arm` on the USB console. Join the hidden open network `xover-admin-XXXX` and open
   `http://192.168.4.1:8080/` (section 5).
5. Tick the acknowledgement, paste the upload token, choose your filled-in file and press "Upload
   configuration". On success the page shows "Saved. The admin window is now closed". This upload
   is also the commit: the protection block and the configuration are stored in flash together.
6. The device runs its boot-like path. With DAC init OK, a committed protection block and a valid
   configuration, it ramps the outputs up. The source is `aux` (section 6.1). Play your AUX source
   and listen on the line input or scope.
7. Later changes outside a window, such as the gains (still -30 dB while S3 applies), use the
   station page (section 6): paste the token, "Validate and apply", then "Commit to flash". The
   upload must carry the same protection block, otherwise you get `E_PROTECT_LOCKED`.

Record what you heard or measured in `docs/bringup-log.md`. Only a human writes HW-VERIFIED.

## 6a. USB speaker

Connect the board's native "USB" connector to a laptop or phone (iPhone and iPad need the Apple USB
camera adapter; Android needs a USB-C cable or OTG adapter). It appears as the sound output
"XOVER speaker" (48 kHz, 24-bit stereo); no driver is needed. Choose **USB** as the source on the
page (section 6) and play. The volume and mute of the laptop or phone work as well, after the
device's own volume and before the crossover and the protection. Without a USB host, the USB
source plays silence.

Writing settings to flash (saving a source, volume or a configuration) can cause a short dropout of
USB audio. The USB vendor and product ids are development placeholders (docs/questions.md Q33).

### 6b. USB config drive

On a computer the same USB connection also shows a small drive named **XOVER** with `config.json`
(the configuration the device runs now) and `README.TXT`. To change the configuration:

1. Copy `config.json` to your computer and edit it, or copy your own file onto the drive. Keep the
   name `config.json`.
2. Eject the drive (Windows: right-click the drive, **Eject**; macOS: drag it to the bin or press
   Eject). Do not just pull the cable: without the eject the copy is discarded.
3. The device checks the file exactly like a network upload, applies it and saves it. After a moment
   the drive comes back with `RESULT.TXT`, for example "Applied and saved as configuration 7" or
   "Not applied: E_PROTECT_LOCKED. The device still runs the previous configuration."

The protection block must be identical to the one in the device; protection changes only in the
admin window (section 5). Ejecting without changing `config.json` changes nothing. The drive needs
no token: anyone with the cable plugged in can change the crossover, as on the console.

## 7. Errors and faults

Errors come back as `{"err":"E_..."}` with an HTTP status (full table in
`docs/api.md`, section 4). The most common ones:

| code | status | meaning |
|---|---|---|
| `E_SCHEMA`, `E_RESOURCE`, `E_RANGE`, `E_UNSTABLE`, `E_EMPTY` | 400 | the configuration is rejected; the active one stays |
| `E_AUTH`, `E_NOTOKEN` | 401 | the token is missing or wrong, or no token is set |
| `E_PROTECT` | 422 | the configuration fails the static protection checks |
| `E_PROTECT_LOCKED` | 423 | the protection block differs from the committed one outside an admin window |
| `E_UNPROVISIONED`, `E_BUSY` | 409 | no protection record yet, or another change is in progress |
| `E_FAULT` | 503 | the device is in fault and will not activate |

Counters: `underrun_blocks` counts blocks where the input ran short, and
`resync_count` counts resyncs after a stall. `tx_timeouts` counts I2S write
timeouts. A timeout stops the DSP engine, which then ramps down.

**Fault recovery.** If the page shows "Fault latched: power-cycle the device",
turn the power off, wait for the device to stop, and turn it back on. The
outputs stay muted until the next boot activates a valid committed
configuration.

## 8. Not yet verified (maintainer to measure)

Do not treat any of these as verified. The maintainer records each result in
`docs/bringup-log.md` with the procedure in that log.

- Protection limits for each real driver, amplifier and supply (H-PROT-DATA).
- Analog output on all six channels, the PCM5122 straps, and the DAC2 I2S
  setup on the board (H-STRAPS; the register value itself is cited, V1-18b).
- The admin button and LED behaviour on hardware, including the button and
  LED polarity (H-Q19), and the connect timeout and AP channel (H-Q20).
- Speaker safety and listening (H-LISTEN, with the -30 dBFS cap in section 2).
- The timing budget of the worst-case block (H-BENCH).
- The flash size reported by the product firmware (README, T39).

Agent loopback runs (`HW-VERIFIED (agent, loopback)`, V1-30 and V1-31 in
`docs/bringup-log.md`) cover the digital path only: slot mapping, bit-exact
data, frame rate, DSP levels and ramp timing. They do not cover analog output,
straps, protection limits, speaker safety or listening.

## 9. Where to look next

- `docs/api.md`: HTTP endpoints, error codes and the console-facing contract.
- `docs/adr/0023-v1-application-integration.md`: the V1 decisions (D1 to D13,
  with the D7 amendment for the admin commit).
- `docs/adr/0022-admin-window-ap-and-protected-record.md`: the admin window,
  LED patterns and the protected-block record.
- `docs/bringup-log.md`: bring-up evidence and the empty protection table.
- `docs/engineering/08_v1_plan_hld.md`: the V1 plan and its status table.
