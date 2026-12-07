# HackRF QO-100 FT8 Beacon

Linux GTK 3 app that turns a [HackRF One](https://greatscottgadgets.com/hackrf/)
into a multi-mode beacon for the QO-100 (Es'hail-2) narrowband transponder
uplink at 2.4 GHz.

This tree is the Linux build, version 1.4.2. Binary names stay
`qo100-ft8-beacon` and `qo100-ft8-selftest`.

Written for Matthew Benton, G0TTV, JO02, UK. The first-run messages use that
callsign and locator. Change them to your own before you transmit.

Modes: FT8, FT4, FT2, JTTY, CW (30 WPM) and RTTY. Each mode can be switched
on or off and has its own editable USB dial frequency and audio offset. A
separate watchdog thread forces the HackRF off if a transmission overruns
the cutoff. Settings are saved in `~/.config/qo100-ft8-beacon/settings.ini`.

Deeper notes: [architecture](docs/architecture.md),
[FT8 / FT4 / FT2 encoding](docs/ft8-encoding.md),
[configuration](docs/configuration.md).

## Hardware

- A HackRF One, plugged in over USB
- A 2.4 GHz QO-100 uplink chain (filter, power amplifier, feed and dish)
  if you intend to go on air — drive level, filtering and clean emissions
  are your responsibility
- A dummy load or attenuator for the first runs (strongly recommended)
- A PC clock held to better than 0.5 s for the slotted modes (FT8, FT4, FT2)

The HackRF alone produces only a few milliwatts. This program only drives
the HackRF at that low level.

## Dependencies

On MX Linux, Debian or Ubuntu:

```bash
sudo apt install build-essential cmake pkg-config libgtk-3-dev \
                 libhackrf-dev libusb-1.0-0-dev hackrf
```

`hackrf` is the tools and udev rules package. It is not required to
compile, but you want it so `hackrf_info` works and the device is
usable without root.

Optional, for slotted-mode timing:

```bash
sudo apt install chrony
```

## Build

From this directory, either:

```bash
mkdir build && cd build && cmake .. && make
```

or simply:

```bash
make
```

Then run the optional self-test (no HackRF needed):

```bash
./qo100-ft8-selftest          # after `make`
./build/qo100-ft8-selftest    # after the CMake build
```

The self-test checks the encoders, USB / filter chain, bandplan helpers,
LO leakage placement and the TX watchdog. It writes `selftest_audio.wav`
in the current directory.

This tree was built and self-tested on Debian 13 (GCC 14, GTK 3.24,
libhackrf 0.9) without a HackRF attached. It has not yet been run on
MX Linux or with a real HackRF.

## Usage

There is no command-line interface of its own. The GUI is started with:

```bash
./qo100-ft8-beacon            # after `make`
./build/qo100-ft8-beacon      # after the CMake build
```

GTK may still accept its usual arguments (for example `--display`).

1. Click **Find HackRF**. If it is not found, see [Troubleshooting](#troubleshooting).
2. Set your own callsign and locator in the message boxes (see below).
3. Enable the modes you want. Only FT8 is on at first start.
4. Check dial, offset, TX VGA, Power, interval, slot (even / odd / any)
   and the TX cutoff.
5. Leave **LO offset 300 kHz** on. Start is refused if it is off.
6. Click **Start** and confirm. Enabled modes are sent one after another
   in one cycle, then the cycle repeats every Interval minutes (1–30,
   default 5).
7. **Stop** ends the beacon. Closing the window, Ctrl+C and SIGTERM also
   force TX off.
8. **Save test WAV** writes a 12 kHz USB-audio WAV of the previewed mode,
   which you can open in WSJT-X before going on air.

Gain and interval can be changed while running; other settings are locked
until you stop. The **Power** slider is baked into the next burst, so it
is also locked while running.

The 3D spectrogram (Cairo, no GPU) has TX RF and Audio tabs. It shows a
preview before the first transmission, LIVE while on air, then the last
transmission frozen until the next one. Drag to rotate, scroll to zoom,
double-click to reset the camera.

### Callsign and locator

G0TTV and JO02 are the built-in defaults only. They appear in:

- the FT message, default `CQ G0TTV JO02` (used by FT8, FT4 and FT2)
- the text message, default `CQ CQ DE G0TTV G0TTV JO02 K` (used by CW,
  RTTY and JTTY)
- the window title

Edit the two message boxes in the app to your own call and locator (or
other legal text). The values are saved in `settings.ini` and reloaded
next time. Standard FT8 / FT4 / FT2 messages look like `CQ M0ABC IO91`.
Compound or non-standard calls are rejected by the FT encoder; use the
13-character free-text form if you need it. You do not need to rebuild
the program.

Do not transmit with someone else's callsign.

## Frequencies and timing

Default USB dial frequencies follow the
[AMSAT-DL QO-100 NB Transponder Bandplan](https://amsat-dl.org/en/p4-a-nb-transponder-bandplan-and-operating-guidelines/).
Uplink = downlink − 8089.500 MHz. The on-air tone is dial + audio offset.
Every frequency and offset is editable.

| Mode | Default dial | Default offset | Notes |
| ---- | ------------ | -------------- | ----- |
| CW   | 2 400 020 000 Hz | 700 Hz  | CW-only 2400.005–2400.040 |
| FT8  | 2 400 040 000 Hz | 1900 Hz | digi ≤500 Hz, 2400.040–2400.080 |
| FT4  | 2 400 050 000 Hz | 1900 Hz | same segment |
| FT2  | 2 400 060 000 Hz | 1900 Hz | same segment |
| JTTY | 2 400 070 000 Hz | 1500 Hz | same segment |
| RTTY | 2 400 075 000 Hz | 1900 Hz | same segment; 170 Hz shift |

Start is refused if an enabled mode's occupied on-air span (dial + offset
± the occupied tones or RTTY shift, plus a 25 Hz skirt) touches a no-go
zone or a segment that does not allow that mode. A rejected frequency is
shown in red, with a short reason such as `FT4: middle beacon guard`.

No-TX (uplink):

- 2400.000–2400.005  lower beacon + guard
- 2400.245–2400.255  middle PSK beacon + guards
- 2400.350–2400.3575 broadcast + guards
- 2400.3575–2400.365 emergency + guards
- 2400.490–2400.497  multimedia beacon + guards
- 2400.497–2400.500  upper beacon

Allowed: CW in CW-only and mixed; FT8 / FT4 / FT2 / JTTY / RTTY in the
2400.040–2400.080 and 2400.080–2400.150 digi segments and in mixed
(2400.365–2400.490). SSB-only (2400.150–2400.245 and 2400.255–2400.350)
is refused for every beacon mode.

The LO offset does not change the wanted on-air frequency. See
[architecture](docs/architecture.md#lo-offset-and-leakage).

### Mode timing

| Mode | Modulation | Duration | Slot |
| ---- | ---------- | -------- | ---- |
| FT8  | 8-GFSK, 6.25 baud, 79 symbols | 12.64 s | 15 s, TX starts 0.5 s in |
| FT4  | 4-GFSK, 20.833 baud, 105 symbols, BT=1.0 | 5.04 s | 7.5 s |
| FT2  | same 105 FT4 symbols at 41.667 baud | 2.52 s | 3.75 s |
| JTTY | 4-GFSK 31.25 baud, TEXT5 frames | 1.888 s per frame; untimed | starts when free |
| CW   | 30 WPM (PARIS, 40 ms dot), 5 ms raised-cosine edges | depends on text | starts when free |
| RTTY | 45.45 baud, 170 Hz shift, ITA2, 1.5 stop bits, AFSK USB, mark/space centred on the offset (space high) | depends on text | starts when free |

Slotted modes wait for the next matching even, odd or any slot. CW, RTTY
and JTTY start as soon as the HackRF is free. Only one transmission runs
at a time. The cycle then repeats every Interval minutes, measured from
the start of the cycle.

The HackRF sample rate is 2 400 000 S/s.

### Power

**TX VGA** (0–47 dB, default 42) is the HackRF hardware gain and can be
changed while running. 42 dB is near the HackRF's maximum.

**Power** is a digital amplitude control, 0 to −30 dB, on top of VGA
(default 0 dB = full scale, peak 0.80 of int8). Use VGA to set PA drive,
then trim down with Power if needed.

**RF amp** is off by default. Leave it off unless your PA can take the
HackRF's amplified output.

## Safety and licensing

Transmit only if you hold a valid amateur licence and are permitted to
use the QO-100 uplink. In the UK that means following Ofcom and the
[RSGB](https://rsgb.org/) rules, including identification, power and
band-plan conditions. Check the current
[AMSAT-DL operating guidelines](https://amsat-dl.org/en/p4-a-nb-transponder-bandplan-and-operating-guidelines/)
as well.

Do the first runs into a dummy load. Check your PA drive level. Keep
the RF amp off unless your PA can take it. You are responsible for
uplink power, any amplifier, and filtering (including keeping
out-of-band and spurious energy under control). Keep your downlink
below the QO-100 beacons (LEILA).

A separate watchdog thread still forces TX off if the HackRF stays on
air longer than **TX cutoff** (5–60 s, default 15 s). The limit must
cover pre-roll + the message + tail + a short margin; if a long CW,
RTTY or JTTY message needs more, raise the cutoff or the app will
refuse to start that mode. The hard maximum is 60 s. If the status
shows **TX WATCHDOG TRIPPED**, TX is off and nothing starts again
until you click Start. **UNPLUG HACKRF** means the app could not
confirm TX off — unplug the USB cable and switch the PA off.

This software is provided as-is, with no warranty. See [LICENSE](LICENSE)
and [THIRD_PARTY.md](THIRD_PARTY.md).

## Troubleshooting

**Find HackRF says not found.** The `hackrf` package installs the udev
rule. Run `sudo usermod -aG plugdev $USER`, log out and in, and replug
the HackRF. `hackrf_info` in a terminal should list it.

**Start is refused, frequency in red.** The occupied span is in a no-go
zone or the wrong segment for that mode. Read the reason next to the
row and move the dial or offset.

**Start is refused: LO offset off, or LO leak inside transponder.**
Leave LO offset on. For a mixed-segment dial near the top of the
transponder the app should pick the high side automatically; if neither
side is clear, choose a different dial.

**Slotted modes miss the slot, or decoders show a large DT.** Sync the
PC clock (`sudo apt install chrony`) to better than 0.5 s.

**Watchdog tripped.** TX has been forced off. Check the HackRF, USB
cable and PA, then click Start only when you are ready. If you see
UNPLUG HACKRF, unplug it and restart the app.

**Long CW / RTTY / JTTY will not start.** Raise TX cutoff so it covers
the message, up to 60 s, or shorten the text.

## Credits

- Station defaults and Linux application: Matthew Benton, G0TTV, JO02
- FT4 and FT8 protocols: Steve Franke, Bill Somerville and Joe Taylor,
  *QEX* July/August 2020; WSJT-X public reference
- Encoder table layout and packing approach: Karlis Goba,
  [ft8_lib](https://github.com/kgoba/ft8_lib) (MIT)
- FT2 symbol-rate note: IU8LMC / Decodium `ERRATA_FT2_MODULATION`
- JTTY TEXT5: published protocol at <https://jttyaf.app/jtty>
- HackRF library: Great Scott Gadgets, libhackrf
- Bandplan: AMSAT-DL

## Licence

The project code in this repository is drafted under the MIT Licence
(see [LICENSE](LICENSE)). Please confirm that choice before you publish;
the reasons are in the note at the top of [CHANGELOG.md](CHANGELOG.md)
and in [THIRD_PARTY.md](THIRD_PARTY.md).
