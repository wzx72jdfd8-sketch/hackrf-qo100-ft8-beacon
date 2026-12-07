#include "Ft4Encoder.h"

namespace ft4 {
namespace {

// Same 10-byte, MSB-first sequence as kgoba/ft8_lib kFT4_XOR_sequence / G4JNT.
constexpr uint8_t kXor[10] = {0x4A, 0x5E, 0x89, 0xB4, 0xB0, 0x8A, 0x79, 0x55, 0xBE, 0x28};
constexpr uint8_t kGray[4] = {0, 1, 3, 2};
constexpr uint8_t kCostas[4][4] = {
    {0, 1, 3, 2},
    {1, 0, 2, 3},
    {2, 3, 1, 0},
    {3, 2, 0, 1},
};

}  // namespace

Tones encodePayload(const ft8::Payload& payload)
{
    ft8::Payload xored{};
    for (int i = 0; i < 10; ++i) xored[i] = static_cast<uint8_t>(payload[i] ^ kXor[i]);

    uint8_t a91[12] = {};
    for (int i = 0; i < 10; ++i) a91[i] = xored[i];
    a91[9] &= 0xf8;
    const uint16_t crc = ft8::crc14(a91, 82);
    a91[9] |= static_cast<uint8_t>(crc >> 11);
    a91[10] = static_cast<uint8_t>(crc >> 3);
    a91[11] = static_cast<uint8_t>(crc << 5);

    // Reuse the FT8 LDPC by building the 174-bit codeword the same way as encodePayload,
    // then reading those bits with a 2-bit Gray map. We call encodePayload on a dummy
    // only for the codeword? No - FT8 encodePayload also inserts Costas. Rebuild here.
    // The generator table is private in Ft8Encoder.cpp, so compute tones by: take the
    // 91-bit a91 and... we need the LDPC. Easiest path: use a local copy of the
    // codeword construction. We'll expose a helper? To avoid duplicating the 83-row
    // table, derive the 174 bits from an FT8 tone encode of the *already CRC'd* stream
    // is messy because encodePayload CRC's again.
    //
    // Instead, extract 174 bits by walking a temporary FT8 tone encoding of a payload
    // that we cannot easily do. Duplicate a thin LDPC apply via ft8::encodePayload
    // on xored would double-CRC and not scramble correctly.
    //
    // The LDPC table stays in Ft8Encoder.cpp. Add ft8::ldpcCodeword? We'll implement
    // encodePayload here by calling a new ft8::codeword174. See Ft8Encoder.
    Tones tones{};
    const auto cw = ft8::codeword174(a91);
    int bit = 0;
    auto nextBit = [&]() { const int b = (cw[bit / 8] >> (7 - bit % 8)) & 1; ++bit; return b; };
    for (int k = 0; k < kNumSymbols; ++k) {
        if (k == 0 || k == 104) tones[k] = 0;
        else if (k >= 1 && k < 5) tones[k] = kCostas[0][k - 1];
        else if (k >= 34 && k < 38) tones[k] = kCostas[1][k - 34];
        else if (k >= 67 && k < 71) tones[k] = kCostas[2][k - 67];
        else if (k >= 100 && k < 104) tones[k] = kCostas[3][k - 100];
        else {
            const int v = (nextBit() << 1) | nextBit();
            tones[k] = kGray[v];
        }
    }
    return tones;
}

EncodeResult encodeMessage(const std::string& text)
{
    EncodeResult r;
    const auto src = ft8::encodeMessage(text);
    r.ok = src.ok;
    r.kind = src.kind;
    r.normalized = src.normalized;
    r.error = src.error;
    r.payload = src.payload;
    if (src.ok) r.tones = encodePayload(src.payload);
    return r;
}

std::string tonesToString(const Tones& tones)
{
    std::string s;
    s.reserve(kNumSymbols);
    for (uint8_t t : tones) s.push_back(static_cast<char>('0' + t));
    return s;
}

}  // namespace ft4
