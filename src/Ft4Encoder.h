#pragma once

#include "Ft8Encoder.h"

#include <array>
#include <cstdint>
#include <string>

// FT4 / FT2 tone encoder. Payload packing is the same 77-bit FT8 message.
// FT4 then XORs the 77 bits with the published scrambling vector, appends CRC-14,
// applies the same (174,91) LDPC, Gray-maps 2-bit groups, and inserts four 4-symbol
// Costas arrays plus ramp symbols (WSJT-X / kgoba/ft8_lib, QEX 2020).
// FT2 uses the identical 105-symbol sequence; only the baud rate changes
// (IU8LMC/Decodium ERRATA_FT2_MODULATION: FT4 with NSPS 288 instead of 576).
namespace ft4 {

constexpr int kNumSymbols = 105;
constexpr int kNumDataSymbols = 87;
constexpr double kSymbolSeconds = 0.048;            // 20.833... baud
constexpr double kToneSpacingHz = 1.0 / kSymbolSeconds;
constexpr double kTxSeconds = kNumSymbols * kSymbolSeconds;   // 5.04 s
constexpr double kSlotSeconds = 7.5;
constexpr double kGfskBt = 1.0;

constexpr double kFt2SymbolSeconds = 0.024;         // 41.666... baud
constexpr double kFt2ToneSpacingHz = 1.0 / kFt2SymbolSeconds;
constexpr double kFt2TxSeconds = kNumSymbols * kFt2SymbolSeconds;   // 2.52 s
constexpr double kFt2SlotSeconds = 3.75;
constexpr double kFt2GfskBt = 1.0;

using Tones = std::array<uint8_t, kNumSymbols>;

struct EncodeResult {
    bool ok = false;
    ft8::MessageKind kind = ft8::MessageKind::Standard;
    std::string normalized;
    std::string error;
    ft8::Payload payload{};   // 77-bit source (before FT4 scramble)
    Tones tones{};
};

EncodeResult encodeMessage(const std::string& text);
Tones encodePayload(const ft8::Payload& payload);
std::string tonesToString(const Tones& tones);

}  // namespace ft4
