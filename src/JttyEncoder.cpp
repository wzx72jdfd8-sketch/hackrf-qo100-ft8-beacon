#include "JttyEncoder.h"

#include <cctype>
#include <cstring>

namespace jtty {
namespace {

// 64-character TEXT5 alphabet (jttyaf / WSJT-X jtty_source_codec ALPHABET).
constexpr const char* kAlphabet = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ +-./?!\"#$%,&*()_'=[]{}<>|:;";

int alphaIndex(char c)
{
    for (int i = 0; kAlphabet[i]; ++i)
        if (kAlphabet[i] == c) return i;
    return -1;
}

std::string normalize(const std::string& text)
{
    std::string out;
    bool space = false;
    for (char ch : text) {
        char c = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        if (c == ' ') {
            space = !out.empty();
            continue;
        }
        if (space) { out.push_back(' '); space = false; }
        out.push_back(c);
    }
    return out;
}

// CRC-12, poly 0x80F, init 0, no reflect, no xorout, over exactly 34 payload bits
// (MSB first). Standard width-flush (12 zero bits) then the 12-bit remainder is appended.
uint16_t crc12(uint64_t payload34)
{
    constexpr uint16_t poly = 0x80F;
    uint16_t rem = 0;
    for (int i = 0; i < 34 + 12; ++i) {
        const int bit = (i < 34) ? static_cast<int>((payload34 >> (33 - i)) & 1) : 0;
        const bool msb = (rem & 0x800) != 0;
        rem = static_cast<uint16_t>((rem << 1) & 0xFFF);
        if (msb ^ (bit != 0)) rem ^= poly;
    }
    return rem & 0xFFF;
}

int parity(uint32_t x)
{
    x ^= x >> 16;
    x ^= x >> 8;
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return static_cast<int>(x & 1);
}

// Tail-biting K=10 r=1/2, generators 1167/1545 octal, LSB = newest bit.
// 46 information bits (MSB first) -> 46 4-ary Gray-coded symbols.
void encodeTbcc(const int bits46[46], uint8_t symbols[46])
{
    constexpr uint32_t g0 = 01167;   // 1167 octal
    constexpr uint32_t g1 = 01545;   // 1545 octal
    uint32_t mem = 0;                // 9-bit memory, LSB = newest
    for (int i = 37; i <= 45; ++i) mem = ((mem << 1) | static_cast<uint32_t>(bits46[i])) & 0x1FF;
    for (int i = 0; i < 46; ++i) {
        const uint32_t state = ((mem << 1) | static_cast<uint32_t>(bits46[i])) & 0x3FF;
        const int b0 = parity(state & g0);
        const int b1 = parity(state & g1);
        // Gray: 00->0, 01->1, 11->2, 10->3
        symbols[i] = static_cast<uint8_t>((b0 << 1) | (b0 ^ b1));
        mem = state & 0x1FF;
    }
}

// TEXT5 32-bit source word: i2=3 in bits 31-30, five 6-bit characters in bits 29-0
// (leftmost character in bits 29-24).
uint32_t packText5(const char chars[5], std::string& error)
{
    uint32_t w = 3u << 30;
    for (int i = 0; i < 5; ++i) {
        const int id = alphaIndex(chars[i]);
        if (id < 0) {
            error = std::string("unsupported JTTY character: ") + chars[i];
            return 0;
        }
        w |= static_cast<uint32_t>(id) << (24 - 6 * i);
    }
    return w;
}

void packFrame(uint32_t source32, bool eom, uint8_t tones[kSymbolsPerFrame])
{
    // 34-bit payload: 32 source bits, reserved 0, EOM.
    const uint64_t payload34 = (static_cast<uint64_t>(source32) << 2) | (eom ? 1ull : 0ull);
    const uint16_t crc = crc12(payload34);
    const uint64_t word46 = (payload34 << 12) | crc;
    int bits[46];
    for (int i = 0; i < 46; ++i) bits[i] = static_cast<int>((word46 >> (45 - i)) & 1);
    uint8_t data[46];
    encodeTbcc(bits, data);
    for (int i = 0; i < kSyncSymbols; ++i) tones[i] = kSync[i];
    for (int i = 0; i < kDataSymbols; ++i) tones[kSyncSymbols + i] = data[i];
}

}  // namespace

EncodeResult encodeMessage(const std::string& text)
{
    EncodeResult r;
    r.normalized = normalize(text);
    if (r.normalized.empty()) { r.error = "message is empty"; return r; }
    if (static_cast<int>(r.normalized.size()) > kMaxTextChars) {
        r.error = "JTTY message is limited to 80 characters";
        return r;
    }
    const int n = static_cast<int>(r.normalized.size());
    r.frames = (n + 4) / 5;
    r.tones.resize(static_cast<size_t>(r.frames) * kSymbolsPerFrame);
    for (int f = 0; f < r.frames; ++f) {
        char chunk[5] = {' ', ' ', ' ', ' ', ' '};
        for (int i = 0; i < 5; ++i) {
            const int k = f * 5 + i;
            if (k < n) chunk[i] = r.normalized[static_cast<size_t>(k)];
        }
        const uint32_t w = packText5(chunk, r.error);
        if (!r.error.empty()) { r.tones.clear(); r.frames = 0; return r; }
        packFrame(w, f + 1 == r.frames, r.tones.data() + static_cast<size_t>(f) * kSymbolsPerFrame);
    }
    r.durationSeconds = r.frames * kFrameSeconds;
    r.ok = true;
    return r;
}

}  // namespace jtty
