#pragma once

#include <string>
#include <vector>

// Amateur RTTY: 45.45 baud (unit 22 ms), 170 Hz shift, ITA2 / Baudot, 1 start + 5 data
// (LSB first) + 1.5 stop bits, AFSK in USB. Mark/space are centred on toneCentreHz
// (space = centre + 85 Hz, mark = centre - 85 Hz; idle and stop bits are mark).
namespace rtty {

constexpr double kBaud = 500.0 / 11.0;          // 45.4545... 
constexpr double kUnitSeconds = 11.0 / 500.0;   // 22 ms
constexpr double kShiftHz = 170.0;
constexpr double kStopBits = 1.5;
constexpr double kEdgeSeconds = 0.005;          // raised-cosine freq blend, limits clicks
constexpr int kMaxTextChars = 80;

struct EncodeResult {
    bool ok = false;
    std::string normalized;
    std::string error;
    double durationSeconds = 0.0;
    int symbols = 0;   // number of 5-bit characters including LTRS/FIGS/CR/LF framing
};

EncodeResult plan(const std::string& text);

// Amplitude-1 AFSK at sampleRate. filter/USB wrapping is the caller's job.
std::vector<float> synthesize(const std::string& normalized, double toneCentreHz, int sampleRate);

}  // namespace rtty
