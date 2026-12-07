# HackRF QO-100 FT8 Beacon

## Changelog

All dates below are taken from the release zip contents (2026). Entries
are summarised from those READMEs; nothing here is invented. Versions
1.0.0–1.2.0 were Windows only. Linux begins at 1.3.0. This repository
is the Linux tree at 1.4.2.

Licence for this repository is drafted as MIT (see LICENSE). Please
confirm that choice before publishing. It is compatible with libhackrf's
upstream BSD 3-clause licence and with the MIT ft8_lib notices; GTK 3
and libusb are linked as system shared libraries (LGPL). Details are in
THIRD_PARTY.md.

## 1.4.2 — 2026-11-13 (Linux)

- LO offset is now "300 kHz", not a fixed low side. The HackRF is placed
  300 kHz below or above the dial so the residual carrier and the USB
  image stay outside the NB transponder (plus a 10 kHz margin). Low-side
  is used when it is clear; otherwise high-side. The defaults all use
  low-side. A mixed-segment dial at 2400.400 MHz uses high-side. If
  neither side would be clear, Start is refused (`LO leak inside
  transponder`).
- Turning LO offset off is for preview and test WAV only: Start is
  refused (`LO offset off: carrier at the dial`).
- Theme is System (default), Dark or Light. System follows the desktop
  (GTK theme name, including Xfce `Net/ThemeName` on MX,
  `gtk-application-prefer-dark-theme`, `GTK_THEME`, and GNOME
  color-scheme) and updates if the desktop theme changes. Dark and Light
  pin Adwaita. Saved as `ui/theme=` in `settings.ini`; an older
  `ui/dark=0/1` value is treated as Light/Dark.

## 1.4.1 — 2026-11-13 (Linux)

- Start is refused if an enabled mode's occupied on-air span (dial +
  offset ± occupied tones or RTTY shift, plus a 25 Hz skirt) touches a
  no-go zone or a segment that does not allow that mode. Rejected
  frequencies are shown in red, with a short reason such as
  `FT4: middle beacon guard`.
- Documented no-TX and allowed segments from the AMSAT-DL NB bandplan
  (replacing the earlier hard passband of 2400.005–2400.490 MHz only).
- Documented LO leakage for the then-fixed −300 kHz offset.

## 1.4.0 — 2026-11-13 (Linux)

Multi-mode Linux app (still GTK 3), with the same safety engine as 1.3.0.

- Modes: FT8, FT4, FT2, JTTY, CW (30 WPM) and RTTY. Each mode has its
  own enable switch, dial and audio offset. Only FT8 is enabled on a
  first start.
- Enabled modes are sent one after another in one cycle; slotted modes
  wait for the next matching slot, CW / RTTY / JTTY start when the
  HackRF is free. The cycle repeats every Interval minutes (1–30,
  default 5).
- TX cutoff slider is 5–60 s (default 15 s), so longer CW / RTTY / JTTY
  messages can be covered. The app refuses to start a mode whose
  message will not fit.
- **Power** slider: digital amplitude 0 to −30 dB on top of TX VGA
  (default 0 dB).
- The 2D waterfall is replaced by a software-rendered 3D spectrogram
  (Cairo, no GPU), with TX RF and Audio tabs, preview / LIVE / frozen
  last TX.

## 1.3.0 — 2026-11-06 (Windows and first Linux port)

- Independent TX watchdog thread: if the HackRF is on air longer than
  the cutoff, TX VGA is set to 0 dB, the RF amp is switched off, and
  `hackrf_stop_tx` is called (then `hackrf_reset` if that does not
  return). Status shows `TX WATCHDOG TRIPPED`, or `UNPLUG HACKRF` if
  TX off could not be confirmed.
- Extra guards: USB callback cap, beacon-thread soft limit, no
  overlapping transmissions, and the same hard TX-off path on Stop,
  window close, Ctrl+C, SIGTERM and crashes.
- Linux: first GTK 3 port of the same engine (full FT8 encoder, USB
  audio filter, 2.4 MS/s, LO offset, 1–30 min interval, even / odd /
  any slot, settings.ini, dark mode, 2D waterfall). Defaults: `CQ G0TTV
  JO02`, offset 1900 Hz, TX VGA 42 dB, amp off, 5 min, TX cutoff 15 s
  (then 14–20 s on the slider).

Windows-only notes in the 1.3.0 README (taskbar flash, warning sound,
DPI, registry theme key) apply to the Win32 app, not this tree.

## 1.2.0 — 2026-11-06 (Windows)

- The 3D FFT freezes at the end of every transmission (320 rows,
  12.8 s) until the next TX, labelled last TX or preview as appropriate.
- Header and footer bands on the 3D view, so labels no longer overlap
  the plot.
- Freely resizable layout, scrolling settings column, per-monitor DPI.
- Dark mode at first start follows Windows; the button choice is
  remembered.
- New defaults: TX VGA 42 dB (was 20) and audio offset 1900 Hz (was
  1500).

## 1.1.0 — 2026-11-06 (Windows)

- GPU 3D FFT view (Direct3D 11) with TX RF and Audio tabs.
- Dark mode button, remembered in the registry.
- Resizable window; light-mode text made readable.

The 1.1.0 README states that everything from 1.0.0 was unchanged
(encoder, USB/filter, 2.4 MS/s, interval, slots, LO offset, safety,
dynamic `hackrf.dll` load).

## 1.0.0 — 2026-11-06 (Windows)

First public Windows 11 app (Win32, C++17): full FT8 encoder, USB
analytic audio with a Kaiser filter of offset ±100 Hz, interpolation to
2 400 000 S/s signed 8-bit I/Q, one FT8 frame per 1–30 minute interval
(default 5) in even, odd or any 15 s slots, starting 0.5 s into the
slot. Default message `CQ G0TTV JO02`, dial 2 400 040 000 Hz USB.
`hackrf.dll` loaded at run time.
