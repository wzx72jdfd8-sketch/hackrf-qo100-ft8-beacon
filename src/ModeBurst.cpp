#include "ModeBurst.h"

#include "CwEncoder.h"
#include "RttyEncoder.h"

#include <stdexcept>

namespace {

std::vector<float> rawAudio(const ModeBurstSpec& spec)
{
    switch (spec.mode) {
    case ModeId::Ft8:
        return iq::synthesizeGfsk(spec.ft8tones.data(), ft8::kNumSymbols, ft8::kSymbolSeconds, ft8::kToneSpacingHz,
                                  spec.offsetHz, iq::kGfskBt, iq::kAudioRate, -1);
    case ModeId::Ft4:
        return iq::synthesizeGfsk(spec.ft4tones.data(), ft4::kNumSymbols, ft4::kSymbolSeconds, ft4::kToneSpacingHz,
                                  spec.offsetHz, ft4::kGfskBt, iq::kAudioRate, -1);
    case ModeId::Ft2:
        return iq::synthesizeGfsk(spec.ft4tones.data(), ft4::kNumSymbols, ft4::kFt2SymbolSeconds, ft4::kFt2ToneSpacingHz,
                                  spec.offsetHz, ft4::kFt2GfskBt, iq::kAudioRate, -1);
    case ModeId::Jtty:
        if (spec.jttyTones.empty()) return {};
        return iq::synthesizeGfsk(spec.jttyTones.data(), static_cast<int>(spec.jttyTones.size()), jtty::kSymbolSeconds,
                                  jtty::kToneSpacingHz, spec.offsetHz, jtty::kGfskBt, iq::kAudioRate, jtty::kRampSamples);
    case ModeId::Cw:
        return cw::synthesize(spec.message, spec.offsetHz, iq::kAudioRate);
    case ModeId::Rtty:
        return rtty::synthesize(spec.message, spec.offsetHz, iq::kAudioRate);
    default:
        return {};
    }
}

}  // namespace

double plannedDurationSeconds(ModeId mode, const std::string& message)
{
    switch (mode) {
    case ModeId::Ft8: return ft8::kTxSeconds;
    case ModeId::Ft4: return ft4::kTxSeconds;
    case ModeId::Ft2: return ft4::kFt2TxSeconds;
    case ModeId::Jtty: {
        const auto r = jtty::encodeMessage(message);
        return r.ok ? r.durationSeconds : 0.0;
    }
    case ModeId::Cw: {
        const auto r = cw::plan(message);
        return r.ok ? r.durationSeconds : 0.0;
    }
    case ModeId::Rtty: {
        const auto r = rtty::plan(message);
        return r.ok ? r.durationSeconds : 0.0;
    }
    default: return 0.0;
    }
}

ModeBurst buildModeBurst(const ModeBurstSpec& spec)
{
    const auto& info = modeInfo(spec.mode);
    const auto raw = rawAudio(spec);
    if (raw.empty()) throw std::invalid_argument("no audio for mode");
    iq::BurstSettings bs;
    bs.offsetHz = spec.offsetHz;
    bs.ifShiftHz = spec.ifShiftHz;
    bs.peakLevel = peakLevelFromPowerDb(spec.powerDb);
    ModeBurst out;
    out.filterHalfWidthHz = info.filterHalfWidthHz;
    out.filterCentreHz = filterCentreHz(spec.mode, spec.offsetHz);
    out.filterLoHz = filterLoHz(spec.mode, spec.offsetHz, info.filterHalfWidthHz);
    out.filterHiHz = filterHiHz(spec.mode, spec.offsetHz, info.filterHalfWidthHz);
    out.durationSeconds = static_cast<double>(raw.size()) / iq::kAudioRate;
    out.burst = iq::buildBurstFromAudio(raw, out.filterCentreHz, out.filterHalfWidthHz, bs);
    return out;
}

std::vector<float> modeAudio(const ModeBurstSpec& spec)
{
    return buildModeBurst(spec).burst.audio;
}
