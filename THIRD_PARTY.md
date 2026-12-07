# Third-party notices

This is the Linux build of HackRF QO-100 FT8 Beacon. It does not vendor
third-party source trees. The notices below cover protocol constants in
this repository and the libraries the binary links at build and run time.

## 1. libhackrf (system library, not shipped here)

The app links `libhackrf` dynamically (`pkg-config libhackrf`; typically
the `libhackrf-dev` package). Upstream `hackrf.h` and `hackrf.c` carry a
BSD 3-clause licence:

Copyright (c) 2012-2026 Great Scott Gadgets
Copyright (c) 2012, Jared Boone
Copyright (c) 2013, Benjamin Vernoux

All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

- Redistributions of source code must retain the above copyright notice,
  this list of conditions and the following disclaimer.
- Redistributions in binary form must reproduce the above copyright
  notice, this list of conditions and the following disclaimer in the
  documentation and/or other materials provided with the distribution.
- Neither the name of Great Scott Gadgets nor the names of its
  contributors may be used to endorse or promote products derived from
  this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

The wider HackRF project (firmware and some tools) is GPL. This
application does not include that code. It only links libhackrf.

Note: the Debian `libhackrf0` copyright file groups `host/*` as GPL-2+.
That is broader than the BSD notice in the upstream libhackrf sources.
The recommendation in `LICENSE` follows the upstream BSD text.

## 2. FT8 / FT4 protocol constants (`src/Ft8Encoder.cpp`, `src/Ft4Encoder.cpp`)

The (174,91) LDPC generator matrix, Costas arrays, Gray map and CRC-14
polynomial are protocol facts from the published FT4 and FT8
specification:

- Steve Franke, Bill Somerville and Joe Taylor, "The FT4 and FT8
  Communication Protocols", *QEX* July/August 2020
- WSJT-X public `generator.dat` reference

The table layout and packing approach follow [kgoba/ft8_lib](https://github.com/kgoba/ft8_lib)
(MIT Licence, Copyright (c) 2018 Karlis Goba). The generator rows were
checked bit for bit against WSJT-X's public `generator.dat`. FT4 tones
were checked against `ft8_lib` `ft4_encode` on the same 77-bit payload.

This repository does not include WSJT-X source (GPL).

MIT licence (ft8_lib):

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to
the following conditions: The above copyright notice and this permission
notice shall be included in all copies or substantial portions of the
Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
KIND.

## 3. FT2 symbol rate

FT2 uses the same 105 FT4 symbols at twice the baud rate, following
IU8LMC/Decodium `ERRATA_FT2_MODULATION` (FT4 with NSPS 288 instead of
576).

## 4. JTTY TEXT5 frames (`src/JttyEncoder.cpp`)

JTTY is the WSJT-X 3.2+ keyboard mode. The TEXT5 alphabet and frame
layout follow the published description at
<https://jttyaf.app/jtty>. Frame structure and sync are self-tested;
end-to-end decode in WSJT-X has not been confirmed here.

## 5. GTK 3 and libusb (system libraries, not shipped here)

The GUI links GTK 3 (`gtk+-3.0`, typically LGPL-2.1-or-later) and, via
libhackrf, libusb-1.0 (typically LGPL-2.1-or-later). Both are loaded as
shared libraries from the system.
