#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

// Mono 16-bit PCM WAV writer.
inline bool writeWav16(const std::string& path, const std::vector<float>& samples, int sampleRate, float gain = 0.5f)
{
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * 2);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f.write("RIFF", 4); u32(36 + dataBytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(static_cast<uint32_t>(sampleRate));
    u32(static_cast<uint32_t>(sampleRate * 2)); u16(2); u16(16);
    f.write("data", 4); u32(dataBytes);
    for (float s : samples) {
        const long v = std::lround(std::clamp(s * gain, -1.0f, 1.0f) * 32767.0f);
        u16(static_cast<uint16_t>(static_cast<int16_t>(v)));
    }
    return static_cast<bool>(f);
}

// One full 15 s FT8 slot: 0.5 s silence, the signal, then silence. Loads in WSJT-X with DT ~ 0.0.
inline std::vector<float> padToFt8Slot(const std::vector<float>& signal, int sampleRate)
{
    std::vector<float> out(static_cast<size_t>(15 * sampleRate), 0.0f);
    const size_t lead = static_cast<size_t>(sampleRate / 2);
    for (size_t i = 0; i < signal.size() && lead + i < out.size(); ++i) out[lead + i] = signal[i];
    return out;
}
