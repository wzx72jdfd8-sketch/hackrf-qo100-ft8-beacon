#include "TxWatchdog.h"

#include <cstdio>

int64_t TxWatchdog::nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void TxWatchdog::start(Actions actions, std::chrono::milliseconds killWait)
{
    shutdown();
    actions_ = std::move(actions);
    killWait_ = killWait;
    quit_ = false;
    thread_ = std::thread(&TxWatchdog::loop, this);
}

void TxWatchdog::shutdown()
{
    quit_ = true;
    if (thread_.joinable()) thread_.join();
    // Helper threads stuck inside a driver call are abandoned rather than joined.
    for (auto* p : {&killer_, &resetter_}) {
        if (!p->joinable()) continue;
        const bool done = (p == &killer_ ? killerDone_ : resetterDone_).load();
        if (done) p->join(); else p->detach();
    }
}

void TxWatchdog::txStarting()
{
    int64_t t = nowNs();
    if (t == 0) t = 1;
    onSinceNs_.store(t);
}

void TxWatchdog::txStopped() { onSinceNs_.store(0); }

double TxWatchdog::onAirSeconds() const
{
    const int64_t s = onSinceNs_.load();
    return s ? (nowNs() - s) / 1e9 : 0.0;
}

void TxWatchdog::setLimitSeconds(double s)
{
    if (s > 0) limitMs_.store(static_cast<int64_t>(s * 1000.0 + 0.5));
}

void TxWatchdog::rearm()
{
    if (!hung_.load()) tripped_.store(false);
}

void TxWatchdog::loop()
{
    while (!quit_.load()) {
        const int64_t since = onSinceNs_.load();
        if (since && !tripped_.load()) {
            const double on = (nowNs() - since) / 1e9;
            if (on * 1000.0 > static_cast<double>(limitMs_.load())) trip(on);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

// Runs fn on its own thread and waits at most killWait_. Returns true if it finished.
bool TxWatchdog::runBounded(const std::function<void()>& fn, std::thread& slot, std::atomic<bool>& doneFlag)
{
    if (!fn) return false;
    if (slot.joinable()) {
        if (!doneFlag.load()) return false;   // previous attempt is still stuck in the driver
        slot.join();
    }
    doneFlag = false;
    slot = std::thread([fn, &doneFlag] {
        try { fn(); } catch (...) {}
        doneFlag = true;
    });
    const auto deadline = std::chrono::steady_clock::now() + killWait_;
    while (!doneFlag.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return doneFlag.load();
}

void TxWatchdog::trip(double onSeconds)
{
    tripped_ = true;
    trips_++;
    const bool cut = runBounded(actions_.cutPower, killer_, killerDone_);
    bool off = cut && !onAir();
    bool resetTried = false, resetOk = false;
    if (!off) {
        resetTried = static_cast<bool>(actions_.resetDevice);
        resetOk = runBounded(actions_.resetDevice, resetter_, resetterDone_);
        if (resetOk) {
            txStopped();
            off = true;
        }
    }
    hung_ = !off;

    char buf[400];
    if (off)
        std::snprintf(buf, sizeof buf,
                      "TX WATCHDOG TRIPPED: HackRF was on air %.1f s (limit %.1f s). TX forced OFF%s (stop TX, gain 0 dB, RF amp off). "
                      "Beacon stopped - check the setup, then click Start again.",
                      onSeconds, limitSeconds(), resetOk ? " by resetting the HackRF" : "");
    else
        std::snprintf(buf, sizeof buf,
                      "TX WATCHDOG TRIPPED: HackRF was on air %.1f s (limit %.1f s) and did NOT respond to stop%s. "
                      "UNPLUG THE HACKRF USB CABLE / POWER OFF THE PA NOW, then restart the app.",
                      onSeconds, limitSeconds(), resetTried ? " or reset" : "");
    if (actions_.onTrip) actions_.onTrip(buf, off);
}
