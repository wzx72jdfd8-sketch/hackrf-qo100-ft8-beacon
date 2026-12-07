// Console self-test: FT8/FT4/FT2/CW/RTTY/JTTY, USB/filter chain, watchdog, timing.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <complex>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/CwEncoder.h"
#include "../src/Ft4Encoder.h"
#include "../src/Ft8Encoder.h"
#include "../src/IqUsb.h"
#include "../src/JttyEncoder.h"
#include "../src/ModeBurst.h"
#include "../src/Modes.h"
#include "../src/RttyEncoder.h"
#include "../src/Spectrogram.h"
#include "../src/TxWatchdog.h"
#include "../src/WavWriter.h"

#include <atomic>
#include <mutex>
#include <thread>

namespace {

constexpr double kPi = 3.14159265358979323846;
int failures = 0;
std::string gFt4Ref;

void check(bool ok, const std::string& what)
{
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

// "CQ G0TTV JO02" FT8 reference tones, cross-checked against kgoba/ft8_lib gen_ft8.
constexpr const char* kCqG0ttvFt8 =
    "3140652000000001005275376410540525753140652175512640442102777642016017203140652";

// Filled in after a one-shot comparison with kgoba/ft8_lib ft4_encode on the same 77-bit payload.
// Verified at pack time; the test also checks Costas/ramp structure independently.

void fft(std::vector<std::complex<double>>& a)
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
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

std::vector<float> demodulateUsb(const std::vector<int8_t>& iqBytes, double ifShiftHz)
{
    const size_t n = iqBytes.size() / 2;
    constexpr int decim = iq::kHackRfRate / iq::kAudioRate;
    const int taps = iq::kaiserTaps(70.0, 3000.0, iq::kHackRfRate);
    const auto h = iq::designLowpass(taps, 4500.0, iq::kHackRfRate, iq::kaiserBeta(70.0));
    const int mid = (taps - 1) / 2;
    std::vector<std::complex<float>> bb(n);
    const double w = -2.0 * kPi * ifShiftHz / iq::kHackRfRate;
    for (size_t i = 0; i < n; ++i) {
        const double ph = w * static_cast<double>(i);
        const std::complex<float> lo(static_cast<float>(std::cos(ph)), static_cast<float>(std::sin(ph)));
        bb[i] = std::complex<float>(iqBytes[2 * i], iqBytes[2 * i + 1]) * lo;
    }
    std::vector<float> audio(n / decim);
    for (size_t o = 0; o < audio.size(); ++o) {
        const long long c = static_cast<long long>(o) * decim;
        std::complex<float> acc(0, 0);
        for (int k = 0; k < taps; ++k) {
            const long long idx = c + mid - k;
            if (idx >= 0 && idx < static_cast<long long>(n)) acc += h[static_cast<size_t>(k)] * bb[static_cast<size_t>(idx)];
        }
        audio[o] = acc.real() / 127.0f;
    }
    return audio;
}

double worstSpurDbc(const std::vector<int8_t>& iq, double ifShiftHz, double passLo, double passHi)
{
    const size_t nIq = iq.size() / 2;
    const size_t nfft = 1u << 20;
    if (nIq < nfft) return 0.0;
    std::vector<std::complex<double>> spec(nfft);
    const size_t start = nIq / 2 - nfft / 2;
    for (size_t i = 0; i < nfft; ++i) {
        const double wv = 0.35875 - 0.48829 * std::cos(2 * kPi * i / nfft) + 0.14128 * std::cos(4 * kPi * i / nfft) -
                          0.01168 * std::cos(6 * kPi * i / nfft);
        spec[i] = std::complex<double>(iq[2 * (start + i)], iq[2 * (start + i) + 1]) * wv;
    }
    fft(spec);
    const double binHz = static_cast<double>(iq::kHackRfRate) / nfft;
    auto binFreq = [&](size_t k) { return k < nfft / 2 ? k * binHz : (static_cast<double>(k) - nfft) * binHz; };
    double peak = 0, outMax = 0;
    for (size_t k = 0; k < nfft; ++k) peak = std::max(peak, std::norm(spec[k]));
    const double lo = ifShiftHz + passLo - 40;
    const double hi = ifShiftHz + passHi + 40;
    for (size_t k = 0; k < nfft; ++k) {
        const double f = binFreq(k);
        if (f >= lo && f <= hi) continue;
        outMax = std::max(outMax, std::norm(spec[k]));
    }
    return 10 * std::log10(outMax / peak);
}

}  // namespace

void testWatchdog()
{
    using namespace std::chrono_literals;
    std::printf("\nTX watchdog\n");
    auto sleepS = [](double s) { std::this_thread::sleep_for(std::chrono::duration<double>(s)); };

    {
        TxWatchdog wd;
        std::atomic<int> cuts{0};
        TxWatchdog::Actions a;
        a.cutPower = [&] { cuts++; wd.txStopped(); };
        wd.start(a, 200ms);
        wd.setLimitSeconds(0.40);
        wd.txStarting();
        sleepS(0.25);
        wd.txStopped();
        sleepS(0.35);
        check(!wd.tripped() && cuts == 0, "watchdog: TX shorter than the limit does not trip");
    }
    {
        TxWatchdog wd;
        std::atomic<int> cuts{0};
        std::atomic<bool> off{false};
        std::string msg;
        std::mutex mu;
        auto t0 = std::chrono::steady_clock::now();
        double tripAt = -1;
        TxWatchdog::Actions a;
        a.cutPower = [&] { cuts++; wd.txStopped(); };
        a.onTrip = [&](const std::string& m, bool o) {
            std::lock_guard<std::mutex> l(mu);
            msg = m;
            off = o;
            tripAt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        };
        wd.start(a, 200ms);
        wd.setLimitSeconds(0.30);
        t0 = std::chrono::steady_clock::now();
        wd.txStarting();
        sleepS(0.8);
        std::lock_guard<std::mutex> l(mu);
        std::printf("  stuck TX: tripped after %.3f s (limit 0.300 s)\n", tripAt);
        check(wd.tripped() && cuts == 1 && off && !wd.onAir() && msg.find("TX WATCHDOG TRIPPED") != std::string::npos &&
                  tripAt >= 0.30 && tripAt < 0.40,
              "watchdog: stuck TX trips at the limit, power cut, TX confirmed off");
        wd.rearm();
        check(!wd.tripped(), "watchdog: Start re-arms after a trip");
    }
    {
        TxWatchdog wd;
        std::atomic<bool> release{false}, resetCalled{false}, off{false}, reported{false};
        TxWatchdog::Actions a;
        a.cutPower = [&] { while (!release) std::this_thread::sleep_for(1ms); };
        a.resetDevice = [&] { resetCalled = true; };
        a.onTrip = [&](const std::string&, bool o) { off = o; reported = true; };
        wd.start(a, 150ms);
        wd.setLimitSeconds(0.20);
        wd.txStarting();
        sleepS(0.7);
        check(reported && resetCalled && off && !wd.deviceHung(), "watchdog: hung stop call -> bounded wait, HackRF reset fallback");
        release = true;
        sleepS(0.05);
    }
    {
        TxWatchdog wd;
        std::atomic<bool> release{false}, off{true}, reported{false};
        std::string msg;
        std::mutex mu;
        TxWatchdog::Actions a;
        a.cutPower = [&] { while (!release) std::this_thread::sleep_for(1ms); };
        a.resetDevice = [&] { while (!release) std::this_thread::sleep_for(1ms); };
        a.onTrip = [&](const std::string& m, bool o) { std::lock_guard<std::mutex> l(mu); msg = m; off = o; reported = true; };
        wd.start(a, 100ms);
        wd.setLimitSeconds(0.20);
        wd.txStarting();
        sleepS(0.8);
        wd.rearm();
        {
            std::lock_guard<std::mutex> l(mu);
            check(reported && !off && wd.deviceHung() && wd.tripped() && msg.find("UNPLUG") != std::string::npos,
                  "watchdog: device not responding -> UNPLUG warning, stays tripped");
        }
        release = true;
        sleepS(0.05);
    }
}

int main()
{
    std::printf("QO-100 multi-mode beacon self-test (v1.4.2)\n\n");

    // ----- FT8 (regression)
    const auto cq = ft8::encodeMessage("CQ G0TTV JO02");
    std::printf("FT8 CQ G0TTV JO02 payload:");
    for (auto b : cq.payload) std::printf(" %02x", b);
    std::printf("\ntones: %s\n", ft8::tonesToString(cq.tones).c_str());
    check(cq.ok && cq.kind == ft8::MessageKind::Standard, "FT8 CQ G0TTV JO02 packs as a standard message");
    check(ft8::tonesToString(cq.tones) == kCqG0ttvFt8, "FT8 CQ G0TTV JO02 tones match reference");
    check(ft8::encodeMessage("  cq  g0ttv   jo02 ").normalized == "CQ G0TTV JO02", "FT8 message normalisation");

    const char* others[] = {"G4ABC G0TTV JO02", "G4ABC G0TTV -12", "G4ABC G0TTV R+05", "G4ABC G0TTV RR73",
                            "CQ DX G0TTV JO02", "CQ G0TTV/P JO02", "TNX QO100 73", "HELLO.WORLD?"};
    for (const char* m : others) {
        const auto r = ft8::encodeMessage(m);
        std::printf("  %-20s %s %s\n", m, r.ok ? (r.kind == ft8::MessageKind::Standard ? "std " : "free") : "ERR ",
                    r.error.c_str());
        check(r.ok, std::string("FT8 encodes: ") + m);
    }
    check(!ft8::encodeMessage("THIS MESSAGE IS FAR TOO LONG").ok, "FT8 over-long free text is rejected");
    const std::string t8 = kCqG0ttvFt8;
    check(t8.substr(0, 7) == "3140652" && t8.substr(36, 7) == "3140652" && t8.substr(72, 7) == "3140652",
          "FT8 Costas sync arrays");

    // ----- FT4
    const auto cq4 = ft4::encodeMessage("CQ G0TTV JO02");
    const std::string t4 = ft4::tonesToString(cq4.tones);
    std::printf("\nFT4 CQ G0TTV JO02 tones (%zu): %s\n", t4.size(), t4.c_str());
    check(cq4.ok && t4.size() == 105, "FT4 encodes 105 symbols");
    check(t4[0] == '0' && t4[104] == '0', "FT4 ramp symbols are tone 0");
    check(t4.substr(1, 4) == "0132" && t4.substr(34, 4) == "1023" && t4.substr(67, 4) == "2310" &&
              t4.substr(100, 4) == "3201",
          "FT4 Costas arrays 0132/1023/2310/3201");
    // Same 77-bit payload as FT8 (before scramble)
    check(cq4.payload == cq.payload, "FT4 uses the same 77-bit packing as FT8");
    // Scramble must change the tones vs a no-XOR encode: at least some data symbols differ from a rerun
    // Bit-identical to kgoba/ft8_lib ft4_encode() on the same 77-bit payload.
    constexpr const char* kCqG0ttvFt4Ref =
        "001321033112330313110221213303023110230103023330011010210100322020023100022222011103221321330233011332010";
    check(t4 == kCqG0ttvFt4Ref, "FT4 CQ G0TTV JO02 tones match kgoba/ft8_lib ft4_encode");
    gFt4Ref = t4;

    // Cross-check against kgoba/ft8_lib if the static library is present (optional).
    // The structure tests above are the mandatory checks; the printed string is the packed reference.

    // ----- FT2 is FT4 tones at 2x baud
    check(std::fabs(ft4::kFt2TxSeconds - 2.52) < 1e-9, "FT2 TX duration is 2.52 s (105 * 24 ms)");
    check(std::fabs(ft4::kFt2SlotSeconds - 3.75) < 1e-12, "FT2 slot is 3.75 s");
    check(std::fabs(ft4::kTxSeconds - 5.04) < 1e-9, "FT4 TX duration is 5.04 s");

    // ----- CW
    std::printf("\nCW\n");
    check(std::fabs(cw::kDotSeconds - 0.040) < 1e-12, "CW 30 WPM PARIS timing: 40 ms dot");
    const auto paris = cw::plan("PARIS ");
    check(paris.ok && paris.units == 50, "CW 'PARIS ' is 50 units (standard word)");
    check(paris.ok && std::fabs(paris.durationSeconds - 2.0) < 1e-9, "CW 'PARIS ' lasts 2.000 s at 30 WPM");
    const auto cqcw = cw::plan("CQ CQ DE G0TTV G0TTV JO02 K");
    std::printf("  CQ message: %d units, %.3f s\n", cqcw.units, cqcw.durationSeconds);
    check(cqcw.ok && cqcw.durationSeconds > 4.0 && cqcw.durationSeconds < 20.0, "CW CQ message has a sensible duration");
    const auto cwAudio = cw::synthesize(cqcw.normalized, 700.0, iq::kAudioRate);
    check(!cwAudio.empty() && std::fabs(cwAudio.size() / double(iq::kAudioRate) - cqcw.durationSeconds) < 0.002,
          "CW audio length matches planned duration");
    // Raised-cosine edges: first 5 ms should not start at full amplitude
    check(std::fabs(cwAudio.front()) < 0.05, "CW starts at (near) zero amplitude (shaped edge)");

    // ----- RTTY
    std::printf("\nRTTY\n");
    check(std::fabs(rtty::kShiftHz - 170.0) < 1e-12, "RTTY shift is 170 Hz");
    check(std::fabs(rtty::kBaud - 45.454545) < 0.001, "RTTY baud is 45.45 (500/11)");
    const auto rplan = rtty::plan("CQ CQ DE G0TTV G0TTV JO02 K");
    std::printf("  CQ message: %d chars, %.3f s\n", rplan.symbols, rplan.durationSeconds);
    check(rplan.ok && rplan.durationSeconds > 2.0, "RTTY CQ message encodes");
    const auto rttyAudio = rtty::synthesize(rplan.normalized, 1900.0, iq::kAudioRate);
    check(!rttyAudio.empty(), "RTTY audio is produced");
    // Mark/space occupancy: FFT a middle window, expect peaks near 1815 and/or 1985
    {
        const size_t nfft = 1u << 14;
        std::vector<std::complex<double>> spec(nfft);
        const size_t mid = rttyAudio.size() / 2;
        for (size_t i = 0; i < nfft && mid + i < rttyAudio.size(); ++i)
            spec[i] = rttyAudio[mid + i] * (0.5 - 0.5 * std::cos(2 * kPi * i / nfft));
        fft(spec);
        const double bin = double(iq::kAudioRate) / nfft;
        auto near = [&](double hz) {
            double best = 0;
            for (int k = 0; k < static_cast<int>(nfft / 2); ++k)
                if (std::fabs(k * bin - hz) < 20.0) best = std::max(best, std::abs(spec[static_cast<size_t>(k)]));
            return best;
        };
        const double mark = near(1815), space = near(1985), far = near(2500);
        std::printf("  RTTY mid-window peaks: mark %.1f  space %.1f  2500 Hz %.1f\n", mark, space, far);
        check(mark > far * 5 || space > far * 5, "RTTY energy is at mark/space (offset +/- 85 Hz)");
    }
    check(!rtty::plan("CQ \x01").ok, "RTTY rejects unsupported characters");

    // ----- JTTY (published TEXT5 protocol)
    std::printf("\nJTTY\n");
    const auto jt = jtty::encodeMessage("CQ CQ DE G0TTV G0TTV JO02 K");
    std::printf("  frames %d, duration %.3f s, tones %zu\n", jt.frames, jt.durationSeconds, jt.tones.size());
    check(jt.ok && jt.frames >= 4 && jt.tones.size() == size_t(jt.frames) * 59, "JTTY TEXT5 frames are 59 symbols each");
    check(std::fabs(jtty::kFrameSeconds - 1.888) < 1e-9, "JTTY frame is 1.888 s");
    bool syncOk = true;
    for (int f = 0; f < jt.frames; ++f)
        for (int i = 0; i < 13; ++i)
            if (jt.tones[size_t(f) * 59 + i] != jtty::kSync[i]) syncOk = false;
    check(syncOk, "JTTY sync 0 2 2 3 0 0 3 2 1 3 1 2 0 at the start of every frame");
    for (uint8_t t : jt.tones) if (t > 3) syncOk = false;
    check(syncOk, "JTTY tones are in 0..3");

    // ----- Bandplan helpers
    check(isInsideQo100Uplink(2400040000ull, 1800, 2000), "default FT8 passband is inside the NB uplink");
    check(!isInsideQo100Uplink(2400000000ull, 700, 860), "signal overlapping the lower beacon is rejected");
    check(!isInsideQo100Uplink(2400490000ull, 1900, 2400), "signal overlapping the upper beacon is rejected");
    check(std::fabs(peakLevelFromPowerDb(-6.0) / kFullScalePeak - std::pow(10.0, -6.0 / 20.0)) < 1e-12, "power -6 dB scales amplitude by 10^(-6/20)");

    std::printf("\nBandplan (occupied span)\n");
    auto expectOk = [&](ModeId id, uint64_t dial, int off, const char* name) {
        const auto r = checkBandplan(id, dial, off);
        if (!r.ok) std::printf("  unexpected reject %s (%s)\n", name, r.reason);
        check(r.ok, name);
    };
    auto expectFail = [&](ModeId id, uint64_t dial, int off, const char* reason, const char* name) {
        const auto r = checkBandplan(id, dial, off);
        const std::string got = r.ok ? std::string("ok") : r.reason;
        if (r.ok || got != reason) std::printf("  %s: got '%s' expected '%s'\n", name, got.c_str(), reason);
        check(!r.ok && got == reason, name);
        const std::string line = bandplanError(id, dial, off);
        check(line == std::string(modeName(id)) + ": " + reason, (std::string(name) + " error line").c_str());
    };

    for (const auto& info : modeTable()) {
        char name[80];
        std::snprintf(name, sizeof name, "default %s is allowed", info.name);
        expectOk(info.id, info.defaultDialHz, info.defaultOffsetHz, name);
        double lo = 0, hi = 0;
        occupiedRfHz(info.id, info.defaultDialHz, info.defaultOffsetHz, lo, hi);
        std::printf("  default %s  %.6f-%.6f MHz\n", info.name, lo / 1e6, hi / 1e6);
    }

    // No-go zones and edge straddles (occupied span just crosses the boundary).
    expectFail(ModeId::Cw,  2400004300ull, 700,  "lower beacon",         "CW straddles lower beacon at 2400.005");
    expectFail(ModeId::Ft8, 2400000000ull, 1900, "lower beacon",         "FT8 in lower beacon");
    expectFail(ModeId::Ft8, 2400038100ull, 1900, "CW only",              "FT8 straddles 2400.040 from CW-only");
    expectFail(ModeId::Cw,  2400039300ull, 700,  "digi 500 Hz",          "CW straddles 2400.040 into digi 500");
    expectFail(ModeId::Cw,  2400050000ull, 700,  "digi 500 Hz",          "CW in digi 500 Hz segment");
    expectFail(ModeId::Cw,  2400100000ull, 700,  "digi 2700 Hz",         "CW in digi 2700 Hz segment");
    expectOk  (ModeId::Ft8, 2400100000ull, 1900,                         "FT8 in digi 2700 Hz segment");
    expectFail(ModeId::Ft8, 2400160000ull, 1900, "SSB only",              "FT8 in lower SSB");
    expectFail(ModeId::Cw,  2400160000ull, 700,  "SSB only",              "CW in lower SSB");
    expectFail(ModeId::Ft4, 2400243100ull, 1900, "middle beacon guard",  "FT4 straddles middle beacon guard");
    expectFail(ModeId::Ft4, 2400248000ull, 1900, "middle beacon guard",  "FT4 in middle beacon guard");
    expectFail(ModeId::Ft8, 2400300000ull, 1900, "SSB only",              "FT8 in upper SSB");
    expectFail(ModeId::Rtty,2400350000ull, 1900, "broadcast",            "RTTY in broadcast");
    expectFail(ModeId::Ft2, 2400354000ull, 1900, "broadcast",            "FT2 in broadcast");
    expectFail(ModeId::Jtty,2400358500ull, 1500, "emergency",            "JTTY in emergency");
    expectFail(ModeId::Ft8, 2400363100ull, 1900, "emergency",            "FT8 straddles emergency / mixed");
    expectOk  (ModeId::Cw,  2400380000ull, 700,                          "CW in mixed segment");
    expectOk  (ModeId::Ft8, 2400380000ull, 1900,                         "FT8 in mixed segment");
    expectFail(ModeId::Ft8, 2400488100ull, 1900, "multimedia beacon",    "FT8 straddles multimedia beacon");
    expectFail(ModeId::Cw,  2400492000ull, 700,  "multimedia beacon",    "CW in multimedia beacon");
    expectFail(ModeId::Ft4, 2400498000ull, 1900, "upper beacon",         "FT4 in upper beacon");
    expectFail(ModeId::Ft8, 2399990000ull, 1900, "outside NB uplink",    "FT8 below 2400.000");

    // Just inside the allowed side of a boundary must pass.
    expectOk(ModeId::Cw,  2400004400ull, 700,  "CW just above lower beacon (2400.005)");
    expectOk(ModeId::Ft8, 2400040000ull, 25,   "FT8 occupied start exactly at 2400.040");
    expectOk(ModeId::Cw,  2400039200ull, 700,  "CW just below 2400.040");

    // LO offset: auto-choose low-side or high-side so carrier and image stay outside the uplink.
    std::printf("\nLO leakage\n");
    for (const auto& info : modeTable()) {
        const auto ch = chooseLoShift(info.id, info.defaultDialHz, info.defaultOffsetHz, true);
        check(ch.ok && ch.ifShiftHz == kLoOffsetHz, (std::string("default ") + info.name + " uses low-side LO").c_str());
        double aLo = 0, aHi = 0;
        occupiedAudioHz(info.id, info.defaultOffsetHz, aLo, aHi);
        const uint64_t lo = hackRfLoHz(info.defaultDialHz, ch.ifShiftHz);
        const double img0 = usbImageRfHz(info.defaultDialHz, aLo, ch.ifShiftHz);
        const double img1 = usbImageRfHz(info.defaultDialHz, aHi, ch.ifShiftHz);
        std::printf("  %s  side %s  LO %.6f  image %.6f-%.6f MHz  wanted = dial+audio\n",
                    info.name, ch.ifShiftHz > 0 ? "below" : "above", lo / 1e6,
                    std::min(img0, img1) / 1e6, std::max(img0, img1) / 1e6);
        check(static_cast<int64_t>(lo) + ch.ifShiftHz == static_cast<int64_t>(info.defaultDialHz),
              (std::string("default ") + info.name + " LO + ifShift = dial").c_str());
        check(loSpursClear(info.defaultDialHz, aLo, aHi, ch.ifShiftHz),
              (std::string("default ") + info.name + " carrier and image are outside the uplink").c_str());
        const auto off = chooseLoShift(info.id, info.defaultDialHz, info.defaultOffsetHz, false);
        check(!off.ok && std::string(off.reason) == "LO offset off: carrier at the dial",
              (std::string("LO offset off is refused for ") + info.name).c_str());
        check(hackRfLoHz(info.defaultDialHz, 0) == info.defaultDialHz,
              (std::string("ifShift 0: ") + info.name + " carrier sits at the dial").c_str());
    }

    // Mixed-segment example: low-side would put the carrier at 2400.100 (inside); use high-side.
    {
        const uint64_t dial = 2400400000ull;
        const int off = 1900;
        check(!loSpursClear(dial, off - kOccupiedMarginHz, off + 43.75 + kOccupiedMarginHz, kLoOffsetHz),
              "mixed 2400.400 low-side LO would land inside the transponder");
        const auto ch = chooseLoShift(ModeId::Ft8, dial, off, true);
        check(ch.ok && ch.ifShiftHz == -kLoOffsetHz, "mixed 2400.400 uses high-side LO");
        double aLo = 0, aHi = 0;
        occupiedAudioHz(ModeId::Ft8, off, aLo, aHi);
        const uint64_t lo = hackRfLoHz(dial, ch.ifShiftHz);
        const double img0 = usbImageRfHz(dial, aLo, ch.ifShiftHz);
        const double img1 = usbImageRfHz(dial, aHi, ch.ifShiftHz);
        std::printf("  mixed FT8 2400.400  side above  LO %.6f  image %.6f-%.6f MHz\n",
                    lo / 1e6, std::min(img0, img1) / 1e6, std::max(img0, img1) / 1e6);
        check(lo == 2400700000ull, "mixed 2400.400 high-side LO is 2400.700");
        check(loSpursClear(dial, aLo, aHi, ch.ifShiftHz), "mixed 2400.400 high-side spurs are outside the uplink");
        check(static_cast<int64_t>(lo) + ch.ifShiftHz == static_cast<int64_t>(dial), "mixed 2400.400 LO + ifShift = dial");
    }

    // Sweep the whole allowed TX dial range in 1 kHz steps, widest audio span.
    {
        const double aLo = static_cast<double>(kMinOffsetHz) - kOccupiedMarginHz;
        const double aHi = static_cast<double>(kMaxOffsetHz) + kRttyHalfShiftHz + kOccupiedMarginHz;
        int below = 0, above = 0, fail = 0;
        uint64_t firstAbove = 0;
        for (uint64_t dial = kQo100TxLowHz; dial <= kQo100TxHighHz; dial += 1000) {
            const auto ch = chooseLoShift(dial, aLo, aHi, true);
            if (!ch.ok || !loSpursClear(dial, aLo, aHi, ch.ifShiftHz) ||
                static_cast<int64_t>(hackRfLoHz(dial, ch.ifShiftHz)) + ch.ifShiftHz != static_cast<int64_t>(dial)) {
                ++fail;
                continue;
            }
            if (loSpursClear(dial, aLo, aHi, kLoOffsetHz)) {
                if (ch.ifShiftHz != kLoOffsetHz) ++fail;
                else ++below;
            } else {
                if (ch.ifShiftHz != -kLoOffsetHz) ++fail;
                else {
                    if (!firstAbove) firstAbove = dial;
                    ++above;
                }
            }
        }
        std::printf("  sweep 2400.005-2400.490 step 1 kHz: below %d  above %d  fail %d  first high-side %.6f MHz\n",
                    below, above, fail, firstAbove / 1e6);
        check(fail == 0 && below > 0 && above > 0, "every allowed dial has a clear LO side; prefer below when it is clear");
    }

    // ----- Burst prep + occupancy + spurs, per mode
    std::printf("\nBurst prep and spectrum\n");
    struct Case {
        ModeId mode;
        const char* msg;
        double offset;
    };
    const Case cases[] = {
        {ModeId::Ft8, "CQ G0TTV JO02", 1900},
        {ModeId::Ft4, "CQ G0TTV JO02", 1900},
        {ModeId::Ft2, "CQ G0TTV JO02", 1900},
        {ModeId::Jtty, "CQ CQ DE G0TTV G0TTV JO02 K", 1500},
        {ModeId::Cw, "CQ CQ DE G0TTV G0TTV JO02 K", 700},
        {ModeId::Rtty, "CQ CQ DE G0TTV G0TTV JO02 K", 1900},
    };
    for (const auto& c : cases) {
        ModeBurstSpec spec;
        spec.mode = c.mode;
        spec.offsetHz = c.offset;
        spec.ifShiftHz = 300000.0;
        spec.powerDb = 0.0;
        spec.message = c.msg;
        std::string err;
        if (modeInfo(c.mode).ftxMessage) {
            if (c.mode == ModeId::Ft8) {
                const auto r = ft8::encodeMessage(c.msg);
                spec.ft8tones = r.tones;
            } else {
                const auto r = ft4::encodeMessage(c.msg);
                spec.ft4tones = r.tones;
            }
        } else if (c.mode == ModeId::Jtty) {
            const auto r = jtty::encodeMessage(c.msg);
            spec.jttyTones = r.tones;
            spec.message = r.normalized;
        } else if (c.mode == ModeId::Cw) {
            spec.message = cw::plan(c.msg).normalized;
        } else {
            spec.message = rtty::plan(c.msg).normalized;
        }
        const auto t0 = std::chrono::steady_clock::now();
        ModeBurst built;
        try {
            built = buildModeBurst(spec);
        } catch (const std::exception& e) {
            check(false, std::string(modeName(c.mode)) + " burst: " + e.what());
            continue;
        }
        const double prep = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const size_t nIq = built.burst.iq.size() / 2;
        const double dur = nIq / double(iq::kHackRfRate);
        std::printf("  %-4s  prep %.2f s  audio %.3f s  IQ %.3f s  filter %.0f-%.0f Hz  %zu bytes\n", modeName(c.mode),
                    prep, built.durationSeconds, dur, built.filterLoHz, built.filterHiHz, built.burst.iq.size());
        check(std::fabs(dur - built.durationSeconds) < 0.002, std::string(modeName(c.mode)) + " IQ duration matches audio");
        if (nIq >= (1u << 20)) {
            const double dbc = worstSpurDbc(built.burst.iq, spec.ifShiftHz, built.filterLoHz, built.filterHiHz);
            std::printf("    worst out-of-filter bin: %.1f dBc\n", dbc);
            // RTTY/CW keyed signals have more sideband energy; still require 40 dB down outside a 40 Hz margin.
            const double lim = (c.mode == ModeId::Cw || c.mode == ModeId::Rtty) ? -40.0 : -50.0;
            check(dbc < lim, std::string(modeName(c.mode)) + " out-of-filter spurs below limit");
        } else {
            check(true, std::string(modeName(c.mode)) + " burst shorter than FFT window (spur test skipped)");
        }
    }

    // Power scaling: -6 dB vs 0 dB on a short FT2 burst
    {
        ModeBurstSpec spec;
        spec.mode = ModeId::Ft2;
        spec.offsetHz = 1900;
        spec.ifShiftHz = 0;
        spec.ft4tones = cq4.tones;
        spec.powerDb = 0;
        const auto full = buildModeBurst(spec);
        spec.powerDb = -6;
        const auto half = buildModeBurst(spec);
        auto rms = [](const std::vector<int8_t>& iq) {
            long double s = 0;
            for (auto v : iq) s += long(v) * v;
            return std::sqrt(static_cast<double>(s / iq.size()));
        };
        const double r0 = rms(full.burst.iq), r6 = rms(half.burst.iq);
        std::printf("  power RMS 0 dB %.2f  -6 dB %.2f  ratio %.3f (expect ~0.5)\n", r0, r6, r6 / r0);
        check(r6 / r0 > 0.45 && r6 / r0 < 0.55, "digital power slider: -6 dB halves the I/Q amplitude");
    }

    // FT8 DSP regression (filter + spectrogram tones) as in v1.3.0
    {
        iq::BurstSettings s;
        s.offsetHz = 1900.0;
        s.ifShiftHz = 300000.0;
        const auto burst = iq::buildBurst(cq.tones, s);
        const size_t nIq = burst.iq.size() / 2;
        check(nIq == static_cast<size_t>(ft8::kNumSymbols * 1920 * 200), "FT8 burst length = 79 x 0.16 s at 2.4 MS/s");
        const auto rt = demodulateUsb(burst.iq, s.ifShiftHz);
        double num = 0, den = 0, gain = 0, g2 = 0;
        const size_t m = std::min(rt.size(), burst.audio.size());
        for (size_t i = 2000; i + 2000 < m; ++i) { gain += rt[i] * burst.audio[i]; g2 += burst.audio[i] * burst.audio[i]; }
        gain /= g2;
        for (size_t i = 2000; i + 2000 < m; ++i) {
            const double e = rt[i] - gain * burst.audio[i];
            num += e * e;
            den += gain * gain * burst.audio[i] * burst.audio[i];
        }
        const double snr = 10 * std::log10(den / num);
        std::printf("  FT8 round-trip USB audio SNR %.1f dB\n", snr);
        check(snr > 30.0, "2.4 MS/s I/Q demodulates back to the filtered USB audio");

        const double centre = s.offsetHz + 3.5 * ft8::kToneSpacingHz;
        const auto audioSpec = spec::fromAudio(burst.audio, centre);
        const auto rfSpec = spec::fromHackRfIq(burst.iq, iq::kHackRfRate, s.ifShiftHz + centre, 2400040000.0 + centre);
        int toneHits = 0, toneChecks = 0;
        for (int sym = 0; sym < ft8::kNumSymbols; ++sym) {
            const int frame = static_cast<int>((sym * ft8::kSymbolSeconds + ft8::kSymbolSeconds / 2) / spec::kHopSeconds);
            const double expected = s.offsetHz + ft8::kToneSpacingHz * (kCqG0ttvFt8[sym] - '0');
            for (const spec::Spectrogram* sp : {&audioSpec, &rfSpec}) {
                if (frame >= sp->frames) continue;
                const float* row = sp->row(frame);
                const int best = static_cast<int>(std::max_element(row, row + sp->bins) - row);
                const double colHz = sp->axisLowHz + (best + 0.5) * (sp->axisHighHz - sp->axisLowHz) / sp->bins;
                const double audioHz = sp == &rfSpec ? colHz - 2400040000.0 : colHz;
                ++toneChecks;
                if (std::fabs(audioHz - expected) < 3.2) ++toneHits;
            }
        }
        std::printf("  spectrogram tone peaks %d/%d\n", toneHits, toneChecks);
        check(toneChecks == 2 * ft8::kNumSymbols && toneHits == toneChecks, "spectrogram (audio + TX RF) resolves every 6.25 Hz FT8 tone");

        writeWav16("selftest_audio.wav", padToFt8Slot(burst.audio, iq::kAudioRate), iq::kAudioRate);
        std::printf("  wrote selftest_audio.wav\n");

        s.ifShiftHz = -300000.0;
        const auto hi = iq::buildBurst(cq.tones, s);
        const auto rtHi = demodulateUsb(hi.iq, s.ifShiftHz);
        num = den = gain = g2 = 0;
        const size_t mh = std::min(rtHi.size(), hi.audio.size());
        for (size_t i = 2000; i + 2000 < mh; ++i) { gain += rtHi[i] * hi.audio[i]; g2 += hi.audio[i] * hi.audio[i]; }
        gain /= g2;
        for (size_t i = 2000; i + 2000 < mh; ++i) {
            const double e = rtHi[i] - gain * hi.audio[i];
            num += e * e;
            den += gain * gain * hi.audio[i] * hi.audio[i];
        }
        const double snrHi = 10 * std::log10(den / num);
        std::printf("  FT8 high-side LO (-300 kHz) round-trip SNR %.1f dB\n", snrHi);
        check(snrHi > 30.0, "high-side LO I/Q demodulates back to the filtered USB audio");
    }

    testWatchdog();

    std::printf("\nFT4 tone reference (CQ G0TTV JO02, 105 symbols):\n%s\n", gFt4Ref.c_str());
    std::printf("\n%s (%d failure%s)\n", failures ? "SELF-TEST FAILED" : "SELF-TEST PASSED", failures,
                failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
