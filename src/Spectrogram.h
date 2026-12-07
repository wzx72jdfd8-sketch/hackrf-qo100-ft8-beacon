#pragma once

#include <complex>
#include <cstdint>
#include <vector>

// Short-time FFT views of the beacon signal for the 3D display.
namespace spec {

void fft(std::vector<std::complex<float>>& a);   // in-place radix-2, size must be a power of two

constexpr int kRate = 12000;          // analysis rate (audio rate; RF is decimated to it)
constexpr int kWindow = 3840;         // 0.32 s Hann window (two FT8 symbols)
constexpr int kFft = 8192;            // zero-padded -> 1.46 Hz bins, resolves 6.25 Hz tones
constexpr int kHop = 480;             // 0.04 s per row -> 25 rows/s
constexpr double kHopSeconds = static_cast<double>(kHop) / kRate;
constexpr double kSpanHz = 500.0;     // displayed span, centred on the FT8 block
constexpr int kBins = 256;            // display columns
constexpr float kFloorDb = -100.0f;

struct Spectrogram {
    int frames = 0;
    int bins = 0;
    double axisLowHz = 0.0;           // value printed at the left edge (audio Hz or absolute RF Hz)
    double axisHighHz = 0.0;
    std::vector<float> db;            // frames x bins, row-major; 0 dB = strongest cell
    const float* row(int f) const { return db.data() + static_cast<size_t>(f) * static_cast<size_t>(bins); }
};

// Real USB audio at 12 kHz; display span centreHz +/- spanHz/2 (default kSpanHz).
Spectrogram fromAudio(const std::vector<float>& audio, double centreHz, double spanHz = kSpanHz);

// HackRF burst (interleaved int8 I/Q at 2.4 MS/s). The span around shiftHz (offset from the
// HackRF LO) is mixed to 0 Hz, decimated by 200 to 12 kHz and analysed. rfCentreHz is the
// absolute RF frequency of shiftHz, used for the axis labels.
Spectrogram fromHackRfIq(const std::vector<int8_t>& iq, int iqRate, double shiftHz, double rfCentreHz,
                         double spanHz = kSpanHz);

}  // namespace spec
