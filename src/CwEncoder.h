#pragma once

#include <string>
#include <vector>

// International Morse at a fixed 30 WPM (PARIS standard: 50 units/word, 40 ms dot).
// Keying envelope uses raised-cosine edges of kEdgeSeconds to limit key clicks.
namespace cw {

constexpr double kWpm = 30.0;
constexpr double kDotSeconds = 1.2 / kWpm;   // 40 ms
constexpr double kEdgeSeconds = 0.005;
constexpr int kMaxTextChars = 80;

struct EncodeResult {
    bool ok = false;
    std::string normalized;
    std::string error;
    double durationSeconds = 0.0;
    int units = 0;   // 1 unit = one dot
};

// Upper-case, single-spaced. Supports A-Z 0-9 and / ? . , = + -
EncodeResult plan(const std::string& text);

// Audio tone of amplitude 1 at toneHz, sampleRate. Leading/trailing silence is not added.
std::vector<float> synthesize(const std::string& normalized, double toneHz, int sampleRate);

}  // namespace cw
