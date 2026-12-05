# ADR 0039: USB config drive

Status: Accepted 2026-12-05 (V2-10b; agent under the maintainer's autonomy grant, open points in
docs/questions.md Q42). It extends ADR 0031 (USB speaker) and reuses the configuration lifecycle of
ADR 0023 (D6 apply, commit) and the protection lock of ADR 0014 section 6 (S4).

## Context
- Maintainer, 2026-12-04: "can we copy the json to the file system using usb if i connect it to
  laptop and configure esp32". The USB port already enumerates as a UAC1 speaker (ADR 0031).
- A configuration document is at most 32 KB (`XOAPP_DOC_MAX`, ADR 0023 D5). Network uploads go
  through `xoapp_apply` (validation in `XOCFG_MODE_NETWORK`: the protection block must equal the
  committed one, else `E_PROTECT_LOCKED`) and `xoapp_commit`.
- Internal RAM is short (ADR 0038 decision 5); the board has 8 MB PSRAM (Q37).

## Decision
1. **A second USB function.** The same TinyUSB device gets a bulk-only mass-storage interface
   (interface 2, endpoints 0x02 OUT and 0x82 IN, 64 bytes, string "XOVER config drive") after the
   two audio interfaces. Kconfig `XOVER_USB_CONFIG_DRIVE` (default y, product build only, depends
   on `XOVER_USB_AUDIO`) adds it. `bcdDevice` goes from 1.00 to 1.01 so Windows binds the new
   interface instead of reusing its cached speaker-only entry.
2. **The volume is a RAM disk built by the device.** 384 sectors of 512 bytes (192 KB), FAT12, label
   `XOVER`, in PSRAM (`EXT_RAM_BSS_ATTR`, core 0 only, never touched by the DSP task, R3). It holds
   `README.TXT`, `config.json` (the active configuration) and, after a change, `RESULT.TXT`. It is
   rebuilt from scratch at every publish, so nothing the host wrote survives; nothing is stored in
   flash except through the normal commit.
3. **Applied on eject.** The host copies a new `config.json` and ejects the drive (SCSI START STOP
   UNIT with LoEj = 1, Start = 0). From the eject the drive reports no medium. The app loop (core 0,
   outside the transaction lock) reads `config.json` with a bounded FAT12 reader (`cfgdisk`,
   pure C, host-tested; every value of the image is untrusted, X1, and every chain is bounded and
   loop-checked). If the file is byte-identical to the published one nothing happens. Otherwise the
   text (a leading UTF-8 BOM removed) goes through `xoapp_apply` exactly like `PUT /api/config`,
   and through `xoapp_commit` if that passed. Then the volume is rebuilt with the active
   configuration and `RESULT.TXT` ("Applied and saved as configuration N", or "Not applied: E_xxx.
   The device still runs the previous configuration.") and the medium is shown again with a
   UNIT ATTENTION (medium changed) so the host rereads it.
4. **Same safety as a network upload.** The drive uses `XOCFG_MODE_NETWORK`: the protection block
   must equal the committed one (`E_PROTECT_LOCKED` otherwise, S4); protection changes only in the
   admin window. The protection stage stays mandatory (S5). Apply runs the usual gain ramps (S7).
   A file over 32 KB is rejected before parsing (X3). Any USB failure leaves the running
   configuration untouched.
5. **No upload token over USB.** The drive needs the cable, a local physical connection, like the
   console, which already sets the token. The token keeps guarding the network (X2). Q42 asks the
   maintainer to confirm.
6. **Not done:** writes are not applied while the drive is mounted (only on eject), so a half-copied
   file is never applied; a cable pulled without eject discards the copy. No other files are read.

## Consequences
- The PSRAM cost is 192 KB for the volume and 32 KB for the copy-out buffer; internal RAM is
  unchanged apart from the TinyUSB MSC endpoint buffer (512 bytes).
- The drive and the speaker share the USB function; the drive's bulk traffic is small and only
  while the host reads or writes.
- Host tests: `test_cfgdisk` (format and read round trip for 1 byte to 32 KB, rewrites by a host
  with deleted entries, long names, directories, scattered chains, other FAT12 geometry, and
  corrupt images). The rejection of a changed protection block is the existing network path:
  `test_prot_lock`, `test_xocfg_validate`, `test_request_bounds` (S6).
