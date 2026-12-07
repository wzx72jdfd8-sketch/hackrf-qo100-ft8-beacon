#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// JTTY (WSJT-X 3.2+ keyboard mode) TEXT5 frames, from the published protocol
// description at https://jttyaf.app/jtty (waveform, frame, CRC-12, TBCC, Gray map,
// TEXT5 packing). Transmissions are untimed; each frame is 59 symbols / 1.888 s.
// This encoder only produces TEXT5 free-text frames (5 characters each), which is
// what a beacon CQ needs. Structured contest atoms are not required here.
namespace jtty {

constexpr int kSymbolsPerFrame = 59;     // 13 sync + 46 data
constexpr int kSyncSymbols = 13;
constexpr int kDataSymbols = 46;
constexpr double kBaud = 31.25;
constexpr double kSymbolSeconds = 1.0 / kBaud;   // 32 ms
constexpr double kFrameSeconds = kSymbolsPerFrame * kSymbolSeconds;   // 1.888 s
constexpr double kToneSpacingHz = 31.25;
constexpr double kGfskBt = 2.0;
constexpr int kRampSamples = 48;         // raised-cosine at the start and end of a TX, not per frame
constexpr int kMaxTextChars = 80;

constexpr uint8_t kSync[kSyncSymbols] = {0, 2, 2, 3, 0, 0, 3, 2, 1, 3, 1, 2, 0};

struct EncodeResult {
    bool ok = false;
    std::string normalized;
    std::string error;
    int frames = 0;
    double durationSeconds = 0.0;
    std::vector<uint8_t> tones;   // frames * 59 tones, values 0..3
};

EncodeResult encodeMessage(const std::string& text);

}  // namespace jtty
