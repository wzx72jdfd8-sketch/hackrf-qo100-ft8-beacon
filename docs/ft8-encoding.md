# FT8, FT4 and FT2 encoding

The transmit encoders in this tree follow the published FT4 and FT8
protocols (Franke, Somerville and Taylor, *QEX* July/August 2020).
They do not include WSJT-X source. Table layout and packing follow
[kgoba/ft8_lib](https://github.com/kgoba/ft8_lib); the (174,91) LDPC
generator rows are bit-identical to the public WSJT-X `generator.dat`.

## FT8 (`src/Ft8Encoder.cpp`)

1. Pack the message into 77 bits (standard type-1, or 13-character free
   text from ` 0-9A-Z+-./?`).
2. Append CRC-14 (polynomial 0x2757).
3. Encode with the (174,91) LDPC code.
4. Gray-map 3-bit groups and insert three 7-symbol Costas arrays, giving
   79 tones (0–7).
5. Modulate as 8-GFSK, BT = 2, 6.25 baud, 0.160 s per symbol, 12.64 s
   in total. Tone spacing is 6.25 Hz. The lowest tone is at the audio
   offset.

Supported standard messages include:

- `CQ <call> <grid4>`, for example `CQ G0TTV JO02`
- `CQ <DX|nnn|abcd> <call> <grid4>`
- `<call> <call>` plus a grid, report, `RRR`, `RR73` or `73`

Standard calls may carry `/P` or `/R`. Compound or other non-standard
calls are rejected; use free text instead.

`qo100-ft8-selftest` checks that `CQ G0TTV JO02` packs as a standard
message and that the tones match a stored reference, originally
cross-checked against `ft8_lib` `gen_ft8`.

## FT4 (`src/Ft4Encoder.cpp`)

Payload packing is the same 77-bit FT8 message. FT4 then XORs those 77
bits with the published scrambling vector, appends CRC-14, applies the
same (174,91) LDPC, Gray-maps 2-bit groups, and inserts four 4-symbol
Costas arrays plus ramp symbols (105 tones, 0–3).

Modulation is 4-GFSK, BT = 1.0, 20.833 baud, 0.048 s per symbol, 5.04 s
in a 7.5 s slot. The self-test checks the `CQ G0TTV JO02` tone string
against `ft8_lib` `ft4_encode` on the same payload.

## FT2

FT2 uses that identical 105-symbol sequence. Only the baud rate
changes: 41.667 baud, 0.024 s per symbol, 2.52 s in a 3.75 s slot,
following IU8LMC/Decodium `ERRATA_FT2_MODULATION` (FT4 with NSPS 288
instead of 576). Some marketing pages disagree on the symbol count;
this build follows that errata.

## Other modes, briefly

JTTY, CW and RTTY do not use the 77-bit FT packing. JTTY sends TEXT5
frames (5 characters, 4-GFSK at 31.25 baud) from the published
protocol. CW is 30 WPM Morse. RTTY is 45.45 baud ITA2 with a 170 Hz
shift. Their message text comes from the separate text box, not the
FT message box.
