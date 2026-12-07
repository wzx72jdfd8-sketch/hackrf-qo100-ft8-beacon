#pragma once

#include "Ft4Encoder.h"
#include "Ft8Encoder.h"
#include "IqUsb.h"
#include "JttyEncoder.h"
#include "Modes.h"

#include <string>

struct ModeBurstSpec {
    ModeId mode = ModeId::Ft8;
    std::string message;          // FT message or text message, already validated
    ft8::Tones ft8tones{};
    ft4::Tones ft4tones{};
    std::vector<uint8_t> jttyTones;
    double offsetHz = 1900.0;
    double ifShiftHz = 0.0;
    double powerDb = 0.0;
};

struct ModeBurst {
    iq::Burst burst;
    double durationSeconds = 0.0;
    double filterCentreHz = 0.0;
    double filterHalfWidthHz = 0.0;
    double filterLoHz = 0.0;
    double filterHiHz = 0.0;
};

// Expected on-air duration of the encoded message (no pre-roll / tail).
double plannedDurationSeconds(ModeId mode, const std::string& message);

// Synthesize USB audio + HackRF I/Q for one mode. Throws std::invalid_argument on failure.
ModeBurst buildModeBurst(const ModeBurstSpec& spec);

// Audio only (for WAV export), already passed through the USB bandpass.
std::vector<float> modeAudio(const ModeBurstSpec& spec);
