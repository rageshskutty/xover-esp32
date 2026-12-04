# ADR 0031: USB speaker input (UAC1, 48 kHz stereo 24-bit)

Status: Accepted. The maintainer asked on 2026-12-04: "go ahead with USB audio first, then config
drive", after asking whether "my laptop of iphone or android phone shall detect it a speaker".

## Context
- The ESP32-S3 has a full-speed USB OTG controller on the native USB port. Today that port is the
  USB Serial/JTAG console (ADR 0023 D10); both share one PHY, so only one can use it at a time.
- The DSP runs at 48 kHz from the audiosrc ring, which one producer task on core 0 fills, paced by
  the I2S RX clock (the DAC clock, ADR 0015). A second producer or a resampler would break R2 or
  cost CPU.
- Windows 10 and later, macOS, iOS (with a USB-C or Lightning camera adapter) and Android all have a
  built-in USB Audio Class 1 driver for full-speed devices. UAC2 on full speed is not supported by
  every host (older Windows, some Android); the TinyUSB `uac2_speaker_fb` example uses UAC1 at full
  speed for that reason and reports it tested on Windows, macOS and Linux.

## Decision
1. **Device class.** With `CONFIG_XOVER_USB_AUDIO` (default on in the product build, off in bring-up
   modes) the board enumerates as a UAC1 speaker "XOVER speaker": one input terminal (USB
   streaming), a feature unit with mute and volume (-60 to 0 dB in 1 dB steps, master and both
   channels), one output terminal (speaker). One alternate setting: 2 channels, 3-byte subframes,
   24-bit, 48 kHz only.
2. **Clocking.** Asynchronous isochronous OUT endpoint 0x01 with an explicit feedback endpoint 0x81.
   The feedback is TinyUSB's FIFO-count method: it keeps the software FIFO (12 packets, 3528 bytes)
   near half full (294 frames, about 6 ms). The FIFO is drained by the audiosrc producer at the DAC
   clock, so the host follows the DAC clock and no resampler is needed.
3. **Data path.** `audiosrc_set_pull(fn)` (new, atomic pointer, R2) lets the audiosrc producer replace
   each block of PCM1808 frames with frames from `fn` before they enter the ring. The I2S RX keeps
   running and keeps pacing. `xousb_pull` reads the FIFO, unpacks 24-bit little-endian samples to
   the ring's format (signed 24-bit, sign-extended in 32 bits, as the PCM1808 producer writes it;
   corrected in V2-10c, the code always did this), applies the host volume and mute with a 1000-frame
   (20.8 ms) ramp (S7) and fills any shortfall with silence. A gate waits for the FIFO to reach the
   half level before playing, and drops the excess at that point, so start-up latency is bounded.
   Everything runs on core 0; the DSP task on core 1 is unchanged (R1, R4).
4. **Source.** "usb" is source id 1 in the source list (ADR 0028 decision 3); it is available only
   when the USB stack started. Switching source goes through the existing engine stop, swap and
   ramp (S7); the pull function is changed only while the engine is stopped or muted.
5. **Console.** TinyUSB takes the PHY, so with `CONFIG_XOVER_USB_AUDIO` the serial console moves to
   UART0 (the boot-log and flashing port, "COM" on the DevKit). Commands and secret masking are
   unchanged. Bring-up builds keep the USB Serial/JTAG console.
6. **Dependency.** TinyUSB through the Espressif component `espressif/tinyusb`, pinned `==0.21.0~6`
   (MIT, X4, docs/licenses.md). The class drivers other than audio are disabled.
7. **USB ids.** Vendor and product id come from Kconfig (`XOVER_USB_VID`, `XOVER_USB_PID`). The
   defaults (0xCAFE, 0x4010) are development placeholders; a product needs an id the maintainer owns
   or is licensed to use (docs/questions.md Q33). The serial string is the Wi-Fi station MAC.
8. **Not used.** VBUS sensing (the board has no documented VBUS sense pin, S1); the device assumes it
   is bus-connected while running. Remote wake-up and high speed are not used.

## Consequences
- A phone or laptop sees "XOVER speaker" and can play to it when the source is set to USB. The
  protection stage and all output chains apply exactly as for the analog input (S5).
- The USB interrupt is not IRAM-safe, so USB audio may glitch briefly while flash is written
  (config commit, NVS writes). Playback recovers through the FIFO gate.
- Outbound network traffic is unchanged (X5): USB is not a network interface.
- Public header changes: `audiosrc.h` (`audiosrc_pull_fn`, `audiosrc_set_pull`), `xosrc.h`
  (`XOSRC_ID_USB`, `xosrc_set_usb_available`) and the new `xousb.h` and `usbpcm.h`; docs/api.md
  is updated in the same PR (C5).
- V2-10b (USB config drive) will add a mass-storage interface to the same TinyUSB device.
