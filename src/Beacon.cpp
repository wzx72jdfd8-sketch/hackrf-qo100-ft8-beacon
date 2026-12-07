#include "Beacon.h"

#include <cstring>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "CwEncoder.h"
#include "Ft4Encoder.h"
#include "Ft8Encoder.h"
#include "JttyEncoder.h"
#include "ModeBurst.h"
#include "RttyEncoder.h"

double utcNowSeconds()
{
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}

bool slotMatches(long long slotIndex, SlotMode mode)
{
    switch (mode) {
    case SlotMode::Even: return slotIndex % 2 == 0;
    case SlotMode::Odd: return slotIndex % 2 == 1;
    default: return true;
    }
}

double nextSlotStart(double earliest, SlotMode mode, double minLeadSeconds, double slotSeconds, double txStartInSlot)
{
    const double slot = slotSeconds > 0.0 ? slotSeconds : 15.0;
    long long k = static_cast<long long>(std::floor(earliest / slot));
    for (;; ++k) {
        const double s = k * slot;
        if (slotMatches(k, mode) && s + txStartInSlot - earliest >= minLeadSeconds) return s;
    }
}

namespace {
std::atomic<BeaconEngine*> g_engine{nullptr};

bool encodeForMode(ModeId mode, const std::string& message, ModeBurstSpec& spec, std::string& error)
{
    spec.mode = mode;
    spec.message = message;
    if (modeInfo(mode).ftxMessage) {
        if (mode == ModeId::Ft8) {
            const auto r = ft8::encodeMessage(message);
            if (!r.ok) { error = r.error; return false; }
            spec.ft8tones = r.tones;
            spec.message = r.normalized;
        } else {
            const auto r = ft4::encodeMessage(message);
            if (!r.ok) { error = r.error; return false; }
            spec.ft4tones = r.tones;
            spec.message = r.normalized;
        }
    } else if (mode == ModeId::Jtty) {
        const auto r = jtty::encodeMessage(message);
        if (!r.ok) { error = r.error; return false; }
        spec.jttyTones = r.tones;
        spec.message = r.normalized;
    } else if (mode == ModeId::Cw) {
        const auto r = cw::plan(message);
        if (!r.ok) { error = r.error; return false; }
        spec.message = r.normalized;
    } else if (mode == ModeId::Rtty) {
        const auto r = rtty::plan(message);
        if (!r.ok) { error = r.error; return false; }
        spec.message = r.normalized;
    }
    return true;
}
}  // namespace

BeaconEngine::BeaconEngine() : tx_(lib_)
{
    tx_.setWatchdog(&watchdog_);
    TxWatchdog::Actions a;
    a.cutPower = [this] { tx_.emergencyOff(); };
    a.resetDevice = [this] { tx_.emergencyReset(); };
    a.onTrip = [this](const std::string& m, bool off) { onWatchdogTrip(m, off); };
    watchdog_.start(std::move(a));
    g_engine = this;
}

BeaconEngine::~BeaconEngine()
{
    stop();
    tx_.emergencyOff();
    watchdog_.shutdown();
    BeaconEngine* self = this;
    g_engine.compare_exchange_strong(self, nullptr);
}

void BeaconEngine::emergencyOff() { tx_.emergencyOff(); }

void BeaconEngine::emergencyOffAll()
{
    if (BeaconEngine* e = g_engine.load()) e->emergencyOff();
}

void BeaconEngine::setTxCutoffSeconds(double s)
{
    watchdog_.setLimitSeconds(std::clamp(s, kWatchdogMinSeconds, kWatchdogMaxSeconds));
}

void BeaconEngine::onWatchdogTrip(const std::string& message, bool txOff)
{
    stopRequested_ = true;
    waitCv_.notify_all();
    std::lock_guard<std::mutex> lock(statusMu_);
    status_.state = BeaconState::Error;
    status_.watchdogTripped = true;
    status_.txNotConfirmedOff = !txOff;
    status_.lastError = message;
}

void BeaconEngine::setState(BeaconState s)
{
    std::lock_guard<std::mutex> lock(statusMu_);
    status_.state = s;
}

void BeaconEngine::fail(const std::string& e)
{
    std::lock_guard<std::mutex> lock(statusMu_);
    status_.state = BeaconState::Error;
    status_.lastError = e;
}

BeaconStatus BeaconEngine::status() const
{
    std::lock_guard<std::mutex> lock(statusMu_);
    BeaconStatus s = status_;
    if (s.state == BeaconState::Transmitting) s.progress = tx_.burstProgress();
    s.onAirSeconds = watchdog_.onAirSeconds();
    s.engineHung = engineHung_.load();
    if (watchdog_.deviceHung()) s.txNotConfirmedOff = true;
    return s;
}

bool BeaconEngine::probe(std::string& text, std::string& error)
{
    if (running()) { error = "stop the beacon first"; return false; }
    HackRfInfo info;
    if (!tx_.open(info, error)) return false;
    tx_.close();
    text = "HackRF found, serial " + (info.serial.empty() ? std::string("?") : info.serial) +
           ", firmware " + (info.firmware.empty() ? std::string("?") : info.firmware);
    std::lock_guard<std::mutex> lock(statusMu_);
    status_.deviceText = text;
    return true;
}

bool BeaconEngine::start(const BeaconConfig& cfg, std::string& error)
{
    if (running()) { error = "already running"; return false; }
    if (engineHung_) {
        error = "the previous beacon thread is stuck - close and restart the app (unplug the HackRF if it is still on air)";
        return false;
    }
    if (watchdog_.deviceHung()) { error = "the HackRF did not respond to the TX watchdog - unplug it and restart the app"; return false; }
    if (watchdog_.onAir() || tx_.streaming()) { error = "HackRF is still transmitting - refusing to start a second TX"; return false; }

    int n = 0;
    for (int i = 0; i < kNumModes; ++i) {
        if (!cfg.modes[static_cast<size_t>(i)].enabled) continue;
        ++n;
        const auto& m = cfg.modes[static_cast<size_t>(i)];
        const ModeId id = static_cast<ModeId>(i);
        const auto& info = modeInfo(id);
        const auto bp = checkBandplan(id, m.dialHz, m.offsetHz);
        if (!bp.ok) {
            error = std::string(info.name) + ": " + bp.reason;
            return false;
        }
        const auto lo = chooseLoShift(id, m.dialHz, m.offsetHz, cfg.loOffset);
        if (!lo.ok) {
            error = (std::strcmp(lo.reason, "LO offset off: carrier at the dial") == 0)
                        ? std::string(lo.reason)
                        : std::string(info.name) + ": " + lo.reason;
            return false;
        }
        const double dur = plannedDurationSeconds(id, m.message);
        if (dur <= 0.0) { error = std::string(info.name) + ": cannot encode message"; return false; }
        if (dur > kWatchdogHardMaxSeconds - kTxPreRollSeconds - kTxTailSeconds - 0.5) {
            error = std::string(info.name) + ": message is longer than the 60 s hard TX limit";
            return false;
        }
        const double need = requiredWatchdogSeconds(dur);
        if (cfg.txCutoffSeconds + 1e-6 < need) {
            char b[128];
            std::snprintf(b, sizeof b, "%s needs a TX cutoff of at least %.0f s (message %.1f s)", info.name, std::ceil(need),
                          dur);
            error = b;
            return false;
        }
    }
    if (n == 0) { error = "enable at least one mode"; return false; }

    watchdog_.rearm();
    setTxCutoffSeconds(cfg.txCutoffSeconds);
    stopRequested_ = false;
    gain_ = cfg.txVgaDb;
    intervalMin_ = std::clamp(cfg.intervalMin, kMinIntervalMin, kMaxIntervalMin);
    {
        std::lock_guard<std::mutex> lock(statusMu_);
        status_.state = BeaconState::Preparing;
        status_.lastError.clear();
        status_.nextTxUtc = 0.0;
        status_.progress = 0.0;
        status_.txCount = 0;
        status_.watchdogTripped = false;
        status_.txNotConfirmedOff = false;
        status_.txDuration = 0;
        status_.currentModeName.clear();
    }
    runDone_ = false;
    thread_ = std::thread([this, cfg] {
        run(cfg);
        runDone_ = true;
    });
    return true;
}

void BeaconEngine::stop()
{
    stopRequested_ = true;
    waitCv_.notify_all();
    if (thread_.joinable()) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        while (!runDone_.load() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (runDone_.load()) {
            thread_.join();
        } else {
            thread_.detach();
            engineHung_ = true;
            tx_.emergencyOff();
            std::lock_guard<std::mutex> lock(statusMu_);
            status_.state = BeaconState::Error;
            status_.lastError = "Beacon thread did not stop; TX forced off. Restart the app.";
            return;
        }
    }
    tx_.close();
    std::lock_guard<std::mutex> lock(statusMu_);
    if (status_.state != BeaconState::Error) status_.state = BeaconState::Stopped;
    status_.nextTxUtc = 0.0;
    status_.progress = 0.0;
}

void BeaconEngine::setGain(int db)
{
    gain_ = std::clamp(db, 0, 47);
    std::string e;
    if (!tx_.setGain(static_cast<uint32_t>(gain_.load()), e)) fail(e);
}

void BeaconEngine::setIntervalMinutes(int minutes) { intervalMin_ = std::clamp(minutes, kMinIntervalMin, kMaxIntervalMin); }

bool BeaconEngine::waitUntil(double utc)
{
    std::unique_lock<std::mutex> lock(waitMu_);
    for (;;) {
        if (stopRequested_) return false;
        const double left = utc - utcNowSeconds();
        if (left <= 0.0) return true;
        const auto chunk = std::chrono::milliseconds(static_cast<int>(std::min(left, 0.05) * 1000.0) + 1);
        waitCv_.wait_for(lock, chunk);
    }
}

void BeaconEngine::run(BeaconConfig cfg)
{
    queue_.clear();
    try {
        for (int i = 0; i < kNumModes; ++i) {
            if (!cfg.modes[static_cast<size_t>(i)].enabled) continue;
            const auto& m = cfg.modes[static_cast<size_t>(i)];
            const ModeId id = static_cast<ModeId>(i);
            ModeBurstSpec spec;
            std::string encErr;
            if (!encodeForMode(id, m.message, spec, encErr)) {
                fail(std::string(modeName(id)) + ": " + encErr);
                return;
            }
            spec.offsetHz = m.offsetHz;
            const auto lo = chooseLoShift(id, m.dialHz, m.offsetHz, cfg.loOffset);
            if (!lo.ok) {
                fail((std::strcmp(lo.reason, "LO offset off: carrier at the dial") == 0)
                         ? std::string(lo.reason)
                         : std::string(modeName(id)) + ": " + lo.reason);
                return;
            }
            spec.ifShiftHz = lo.ifShiftHz;
            spec.powerDb = cfg.powerDb;
            const ModeBurst built = buildModeBurst(spec);
            Prepared p;
            p.mode = id;
            p.dialHz = m.dialHz;
            p.offsetHz = m.offsetHz;
            p.ifShiftHz = lo.ifShiftHz;
            p.duration = built.durationSeconds;
            p.iq = std::move(built.burst.iq);
            queue_.push_back(std::move(p));
        }
    } catch (const std::exception& e) {
        fail(std::string("building I/Q failed: ") + e.what());
        return;
    }
    if (queue_.empty()) { fail("no modes enabled"); return; }
    if (stopRequested_) return;

    std::string error;
    HackRfInfo info;
    if (!tx_.open(info, error)) { fail(error); return; }
    {
        std::lock_guard<std::mutex> lock(statusMu_);
        status_.deviceText = "HackRF serial " + (info.serial.empty() ? std::string("?") : info.serial) +
                             ", firmware " + (info.firmware.empty() ? std::string("?") : info.firmware);
    }

    constexpr double kLead = kSchedulerLeadSeconds;
    constexpr double kPreRoll = kTxPreRollSeconds;
    constexpr double kTail = kTxTailSeconds;

    double cycleOrigin = 0.0;
    double earliest = utcNowSeconds();
    size_t idx = 0;
    while (!stopRequested_) {
        const Prepared& item = queue_[idx];
        const auto& infoMode = modeInfo(item.mode);
        double txStart = 0.0;
        double slotT = 0.0;
        const double now0 = utcNowSeconds();
        if (infoMode.slotted) {
            slotT = nextSlotStart(earliest, cfg.slot, 0.0, infoMode.slotSeconds);
            if (slotT + kTxStartInSlot - now0 < kLead)
                slotT = nextSlotStart(now0, cfg.slot, kLead, infoMode.slotSeconds);
            txStart = slotT + kTxStartInSlot;
        } else {
            txStart = std::max(earliest, now0 + kLead);
        }
        if (idx == 0) cycleOrigin = infoMode.slotted ? slotT : txStart;

        {
            std::lock_guard<std::mutex> lock(statusMu_);
            status_.state = BeaconState::Waiting;
            status_.nextTxUtc = txStart;
            status_.progress = 0.0;
            status_.currentMode = item.mode;
            status_.currentModeName = infoMode.name;
            status_.txDuration = item.duration;
        }
        if (!waitUntil(txStart - kPreRoll)) break;

        if (tx_.streaming() || watchdog_.onAir()) {
            tx_.stopTx();
            {
                std::lock_guard<std::mutex> lock(statusMu_);
                status_.lastError = "scheduler found the HackRF still transmitting at the next slot - stopped it and skipped the slot";
            }
            if (tx_.streaming() || watchdog_.onAir()) break;
            earliest = utcNowSeconds() + 1.0;
            continue;
        }
        if (watchdog_.tripped()) break;

        const uint64_t loHz = hackRfLoHz(item.dialHz, item.ifShiftHz);
        if (!tx_.configure(loHz, static_cast<uint32_t>(gain_.load()), cfg.ampOn, error)) { fail(error); break; }

        const auto lead = static_cast<int64_t>(std::llround((txStart - utcNowSeconds()) * iq::kHackRfRate));
        if (!tx_.startBurst(&item.iq, lead, error)) { fail(error); break; }
        setState(BeaconState::Transmitting);
        const double softEnd = txStart + item.duration + 1.5;
        bool overran = false;
        while (!stopRequested_ && !tx_.burstDone()) {
            if (utcNowSeconds() > softEnd) { overran = true; break; }
            waitUntil(utcNowSeconds() + 0.05);
        }
        if (!stopRequested_ && !overran) waitUntil(utcNowSeconds() + kTail);
        tx_.stopTx();
        if (overran) { fail("TX burst did not complete in time (USB stalled?) - TX stopped, beacon stopped"); break; }
        if (stopRequested_) break;
        {
            std::lock_guard<std::mutex> lock(statusMu_);
            status_.txCount++;
            status_.lastTxUtc = txStart;
        }

        idx = (idx + 1) % queue_.size();
        if (idx == 0) {
            earliest = cycleOrigin + intervalMin_.load() * 60.0;
            if (earliest < utcNowSeconds() + kLead) earliest = utcNowSeconds() + kInterModeGapSeconds;
        } else {
            earliest = utcNowSeconds() + kInterModeGapSeconds;
        }
    }
    tx_.close();
}
