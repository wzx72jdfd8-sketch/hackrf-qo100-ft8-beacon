# Architecture

HackRF QO-100 FT8 Beacon (Linux v1.4.2) splits into a GTK 3 front end
(`src/main.cpp`) and a transmit engine (`src/Beacon.cpp`) that talks to
the HackRF through `src/HackRfTx.cpp`. Encoding and DSP do not depend on
the radio, which is why `qo100-ft8-selftest` can run without one.

## Signal path

For each enabled mode the engine builds one burst (`src/ModeBurst.cpp`):

1. The mode encoder produces tones or a keying plan (FT8, FT4 / FT2, JTTY,
   CW or RTTY).
2. Audio is synthesised at 12 kHz. For the FSK modes this is continuous-phase
   GFSK with the lowest tone at the audio offset. CW is a tone at the
   offset with raised-cosine edges. RTTY is AFSK centred on the offset.
3. A complex Kaiser FIR, shifted up to the filter centre, keeps only a
   narrow passband around the occupied tones and at the same time forms
   the analytic USB signal: I is the filtered audio, Q is its Hilbert
   transform. Nothing below the dial is transmitted (true USB).
4. Three polyphase Kaiser FIR interpolators take 12 kHz → 60 kHz → 300 kHz
   → 2.4 MHz (×5, ×5, ×8, 100 dB image rejection each).
5. A digital IF shift of ±300 kHz is applied when LO offset is on, then
   the samples are converted to signed 8-bit I/Q with TPDF dither, peaked
   at 0.80 of full scale at 0 dB Power.

The HackRF is tuned to `dial − ifShift`, so the wanted USB tone stays at
dial + offset. See [LO offset](#lo-offset-and-leakage).

## Scheduling

`BeaconEngine` prepares every enabled mode, then walks the queue in
order. Only one transmission is on air at a time. After a burst it
waits `kInterModeGapSeconds` (0.5 s).

- FT8, FT4 and FT2 wait for the next matching UTC slot (even, odd or
  any) and start 0.5 s into that slot, as WSJT-X does.
- CW, RTTY and JTTY start as soon as the HackRF is free.

When the queue is finished, the engine waits until Interval minutes
have passed since the start of the cycle, then repeats. Start is
ignored while a cycle is running; the engine also refuses to start
if anything is still flagged on air.

## TX watchdog

`src/TxWatchdog.cpp` runs on its own thread. The wall-clock timer
starts just before `hackrf_start_tx` and stops when `hackrf_stop_tx`
has returned. The thread takes no lock shared with the TX path or the
UI.

If the on-air time exceeds the cutoff it sets TX VGA to 0 dB, switches
the RF amp off, and stops TX. If libhackrf does not return in time, it
calls `hackrf_reset`. If that still cannot confirm TX off, the UI shows
UNPLUG HACKRF and Start is refused until you restart.

The USB callback also refuses to feed more than the cutoff's worth of
samples. Closing the window, Ctrl+C, SIGTERM and a crash path all go
through the same hard TX-off sequence.

## LO offset and leakage

With LO offset on (required for Start), the residual carrier sits at
the HackRF LO and the USB image sits about 600 kHz away from the dial,
on the same side. The app chooses low-side (LO = dial − 300 kHz) when
both the carrier and the image fall outside 2400.000–2400.500 MHz plus
a 10 kHz margin; otherwise high-side (LO = dial + 300 kHz). Default
dials all use low-side. A mixed-segment dial at 2400.400 MHz uses
high-side. If neither side is clear, Start is refused.

Turning the offset off would put the carrier at the dial, inside the
transponder, so Start is refused. Preview and Save test WAV can still
run with it off.

## User interface

The window is built in `src/main.cpp`. A background preview worker
(`src/PreviewWorker.cpp`) builds the next spectrogram
(`src/Spectrum3D.cpp`, Cairo, capped at about 10 frames/s) without
blocking the UI. Settings are written to
`~/.config/qo100-ft8-beacon/settings.ini` whenever they change, and
reloaded at start. See [configuration](configuration.md).
