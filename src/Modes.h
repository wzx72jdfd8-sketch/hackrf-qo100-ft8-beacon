#pragma once

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include <string>

// QO-100 NB uplink limits and per-mode defaults.
// Bandplan: AMSAT-DL "QO-100 NB Transponder Bandplan and Operating Guidelines"
// https://amsat-dl.org/en/p4-a-nb-transponder-bandplan-and-operating-guidelines/
// Uplink = downlink - 8089.500 MHz.
//   2400.000-2400.005  lower beacon + guard          no TX
//   2400.005-2400.040  CW only
//   2400.040-2400.080  digimodes (500 Hz max. BW)
//   2400.080-2400.150  digimodes (2700 Hz max. BW)
//   2400.150-2400.245  SSB only
//   2400.245-2400.255  middle PSK beacon + guards    no TX
//   2400.255-2400.350  SSB only
//   2400.350-2400.3575 broadcast + guards            no TX
//   2400.3575-2400.365 emergency + guards            no TX
//   2400.365-2400.490  mixed / special
//   2400.490-2400.497  multimedia beacon + guards    no TX
//   2400.497-2400.500  upper beacon                  no TX
// Start is refused if the occupied on-air span (dial + offset +/- occupied
// half-bandwidth + a small skirt margin) touches a no-go zone or a segment
// that does not allow the mode. The LO offset does not change the on-air
// frequency of the wanted signal. When it is on, the 300 kHz LO is placed
// below or above the dial so the residual carrier and USB image stay
// outside the transponder (10 kHz margin). Start is refused if the offset
// is off (carrier would sit at the dial) or if neither side clears.
constexpr uint64_t kQo100UplinkLowHz = 2400000000ull;
constexpr uint64_t kQo100UplinkHighHz = 2400500000ull;
constexpr uint64_t kQo100TxLowHz = 2400005000ull;    // above lower beacon + guard
constexpr uint64_t kQo100TxHighHz = 2400490000ull;   // below upper beacon + guard
constexpr uint64_t kQo100DownlinkOffsetHz = 8089500000ull;
constexpr int kLoOffsetHz = 300000;
constexpr int kLoGuardHz = 10000;   // keep carrier / image this far outside 2400.000-2400.500

constexpr int kMinOffsetHz = 300;
constexpr int kMaxOffsetHz = 2700;
constexpr int kDefaultTxVgaDb = 42;
constexpr int kMinIntervalMin = 1;
constexpr int kMaxIntervalMin = 30;
constexpr int kDefaultIntervalMin = 5;

constexpr double kDefaultPowerDb = 0.0;     // digital amplitude, 0 = full (on top of TX VGA)
constexpr double kMinPowerDb = -30.0;
constexpr double kMaxPowerDb = 0.0;
constexpr double kFullScalePeak = 0.80;     // int8 peak at 0 dB power

constexpr double kWatchdogMinSeconds = 5.0;
constexpr double kWatchdogMaxSeconds = 60.0;
constexpr double kWatchdogDefaultSeconds = 15.0;
constexpr double kWatchdogHardMaxSeconds = 60.0;
constexpr double kTxPreRollSeconds = 0.30;
constexpr double kTxTailSeconds = 0.40;
constexpr double kWatchdogMarginSeconds = 1.5;
constexpr double kTxStartInSlot = 0.5;
constexpr double kSchedulerLeadSeconds = 1.0;
constexpr double kInterModeGapSeconds = 0.50;

enum class ModeId { Ft8, Ft4, Ft2, Jtty, Cw, Rtty, Count };
constexpr int kNumModes = static_cast<int>(ModeId::Count);

enum class SlotMode { Even, Odd, Every };

struct ModeInfo {
    ModeId id;
    const char* name;          // short label, e.g. "FT8"
    uint64_t defaultDialHz;
    int defaultOffsetHz;
    double filterHalfWidthHz;  // audio filter is centred on filterCentre()
    double slotSeconds;        // 0 = untimed (start as soon as free)
    bool slotted;
    bool ftxMessage;           // uses the 13-char / standard FT message box
};

// Filter centre: for FSK modes the occupied block is centred; offset is the lowest tone
// (FT8/FT4/FT2/JTTY) or the CW pitch / RTTY mid-point.
inline double modeToneSpacingHz(ModeId id)
{
    switch (id) {
    case ModeId::Ft8: return 6.25;
    case ModeId::Ft4: return 1.0 / 0.048;          // 20.833... Hz
    case ModeId::Ft2: return 1.0 / 0.024;          // 41.666... Hz
    case ModeId::Jtty: return 31.25;
    default: return 0.0;
    }
}

inline int modeToneCount(ModeId id)
{
    switch (id) {
    case ModeId::Ft8: return 8;
    case ModeId::Ft4:
    case ModeId::Ft2:
    case ModeId::Jtty: return 4;
    default: return 1;
    }
}

inline double filterCentreHz(ModeId id, double offsetHz)
{
    const int n = modeToneCount(id);
    if (n <= 1) return offsetHz;   // CW, or RTTY which is already centred on offset
    return offsetHz + 0.5 * (n - 1) * modeToneSpacingHz(id);
}

inline double filterLoHz(ModeId id, double offsetHz, double halfWidthHz)
{
    return filterCentreHz(id, offsetHz) - halfWidthHz;
}

inline double filterHiHz(ModeId id, double offsetHz, double halfWidthHz)
{
    return filterCentreHz(id, offsetHz) + halfWidthHz;
}

// Defaults chosen inside the matching AMSAT-DL segment, spaced so they do not pile up
// on the legacy FT8 dial. Offset is the lowest GFSK tone, the CW pitch, or the RTTY mid-point.
inline const std::array<ModeInfo, kNumModes>& modeTable()
{
    static const std::array<ModeInfo, kNumModes> k = {{
        {ModeId::Ft8,  "FT8",  2400040000ull, 1900, 100.0, 15.00, true,  true},
        {ModeId::Ft4,  "FT4",  2400050000ull, 1900, 100.0,  7.50, true,  true},
        {ModeId::Ft2,  "FT2",  2400060000ull, 1900, 150.0,  3.75, true,  true},
        {ModeId::Jtty, "JTTY", 2400070000ull, 1500, 120.0,  0.00, false, false},
        {ModeId::Cw,   "CW",   2400020000ull,  700,  80.0,  0.00, false, false},
        {ModeId::Rtty, "RTTY", 2400075000ull, 1900, 250.0,  0.00, false, false},
    }};
    return k;
}

inline const ModeInfo& modeInfo(ModeId id)
{
    return modeTable()[static_cast<int>(id)];
}

inline const char* modeName(ModeId id) { return modeInfo(id).name; }

inline double peakLevelFromPowerDb(double powerDb)
{
    const double db = std::clamp(powerDb, kMinPowerDb, kMaxPowerDb);
    return kFullScalePeak * std::pow(10.0, db / 20.0);
}

inline bool isInsideQo100Uplink(uint64_t dialHz, double audioLoHz, double audioHiHz)
{
    const double lo = static_cast<double>(dialHz) + audioLoHz;
    const double hi = static_cast<double>(dialHz) + audioHiHz;
    return lo >= static_cast<double>(kQo100TxLowHz) && hi <= static_cast<double>(kQo100TxHighHz);
}

// Skirt margin around the occupied tones (GFSK sides, CW edges, RTTY AFSK).
constexpr double kOccupiedMarginHz = 25.0;
constexpr double kRttyHalfShiftHz = 85.0;   // 170 Hz shift, centred on the offset

inline void occupiedAudioHz(ModeId id, double offsetHz, double& lo, double& hi)
{
    if (id == ModeId::Cw) {
        lo = offsetHz - kOccupiedMarginHz;
        hi = offsetHz + kOccupiedMarginHz;
        return;
    }
    if (id == ModeId::Rtty) {
        lo = offsetHz - kRttyHalfShiftHz - kOccupiedMarginHz;
        hi = offsetHz + kRttyHalfShiftHz + kOccupiedMarginHz;
        return;
    }
    const double span = (modeToneCount(id) - 1) * modeToneSpacingHz(id);
    lo = offsetHz - kOccupiedMarginHz;
    hi = offsetHz + span + kOccupiedMarginHz;
}

inline void occupiedRfHz(ModeId id, uint64_t dialHz, int offsetHz, double& lo, double& hi)
{
    occupiedAudioHz(id, static_cast<double>(offsetHz), lo, hi);
    lo += static_cast<double>(dialHz);
    hi += static_cast<double>(dialHz);
}

// HackRF LO / carrier leak and the USB I/Q image.
// ifShiftHz is +300 kHz (low-side LO = dial-300 kHz) or -300 kHz (high-side
// LO = dial+300 kHz) or 0 (LO at the dial). The wanted USB tone is always
// at LO + ifShift + audio = dial + audio. The conjugate image is at
// LO - ifShift - audio = dial - 2*ifShift - audio.
inline uint64_t hackRfLoHz(uint64_t dialHz, int ifShiftHz)
{
    const int64_t lo = static_cast<int64_t>(dialHz) - static_cast<int64_t>(ifShiftHz);
    return lo > 0 ? static_cast<uint64_t>(lo) : 0;
}

inline double usbImageRfHz(uint64_t dialHz, double audioHz, int ifShiftHz)
{
    return static_cast<double>(hackRfLoHz(dialHz, ifShiftHz)) - static_cast<double>(ifShiftHz) - audioHz;
}

inline bool rfOutsideNbUplink(double hz)
{
    return hz < static_cast<double>(kQo100UplinkLowHz) - kLoGuardHz ||
           hz > static_cast<double>(kQo100UplinkHighHz) + kLoGuardHz;
}

inline bool loSpursClear(uint64_t dialHz, double audioLoHz, double audioHiHz, int ifShiftHz)
{
    const double lo = static_cast<double>(hackRfLoHz(dialHz, ifShiftHz));
    const double img0 = usbImageRfHz(dialHz, audioLoHz, ifShiftHz);
    const double img1 = usbImageRfHz(dialHz, audioHiHz, ifShiftHz);
    const double iLo = std::min(img0, img1);
    const double iHi = std::max(img0, img1);
    return rfOutsideNbUplink(lo) && rfOutsideNbUplink(iLo) && rfOutsideNbUplink(iHi);
}

struct LoChoice {
    bool ok = false;
    int ifShiftHz = 0;        // +300 kHz, -300 kHz, or 0
    const char* reason = "";  // short, no mode name
};

// Prefer a low-side LO when it keeps the carrier and image outside the
// transponder; otherwise try high-side. If loOffset is off, refuse.
inline LoChoice chooseLoShift(uint64_t dialHz, double audioLoHz, double audioHiHz, bool loOffset)
{
    LoChoice c;
    if (!loOffset) {
        c.reason = "LO offset off: carrier at the dial";
        return c;
    }
    if (loSpursClear(dialHz, audioLoHz, audioHiHz, kLoOffsetHz)) {
        c.ok = true;
        c.ifShiftHz = kLoOffsetHz;
        return c;
    }
    if (loSpursClear(dialHz, audioLoHz, audioHiHz, -kLoOffsetHz)) {
        c.ok = true;
        c.ifShiftHz = -kLoOffsetHz;
        return c;
    }
    c.reason = "LO leak inside transponder";
    return c;
}

inline LoChoice chooseLoShift(ModeId id, uint64_t dialHz, int offsetHz, bool loOffset)
{
    double aLo = 0.0, aHi = 0.0;
    occupiedAudioHz(id, static_cast<double>(offsetHz), aLo, aHi);
    return chooseLoShift(dialHz, aLo, aHi, loOffset);
}

struct BandplanResult {
    bool ok = false;
    const char* reason = "";   // short, no mode name; e.g. "middle beacon guard"
};

namespace detail {

struct BandZone {
    uint64_t loHz;
    uint64_t hiHz;          // inclusive
    bool noGo;
    bool allowsCw;
    bool allowsDigi;
    const char* reason;     // no-go name, or segment name when the mode is not allowed
};

inline const BandZone* bandZones(int& n)
{
    // Half-open [lo, hi). A span must have positive overlap with a zone.
    // The last hi is 1 Hz past 2400.500 so that exact 2400.500 still counts.
    static const BandZone k[] = {
        {2400000000ull, 2400005000ull, true,  false, false, "lower beacon"},
        {2400005000ull, 2400040000ull, false, true,  false, "CW only"},
        {2400040000ull, 2400080000ull, false, false, true,  "digi 500 Hz"},
        {2400080000ull, 2400150000ull, false, false, true,  "digi 2700 Hz"},
        {2400150000ull, 2400245000ull, false, false, false, "SSB only"},
        {2400245000ull, 2400255000ull, true,  false, false, "middle beacon guard"},
        {2400255000ull, 2400350000ull, false, false, false, "SSB only"},
        {2400350000ull, 2400357500ull, true,  false, false, "broadcast"},
        {2400357500ull, 2400365000ull, true,  false, false, "emergency"},
        {2400365000ull, 2400490000ull, false, true,  true,  "mixed"},
        {2400490000ull, 2400497000ull, true,  false, false, "multimedia beacon"},
        {2400497000ull, 2400500001ull, true,  false, false, "upper beacon"},
    };
    n = int(sizeof k / sizeof k[0]);
    return k;
}

inline bool rangesOverlap(double lo, double hi, uint64_t zLo, uint64_t zHi)
{
    // Positive-length overlap with a half-open zone: lo < zHi && hi > zLo.
    return lo < static_cast<double>(zHi) && hi > static_cast<double>(zLo);
}

}  // namespace detail

inline bool modeIsCw(ModeId id) { return id == ModeId::Cw; }

inline BandplanResult checkBandplan(ModeId id, uint64_t dialHz, int offsetHz)
{
    BandplanResult r;
    double lo = 0.0, hi = 0.0;
    occupiedRfHz(id, dialHz, offsetHz, lo, hi);
    const double nbLo = static_cast<double>(kQo100UplinkLowHz);
    const double nbHi = static_cast<double>(kQo100UplinkHighHz);
    if (!(hi >= lo) || lo < nbLo || hi > nbHi) {
        r.reason = "outside NB uplink";
        return r;
    }

    int n = 0;
    const auto* z = detail::bandZones(n);
    const char* noGo = nullptr;
    const char* wrong = nullptr;
    const bool cw = modeIsCw(id);
    for (int i = 0; i < n; ++i) {
        if (!detail::rangesOverlap(lo, hi, z[i].loHz, z[i].hiHz)) continue;
        if (z[i].noGo) {
            if (!noGo) noGo = z[i].reason;
            continue;
        }
        const bool allowed = cw ? z[i].allowsCw : z[i].allowsDigi;
        if (!allowed && !wrong) wrong = z[i].reason;
    }
    if (noGo) {
        r.reason = noGo;
        return r;
    }
    if (wrong) {
        r.reason = wrong;
        return r;
    }
    r.ok = true;
    return r;
}

inline std::string bandplanError(ModeId id, uint64_t dialHz, int offsetHz)
{
    const auto r = checkBandplan(id, dialHz, offsetHz);
    if (r.ok) return {};
    return std::string(modeName(id)) + ": " + r.reason;
}

inline double requiredWatchdogSeconds(double txDurationSeconds)
{
    return std::min(kWatchdogHardMaxSeconds,
                    kTxPreRollSeconds + txDurationSeconds + kTxTailSeconds + kWatchdogMarginSeconds);
}

constexpr const char* kDefaultFtxMessage = "CQ G0TTV JO02";
constexpr const char* kDefaultTextMessage = "CQ CQ DE G0TTV G0TTV JO02 K";
