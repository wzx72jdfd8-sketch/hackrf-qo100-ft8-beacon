#pragma once

#include <complex>
#include <cstdint>
#include <vector>

#include "Ft8Encoder.h"

// FT8 audio -> USB analytic baseband -> 2.4 MS/s signed 8-bit I/Q for HackRF.
namespace iq {

using cf = std::complex<float>;

constexpr int kAudioRate = 12000;          // WSJT-X audio rate
constexpr int kHackRfRate = 2400000;       // HackRF sample rate, exactly 2.4 MS/s
constexpr int kStage1 = 5;                 // 12 k   -> 60 k
constexpr int kStage2 = 5;                 // 60 k   -> 300 k
constexpr int kStage3 = 8;                 // 300 k  -> 2.4 M
static_assert(kAudioRate * kStage1 * kStage2 * kStage3 == kHackRfRate, "interpolation chain must reach 2.4 MS/s");

constexpr double kFilterHalfWidthHz = 100.0;   // default FT8 audio passband half-width
constexpr double kGfskBt = 2.0;                // WSJT-X FT8 GFSK bandwidth-time product

struct BurstSettings {
    double offsetHz = 1900.0;    // lowest FT8 tone, Hz above the USB dial
    double ifShiftHz = 0.0;      // digital shift at 2.4 MS/s; HackRF LO = dial - ifShiftHz (negative = high-side)
    double peakLevel = 0.80;     // fraction of int8 full scale
};

struct Burst {
    std::vector<int8_t> iq;      // interleaved I,Q at kHackRfRate
    std::vector<float> audio;    // band-limited USB audio at kAudioRate (what a USB receiver hears)
};

// Kaiser-window lowpass design helpers.
double kaiserBeta(double attenuationDb);
int kaiserTaps(double attenuationDb, double transitionHz, double sampleRate);
std::vector<float> designLowpass(int taps, double cutoffHz, double sampleRate, double beta);

// Continuous-phase GFSK, amplitude 1, lowest tone at baseHz, modulation index 1
// (tone spacing = 1/symbolSeconds). rampSamples < 0 -> raised-cosine over 1/8 symbol.
std::vector<float> synthesizeGfsk(const uint8_t* tones, int nsym, double symbolSeconds, double toneSpacingHz,
                                 double baseHz, double bt, int sampleRate, int rampSamples = -1);

// Continuous-phase GFSK FT8 waveform, amplitude 1, lowest tone at baseHz.
std::vector<float> synthesizeFt8Audio(const ft8::Tones& tones, double baseHz, int sampleRate);

// Real audio -> analytic USB signal restricted to [centerHz - halfWidthHz, centerHz + halfWidthHz].
// Real part = bandpass-filtered audio, imaginary part = its Hilbert transform.
std::vector<cf> usbBandpass(const std::vector<float>& audio, double centerHz, double halfWidthHz, int sampleRate);

// Zero-delay ("same" alignment) polyphase interpolator by integer factor.
class PolyphaseInterpolator {
public:
    PolyphaseInterpolator(int factor, double inputRate, double passbandHz, double attenuationDb);
    std::vector<cf> process(const std::vector<cf>& in) const;
    template <typename Sink> void processTo(const std::vector<cf>& in, Sink&& sink) const;
    int factor() const { return factor_; }
    int taps() const { return taps_; }

private:
    int factor_;
    int taps_;
    int delay_;
    std::vector<std::vector<float>> phases_;   // phases_[p][j] = h[p + j*factor] * factor
};

Burst buildBurstFromAudio(const std::vector<float>& rawAudio, double filterCentreHz, double filterHalfWidthHz,
                          const BurstSettings& settings);

Burst buildBurst(const ft8::Tones& tones, const BurstSettings& settings);

template <typename Sink>
void PolyphaseInterpolator::processTo(const std::vector<cf>& in, Sink&& sink) const
{
    const long long inLen = static_cast<long long>(in.size());
    const long long outLen = inLen * factor_;
    for (long long m = 0; m < outLen; ++m) {
        const long long idx = m + delay_;
        const auto& ph = phases_[static_cast<size_t>(idx % factor_)];
        const long long n = idx / factor_;
        cf acc(0.0f, 0.0f);
        for (size_t j = 0; j < ph.size(); ++j) {
            const long long xi = n - static_cast<long long>(j);
            if (xi < 0) break;
            if (xi < inLen) acc += ph[j] * in[static_cast<size_t>(xi)];
        }
        sink(acc);
    }
}

}  // namespace iq
