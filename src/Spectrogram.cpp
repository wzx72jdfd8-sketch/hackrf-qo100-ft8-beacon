#include "Spectrogram.h"

#include <algorithm>
#include <cmath>

namespace spec {
namespace {

constexpr double kPi = 3.14159265358979323846;

// STFT of a complex 12 kHz signal; columns cover centre +/- span/2 where centre is
// the frequency (in the signal's own baseband) at the middle of the display.
Spectrogram stft(const std::vector<std::complex<float>>& x, double centreHz, double spanHz)
{
    Spectrogram s;
    s.bins = kBins;
    s.frames = static_cast<int>(x.size() / kHop);
    s.db.assign(static_cast<size_t>(s.frames) * kBins, kFloorDb);

    std::vector<float> win(kWindow);
    for (int i = 0; i < kWindow; ++i) win[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * kPi * (i + 0.5) / kWindow));

    std::vector<int> colBin(kBins);
    for (int c = 0; c < kBins; ++c) {
        const double f = centreHz - spanHz / 2 + (c + 0.5) * spanHz / kBins;
        int k = static_cast<int>(std::lround(f / kRate * kFft));
        colBin[static_cast<size_t>(c)] = ((k % kFft) + kFft) % kFft;
    }

    std::vector<std::complex<float>> buf(kFft);
    std::vector<float> power(static_cast<size_t>(s.frames) * kBins);
    float peak = 1e-30f;
    for (int f = 0; f < s.frames; ++f) {
        std::fill(buf.begin(), buf.end(), std::complex<float>(0, 0));
        const long long start = static_cast<long long>(f) * kHop + kHop / 2 - kWindow / 2;
        for (int i = 0; i < kWindow; ++i) {
            const long long n = start + i;
            if (n >= 0 && n < static_cast<long long>(x.size())) buf[static_cast<size_t>(i)] = x[static_cast<size_t>(n)] * win[static_cast<size_t>(i)];
        }
        fft(buf);
        for (int c = 0; c < kBins; ++c) {
            const float p = std::norm(buf[static_cast<size_t>(colBin[static_cast<size_t>(c)])]);
            power[static_cast<size_t>(f) * kBins + static_cast<size_t>(c)] = p;
            peak = std::max(peak, p);
        }
    }
    for (size_t i = 0; i < power.size(); ++i)
        s.db[i] = std::max(kFloorDb, static_cast<float>(10.0 * std::log10(power[i] / peak + 1e-30)));
    return s;
}

}  // namespace

void fft(std::vector<std::complex<float>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / static_cast<double>(len);
        const std::complex<float> wl(static_cast<float>(std::cos(ang)), static_cast<float>(std::sin(ang)));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k];
                const auto v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

Spectrogram fromAudio(const std::vector<float>& audio, double centreHz, double spanHz)
{
    std::vector<std::complex<float>> x(audio.size());
    for (size_t i = 0; i < audio.size(); ++i) x[i] = audio[i];
    Spectrogram s = stft(x, centreHz, spanHz);
    s.axisLowHz = centreHz - spanHz / 2;
    s.axisHighHz = centreHz + spanHz / 2;
    return s;
}

Spectrogram fromHackRfIq(const std::vector<int8_t>& iq, int iqRate, double shiftHz, double rfCentreHz, double spanHz)
{
    const int decim = iqRate / kRate;
    const size_t n = iq.size() / 2;
    std::vector<std::complex<float>> x(n / static_cast<size_t>(decim));

    // Mix shiftHz down to 0 Hz and boxcar-average blocks of `decim` samples.
    const double w = -2.0 * kPi * shiftHz / iqRate;
    const std::complex<double> step(std::cos(w), std::sin(w));
    std::complex<double> lo(1.0, 0.0);
    for (size_t o = 0; o < x.size(); ++o) {
        std::complex<double> acc(0.0, 0.0);
        for (int k = 0; k < decim; ++k) {
            const size_t i = o * static_cast<size_t>(decim) + static_cast<size_t>(k);
            acc += std::complex<double>(iq[2 * i], iq[2 * i + 1]) * lo;
            lo *= step;
        }
        lo /= std::abs(lo);
        x[o] = std::complex<float>(static_cast<float>(acc.real() / decim), static_cast<float>(acc.imag() / decim));
    }
    Spectrogram s = stft(x, 0.0, spanHz);
    s.axisLowHz = rfCentreHz - spanHz / 2;
    s.axisHighHz = rfCentreHz + spanHz / 2;
    return s;
}

}  // namespace spec
