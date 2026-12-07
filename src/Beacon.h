#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "HackRfTx.h"
#include "Modes.h"
#include "TxWatchdog.h"

enum class BeaconState { Stopped, Preparing, Waiting, Transmitting, Error };

struct ModeSettings {
    bool enabled = false;
    uint64_t dialHz = 0;
    int offsetHz = 0;
    std::string message;
};

struct BeaconConfig {
    std::array<ModeSettings, kNumModes> modes{};
    int txVgaDb = kDefaultTxVgaDb;
    bool ampOn = false;
    bool loOffset = true;
    SlotMode slot = SlotMode::Even;
    int intervalMin = kDefaultIntervalMin;
    double txCutoffSeconds = kWatchdogDefaultSeconds;
    double powerDb = kDefaultPowerDb;
};

struct BeaconStatus {
    BeaconState state = BeaconState::Stopped;
    double nextTxUtc = 0.0;
    double lastTxUtc = 0.0;
    int txCount = 0;
    double progress = 0.0;
    std::string deviceText;
    std::string lastError;
    bool watchdogTripped = false;
    bool txNotConfirmedOff = false;
    bool engineHung = false;
    double onAirSeconds = 0.0;
    ModeId currentMode = ModeId::Ft8;
    double txDuration = 0.0;
    std::string currentModeName;
};

bool slotMatches(long long slotIndex, SlotMode mode);
double utcNowSeconds();
// Start time of the first slot of the given kind whose TX start (slot + 0.5 s)
// is at least minLeadSeconds after `earliest`.
double nextSlotStart(double earliest, SlotMode mode, double minLeadSeconds, double slotSeconds,
                     double txStartInSlot = kTxStartInSlot);

class BeaconEngine {
public:
    BeaconEngine();
    ~BeaconEngine();

    bool start(const BeaconConfig& cfg, std::string& error);
    void stop();
    bool running() const { return thread_.joinable(); }

    void setGain(int txVgaDb);
    void setIntervalMinutes(int minutes);
    void setTxCutoffSeconds(double s);
    void emergencyOff();
    static void emergencyOffAll();
    BeaconStatus status() const;
    bool probe(std::string& text, std::string& error);

private:
    struct Prepared {
        ModeId mode = ModeId::Ft8;
        uint64_t dialHz = 0;
        int offsetHz = 0;
        int ifShiftHz = 0;
        double duration = 0;
        std::vector<int8_t> iq;
    };

    void run(BeaconConfig cfg);
    bool waitUntil(double utc);
    void setState(BeaconState s);
    void fail(const std::string& e);
    void onWatchdogTrip(const std::string& message, bool txOff);

    HackRfLibrary lib_;
    HackRfTx tx_;
    TxWatchdog watchdog_;
    std::thread thread_;
    std::atomic<bool> runDone_{true};
    std::atomic<bool> engineHung_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<int> gain_{kDefaultTxVgaDb};
    std::atomic<int> intervalMin_{kDefaultIntervalMin};
    std::mutex waitMu_;
    std::condition_variable waitCv_;
    mutable std::mutex statusMu_;
    BeaconStatus status_;
    std::vector<Prepared> queue_;
};
