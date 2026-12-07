#include "CwEncoder.h"

#include <cctype>
#include <cmath>
#include <unordered_map>

namespace cw {
namespace {

constexpr double kPi = 3.14159265358979323846;

// ITU Morse; punctuation commonly used in amateur beacons.
const std::unordered_map<char, const char*>& table()
{
    static const std::unordered_map<char, const char*> k = {
        {'A', ".-"},    {'B', "-..."},  {'C', "-.-."}, {'D', "-.."},  {'E', "."},
        {'F', "..-."},  {'G', "--."},   {'H', "...."}, {'I', ".."},   {'J', ".---"},
        {'K', "-.-"},   {'L', ".-.."},  {'M', "--"},   {'N', "-."},   {'O', "---"},
        {'P', ".--."},  {'Q', "--.-"},  {'R', ".-."},  {'S', "..."},  {'T', "-"},
        {'U', "..-"},   {'V', "...-"},  {'W', ".--"},  {'X', "-..-"}, {'Y', "-.--"},
        {'Z', "--.."},  {'0', "-----"}, {'1', ".----"},{'2', "..---"},{'3', "...--"},
        {'4', "....-"}, {'5', "....."}, {'6', "-...."},{'7', "--..."},{'8', "---.."},
        {'9', "----."}, {'/', "-..-."}, {'?', "..--.."},{'.', ".-.-.-"},{',', "--..--"},
        {'=', "-...-"}, {'+', ".-.-."}, {'-', "-....-"},
    };
    return k;
}

std::string normalize(const std::string& text)
{
    std::string out;
    bool space = false;
    for (char ch : text) {
        const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            space = !out.empty();
            continue;
        }
        if (space) { out.push_back(' '); space = false; }
        out.push_back(c);
    }
    if (space && !out.empty()) out.push_back(' ');   // keep a trailing word space (PARIS timing)
    return out;
}

int unitsFor(const std::string& normalized, std::string& error)
{
    const auto& tab = table();
    int units = 0;
    bool firstWord = true;
    for (size_t i = 0; i < normalized.size(); ++i) {
        const char c = normalized[i];
        if (c == ' ') {
            units += 7;
            firstWord = true;
            continue;
        }
        auto it = tab.find(c);
        if (it == tab.end()) {
            error = std::string("unsupported CW character: ") + c;
            return -1;
        }
        if (!firstWord) units += 3;   // inter-character
        firstWord = false;
        const char* p = it->second;
        for (int k = 0; p[k]; ++k) {
            if (k) units += 1;        // intra-character
            units += (p[k] == '-' ? 3 : 1);
        }
    }
    return units;
}

}  // namespace

EncodeResult plan(const std::string& text)
{
    EncodeResult r;
    r.normalized = normalize(text);
    if (r.normalized.empty()) { r.error = "message is empty"; return r; }
    if (static_cast<int>(r.normalized.size()) > kMaxTextChars) {
        r.error = "CW message is limited to 80 characters";
        return r;
    }
    r.units = unitsFor(r.normalized, r.error);
    if (r.units < 0) return r;
    r.durationSeconds = r.units * kDotSeconds;
    r.ok = true;
    return r;
}

std::vector<float> synthesize(const std::string& normalized, double toneHz, int fs)
{
    std::string err;
    const int units = unitsFor(normalized, err);
    if (units <= 0) return {};
    const int spu = static_cast<int>(std::lround(kDotSeconds * fs));   // samples per unit
    const int edge = std::max(1, static_cast<int>(std::lround(kEdgeSeconds * fs)));
    const size_t n = static_cast<size_t>(units) * static_cast<size_t>(spu);
    std::vector<float> env(n, 0.0f);

    auto paint = [&](int unit0, int unitLen) {
        const int a = unit0 * spu;
        const int b = (unit0 + unitLen) * spu;
        for (int i = a; i < b && i < static_cast<int>(n); ++i) env[static_cast<size_t>(i)] = 1.0f;
        const int e = std::min(edge, (b - a) / 2);
        for (int i = 0; i < e; ++i) {
            const float w = static_cast<float>(0.5 * (1.0 - std::cos(kPi * i / e)));
            env[static_cast<size_t>(a + i)] = w;
            env[static_cast<size_t>(b - 1 - i)] = w;
        }
    };

    const auto& tab = table();
    int u = 0;
    bool firstWord = true;
    for (char c : normalized) {
        if (c == ' ') { u += 7; firstWord = true; continue; }
        auto it = tab.find(c);
        if (it == tab.end()) break;
        if (!firstWord) u += 3;
        firstWord = false;
        const char* p = it->second;
        for (int k = 0; p[k]; ++k) {
            if (k) u += 1;
            const int len = p[k] == '-' ? 3 : 1;
            paint(u, len);
            u += len;
        }
    }

    std::vector<float> out(n);
    const double w = 2.0 * kPi * toneHz / fs;
    double phi = 0.0;
    for (size_t i = 0; i < n; ++i) {
        out[i] = env[i] * static_cast<float>(std::sin(phi));
        phi = std::fmod(phi + w, 2.0 * kPi);
    }
    return out;
}

}  // namespace cw
