#pragma once

#include <array>
#include <cstdint>
#include <string>

// FT8 transmit encoder following the WSJT-X FT8 protocol (QEX 2020 paper,
// "The FT4 and FT8 Communication Protocols"): 77-bit source message,
// CRC-14, (174,91) LDPC, 3-bit Gray map, 8-FSK with three 7x7 Costas arrays.
namespace ft8 {

constexpr int kNumSymbols = 79;
constexpr int kNumDataSymbols = 58;
constexpr double kSymbolSeconds = 0.160;   // 6.25 baud
constexpr double kToneSpacingHz = 6.25;
constexpr double kTxSeconds = kNumSymbols * kSymbolSeconds;  // 12.64 s
constexpr double kSlotSeconds = 15.0;
constexpr double kTxStartInSlot = 0.5;     // WSJT-X starts FT8 TX 0.5 s into the slot

using Payload = std::array<uint8_t, 10>;   // 77 bits, MSB first, last 3 bits zero
using Tones = std::array<uint8_t, kNumSymbols>;

enum class MessageKind { Standard, FreeText };

struct EncodeResult {
    bool ok = false;
    MessageKind kind = MessageKind::Standard;
    std::string normalized;   // upper-case, single-spaced text that was encoded
    std::string error;
    Payload payload{};
    Tones tones{};
};

// Packs and encodes a message. Supported:
//   CQ <call> <grid4>            e.g. "CQ G0TTV JO02"
//   CQ <DX|nnn|abcd> <call> <grid4>
//   <call> <call> [grid4 | +dd | -dd | R+dd | R-dd | RRR | RR73 | 73]
//   free text up to 13 characters from " 0-9A-Z+-./?"
// Standard calls may carry /P or /R. Compound/non-standard calls are rejected.
EncodeResult encodeMessage(const std::string& text);

// 77-bit payload -> 79 channel tones (0..7).
Tones encodePayload(const Payload& payload);

// (174,91) LDPC: 91-bit message a91 (CRC already appended, 12 bytes MSB first) -> 22-byte codeword.
using Codeword = std::array<uint8_t, 22>;
Codeword codeword174(const uint8_t a91[12]);

// CRC-14 (polynomial 0x2757) over the first numBits bits of bytes, MSB first.
uint16_t crc14(const uint8_t* bytes, int numBits);

std::string tonesToString(const Tones& tones);

}  // namespace ft8
