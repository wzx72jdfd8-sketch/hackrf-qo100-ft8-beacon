#include "IqUsb.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace iq {
namespace {

constexpr double kPi = 3.14159265358979323846;

double besselI0(double x)
{
    double sum = 1.0, term = 1.0;
    const double q = x * x / 4.0;
    for (int k = 1; k < 64; ++k) {
        term *= q / (static_cast<double>(k) * k);
        sum += term;
        if (term < sum * 1e-12) break;
    }
    return sum;
}

double gfskPulse(double t, double bt)
{
    const double k = kPi * std::sqrt(2.0 / std::log(2.0));
    return 0.5 * (std::erf(k * bt * (t + 0.5)) - std::erf(k * bt * (t - 0.5)));
}

// Small deterministic xorshift for TPDF dither.
struct Rng {
    uint32_t s = 0x9e3779b9u;
    float uniform()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return static_cast<float>(s) * (1.0f / 4294967296.0f) - 0.5f;
    }
};

int8_t toInt8(float v)
{
    const long r = std::lround(v);
    return static_cast<int8_t>(std::clamp<long>(r, -127, 127));
}

}  // namespace

double kaiserBeta(double a)
{
    if (a > 50.0) return 0.1102 * (a - 8.7);
    if (a >= 21.0) return 0.5842 * std::pow(a - 21.0, 0.4) + 0.07886 * (a - 21.0);
    return 0.0;
}

int kaiserTaps(double a, double transitionHz, double fs)
{
    const double dw = 2.0 * kPi * transitionHz / fs;
    int n = static_cast<int>(std::ceil((a - 8.0) / (2.285 * dw))) + 1;
    return n | 1;   // odd length -> integer group delay
}

std::vector<float> designLowpass(int taps, double cutoffHz, double fs, double beta)
{
    std::vector<float> h(static_cast<size_t>(taps));
    const double mid = (taps - 1) / 2.0;
    const double fc = cutoffHz / fs;
    const double i0b = besselI0(beta);
    double sum = 0.0;
    for (int n = 0; n < taps; ++n) {
        const double x = n - mid;
        const double sinc = (x == 0.0) ? 2.0 * fc : std::sin(2.0 * kPi * fc * x) / (kPi * x);
        const double r = x / mid;
        const double w = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
        h[static_cast<size_t>(n)] = static_cast<float>(sinc * w);
        sum += sinc * w;
    }
    for (auto& v : h) v = static_cast<float>(v / sum);
    return h;
}

std::vector<float> synthesizeGfsk(const uint8_t* tones, int nsym, double symbolSeconds, double toneSpacingHz,
                                 double baseHz, double bt, int fs, int rampSamples)
{
    const int sps = static_cast<int>(std::lround(fs * symbolSeconds));
    if (sps < 8 || nsym < 1) return {};
    const size_t nwave = static_cast<size_t>(nsym) * static_cast<size_t>(sps);

    std::vector<double> pulse(static_cast<size_t>(3 * sps));
    for (int i = 0; i < 3 * sps; ++i) pulse[static_cast<size_t>(i)] = gfskPulse(static_cast<double>(i) / sps - 1.5, bt);

    // Instantaneous phase step per sample, with one dummy symbol each side
    // (repeating the first/last tone) so the edges are smooth.
    // peak = 2 pi * toneSpacing / fs  per unit tone index (modulation index 1 when
    // toneSpacing == 1/symbolSeconds).
    const double peak = 2.0 * kPi * toneSpacingHz / fs;
    std::vector<double> dphi(nwave + 2 * static_cast<size_t>(sps), 2.0 * kPi * baseHz / fs);
    for (int i = 0; i < nsym; ++i)
        for (int j = 0; j < 3 * sps; ++j)
            dphi[static_cast<size_t>(i * sps + j)] += peak * tones[i] * pulse[static_cast<size_t>(j)];
    for (int j = 0; j < 2 * sps; ++j) {
        dphi[static_cast<size_t>(j)] += peak * tones[0] * pulse[static_cast<size_t>(j + sps)];
        dphi[static_cast<size_t>(j + nsym * sps)] += peak * tones[nsym - 1] * pulse[static_cast<size_t>(j)];
    }

    std::vector<float> out(nwave);
    double phi = 0.0;
    for (size_t k = 0; k < nwave; ++k) {
        out[k] = static_cast<float>(std::sin(phi));
        phi = std::fmod(phi + dphi[k + static_cast<size_t>(sps)], 2.0 * kPi);
    }

    int ramp = rampSamples >= 0 ? rampSamples : sps / 8;
    ramp = std::min(ramp, static_cast<int>(nwave / 2));
    for (int i = 0; i < ramp; ++i) {
        const float env = static_cast<float>(0.5 * (1.0 - std::cos(kPi * i / ramp)));
        out[static_cast<size_t>(i)] *= env;
        out[nwave - 1 - static_cast<size_t>(i)] *= env;
    }
    return out;
}

std::vector<float> synthesizeFt8Audio(const ft8::Tones& tones, double baseHz, int fs)
{
    return synthesizeGfsk(tones.data(), ft8::kNumSymbols, ft8::kSymbolSeconds, ft8::kToneSpacingHz, baseHz, kGfskBt, fs, -1);
}

std::vector<cf> usbBandpass(const std::vector<float>& audio, double centerHz, double halfWidthHz, int fs)
{
    // Lowpass prototype: -6 dB at +/-halfWidth, flat to +/-(halfWidth-30), >= 70 dB down beyond +/-(halfWidth+30).
    constexpr double attenuation = 70.0;
    constexpr double transition = 60.0;
    const int taps = kaiserTaps(attenuation, transition, fs);
    const auto lp = designLowpass(taps, halfWidthHz, fs, kaiserBeta(attenuation));

    // Shift the prototype up to centerHz: a complex bandpass that passes only positive
    // frequencies, i.e. Hilbert transform and bandpass in one FIR. Gain 2 so that
    // Re{out} equals the band-limited real audio.
    const int mid = (taps - 1) / 2;
    std::vector<cf> h(static_cast<size_t>(taps));
    for (int k = 0; k < taps; ++k) {
        const double ph = 2.0 * kPi * centerHz * (k - mid) / fs;
        h[static_cast<size_t>(k)] = cf(static_cast<float>(2.0 * lp[static_cast<size_t>(k)] * std::cos(ph)),
                                       static_cast<float>(2.0 * lp[static_cast<size_t>(k)] * std::sin(ph)));
    }

    const long long n = static_cast<long long>(audio.size());
    std::vector<cf> out(audio.size());
    for (long long i = 0; i < n; ++i) {
        cf acc(0.0f, 0.0f);
        const long long kLo = std::max<long long>(0, i + mid - (n - 1));
        const long long kHi = std::min<long long>(taps - 1, i + mid);
        for (long long k = kLo; k <= kHi; ++k) acc += h[static_cast<size_t>(k)] * audio[static_cast<size_t>(i + mid - k)];
        out[static_cast<size_t>(i)] = acc;
    }
    return out;
}

PolyphaseInterpolator::PolyphaseInterpolator(int factor, double inputRate, double passbandHz, double attenuationDb)
    : factor_(factor)
{
    const double outRate = inputRate * factor;
    const double stopHz = inputRate - passbandHz;        // first image edge
    const double cutoff = 0.5 * (passbandHz + stopHz);
    taps_ = kaiserTaps(attenuationDb, stopHz - passbandHz, outRate);
    delay_ = (taps_ - 1) / 2;
    const auto h = designLowpass(taps_, cutoff, outRate, kaiserBeta(attenuationDb));
    phases_.assign(static_cast<size_t>(factor), {});
    for (int k = 0; k < taps_; ++k)
        phases_[static_cast<size_t>(k % factor)].push_back(h[static_cast<size_t>(k)] * static_cast<float>(factor));
}

std::vector<cf> PolyphaseInterpolator::process(const std::vector<cf>& in) const
{
    std::vector<cf> out;
    out.reserve(in.size() * static_cast<size_t>(factor_));
    processTo(in, [&](cf v) { out.push_back(v); });
    return out;
}

Burst buildBurstFromAudio(const std::vector<float>& raw, double centreHz, double halfWidthHz, const BurstSettings& s)
{
    if (centreHz - halfWidthHz < 0.0 || centreHz + halfWidthHz > kAudioRate / 2.0)
        throw std::invalid_argument("audio filter out of range");
    if (raw.empty()) throw std::invalid_argument("empty audio");

    Burst b;
    const auto analytic = usbBandpass(raw, centreHz, halfWidthHz, kAudioRate);
    b.audio.resize(analytic.size());
    for (size_t i = 0; i < analytic.size(); ++i) b.audio[i] = analytic[i].real();

    // Highest baseband frequency we must keep intact: top of the audio filter.
    const double passband = centreHz + halfWidthHz + 50.0;
    constexpr double attenuation = 100.0;
    const PolyphaseInterpolator st1(kStage1, kAudioRate, passband, attenuation);
    const PolyphaseInterpolator st2(kStage2, kAudioRate * kStage1, passband, attenuation);
    const PolyphaseInterpolator st3(kStage3, kAudioRate * kStage1 * kStage2, passband, attenuation);

    const auto x60k = st1.process(analytic);
    const auto x300k = st2.process(x60k);

    float peak = 1e-9f;
    for (const auto& v : x300k) peak = std::max(peak, std::abs(v));
    const float scale = static_cast<float>(s.peakLevel * 127.0) / peak;

    const double w = 2.0 * kPi * s.ifShiftHz / kHackRfRate;
    std::complex<double> nco(1.0, 0.0);
    const std::complex<double> rotD(std::cos(w), std::sin(w));

    b.iq.reserve(x300k.size() * kStage3 * 2);
    Rng rng;
    long long count = 0;
    st3.processTo(x300k, [&](cf v) {
        const cf y = v * cf(static_cast<float>(nco.real()), static_cast<float>(nco.imag())) * scale;
        nco *= rotD;
        if ((++count & 0xffff) == 0) nco /= std::abs(nco);
        b.iq.push_back(toInt8(y.real() + rng.uniform() + rng.uniform()));
        b.iq.push_back(toInt8(y.imag() + rng.uniform() + rng.uniform()));
    });
    return b;
}

Burst buildBurst(const ft8::Tones& tones, const BurstSettings& s)
{
    const auto raw = synthesizeFt8Audio(tones, s.offsetHz, kAudioRate);
    return buildBurstFromAudio(raw, s.offsetHz, kFilterHalfWidthHz, s);
}

}  // namespace iq
