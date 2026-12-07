#include "RttyEncoder.h"

#include <cctype>
#include <cmath>
#include <cstdint>
#include <vector>

namespace rtty {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr uint8_t kLtrs = 0x1F;
constexpr uint8_t kFigs = 0x1B;
constexpr uint8_t kSpace = 0x04;
constexpr uint8_t kCr = 0x08;
constexpr uint8_t kLf = 0x02;

// ITA2 letter-shift codes, index = 5-bit value 0..31.
// Figures (international ITA2) for the same 5-bit values; 0 means "same as letters"
// for CR/LF/SPACE/LTRS/FIGS/blank.
const char kLetters[32] = {
    '\0', 'E', '\n', 'A', ' ', 'S', 'I', 'U',
    '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
    'T',  'Z', 'L',  'W', 'H', 'Y', 'P', 'Q',
    'O',  'B', 'G',  0x1B, 'M', 'X', 'V', 0x1F
};
const char kFigures[32] = {
    '\0', '3', '\n', '-', ' ', '\'', '8', '7',
    '\r', '$', '4',  0x07, ',', '!', ':', '(',
    '5',  '+', ')',  '2',  '#', '6', '0', '1',
    '9',  '?', '&',  0x1B, '.', '/', ';', 0x1F
};

int codeFor(char c, bool figs)
{
    const char* tab = figs ? kFigures : kLetters;
    for (int i = 0; i < 32; ++i) {
        if (tab[i] == c) return i;
    }
    return -1;
}

std::string normalize(const std::string& text)
{
    std::string out;
    bool space = false;
    for (char ch : text) {
        char c = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (c == '\t') c = ' ';
        if (c == '\n' || c == '\r') {
            // keep a single CR LF later via framing; treat as space here
            space = !out.empty();
            continue;
        }
        if (c == ' ') {
            space = !out.empty();
            continue;
        }
        if (space) { out.push_back(' '); space = false; }
        out.push_back(c);
    }
    return out;
}

// Build the 5-bit character stream, including LTRS/FIGS and CR/LF wrapping.
std::vector<uint8_t> bitstream(const std::string& normalized, std::string& error)
{
    std::vector<uint8_t> out;
    out.push_back(kLtrs);
    out.push_back(kLtrs);
    out.push_back(kCr);
    out.push_back(kLf);
    bool figs = false;
    for (char c : normalized) {
        int let = codeFor(c, false);
        int fig = codeFor(c, true);
        if (c == ' ') {
            out.push_back(kSpace);   // same in both shifts
            continue;
        }
        if (let >= 0 && (fig < 0 || !figs || let == fig)) {
            if (figs) { out.push_back(kLtrs); figs = false; }
            out.push_back(static_cast<uint8_t>(let));
            continue;
        }
        if (fig >= 0) {
            if (!figs) { out.push_back(kFigs); figs = true; }
            out.push_back(static_cast<uint8_t>(fig));
            continue;
        }
        error = std::string("unsupported RTTY character: ") + c;
        return {};
    }
    out.push_back(kCr);
    out.push_back(kLf);
    if (figs) out.push_back(kLtrs);
    out.push_back(kLtrs);
    return out;
}

}  // namespace

EncodeResult plan(const std::string& text)
{
    EncodeResult r;
    r.normalized = normalize(text);
    if (r.normalized.empty()) { r.error = "message is empty"; return r; }
    if (static_cast<int>(r.normalized.size()) > kMaxTextChars) {
        r.error = "RTTY message is limited to 80 characters";
        return r;
    }
    const auto chars = bitstream(r.normalized, r.error);
    if (chars.empty()) return r;
    r.symbols = static_cast<int>(chars.size());
    const double bitsPerChar = 1.0 + 5.0 + kStopBits;   // start + 5 + 1.5 stop
    r.durationSeconds = r.symbols * bitsPerChar * kUnitSeconds;
    r.ok = true;
    return r;
}

std::vector<float> synthesize(const std::string& normalized, double centreHz, int fs)
{
    std::string err;
    const auto chars = bitstream(normalized, err);
    if (chars.empty()) return {};

    const int spu = static_cast<int>(std::lround(kUnitSeconds * fs));
    const int startS = spu;
    const int dataS = spu;
    const int stopS = static_cast<int>(std::lround(kStopBits * kUnitSeconds * fs));
    const int charS = startS + 5 * dataS + stopS;
    const int edge = std::max(1, static_cast<int>(std::lround(kEdgeSeconds * fs)));
    const size_t n = static_cast<size_t>(chars.size()) * static_cast<size_t>(charS);
    // Instantaneous frequency: 0 = mark (centre - 85), 1 = space (centre + 85)
    std::vector<uint8_t> space(n, 0);
    size_t p = 0;
    auto put = [&](bool isSpace, int samples) {
        for (int i = 0; i < samples && p < n; ++i, ++p) space[p] = isSpace ? 1 : 0;
    };
    for (uint8_t ch : chars) {
        put(true, startS);             // start = space
        for (int b = 0; b < 5; ++b) put(((ch >> b) & 1) == 0, dataS);  // LSB first; 0 = space? 
        // ITA2: a '1' bit is MARK (idle polarity), a '0' bit is SPACE.
        // I wrote put(((ch >> b) & 1) == 0)  => bit 0 -> space, bit 1 -> mark. Correct.
        put(false, stopS);             // stop = mark
    }

    const double markHz = centreHz - kShiftHz / 2.0;
    const double spaceHz = centreHz + kShiftHz / 2.0;
    std::vector<float> out(n);
    std::vector<double> freq(n);
    for (size_t i = 0; i < n; ++i) freq[i] = space[i] ? spaceHz : markHz;
    // For each transition at index t (space[t-1] != space[t]), blend [t-edge, t+edge).
    for (size_t t = 1; t < n; ++t) {
        if (space[t] == space[t - 1]) continue;
        const double f0 = space[t - 1] ? spaceHz : markHz;
        const double f1 = space[t] ? spaceHz : markHz;
        const int a = static_cast<int>(t) - edge;
        const int b = static_cast<int>(t) + edge;
        for (int i = a; i < b; ++i) {
            if (i < 0 || i >= static_cast<int>(n)) continue;
            const double x = (i - a) / (2.0 * edge);   // 0..1
            const double w = 0.5 * (1.0 - std::cos(kPi * x));
            freq[static_cast<size_t>(i)] = f0 + (f1 - f0) * w;
        }
    }

    double phi = 0.0;
    for (size_t i = 0; i < n; ++i) {
        out[i] = static_cast<float>(std::sin(phi));
        phi = std::fmod(phi + 2.0 * kPi * freq[i] / fs, 2.0 * kPi);
    }
    // Raised-cosine amplitude ramp at the ends (same 5 ms).
    for (int i = 0; i < edge && i < static_cast<int>(n); ++i) {
        const float w = static_cast<float>(0.5 * (1.0 - std::cos(kPi * i / edge)));
        out[static_cast<size_t>(i)] *= w;
        out[n - 1 - static_cast<size_t>(i)] *= w;
    }
    return out;
}

}  // namespace rtty
