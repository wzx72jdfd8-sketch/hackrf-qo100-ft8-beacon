#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

// Independent transmit watchdog.
//
// The TX code calls txStarting() just BEFORE hackrf_start_tx and txStopped() after
// hackrf_stop_tx has returned. Both are lock-free (one atomic store). A dedicated thread
// checks the wall-clock on-air time every 20 ms; it never takes any lock used by the TX
// path, the HackRF callback or the UI, so a hang there cannot stop it.
//
// If the HackRF has been on air longer than the limit the watchdog trips:
//   1. cutPower()  (gain 0, amp off, hackrf_stop_tx) runs on a helper thread; the watchdog
//      waits at most killWait for it, so a hung libhackrf/libusb call cannot block it;
//   2. if cutPower() did not finish (or TX is still flagged on), resetDevice()
//      (hackrf_reset: reboots the HackRF MCU, which ends TX) runs the same way;
//   3. onTrip() is told what happened. The watchdog stays tripped (no further action,
//      no new TX allowed) until rearm() is called by a new Start.
class TxWatchdog {
public:
    struct Actions {
        std::function<void()> cutPower;     // may hang: called on a helper thread
        std::function<void()> resetDevice;  // may hang: called on a helper thread; may be empty
        std::function<void(const std::string& message, bool txConfirmedOff)> onTrip;
    };

    static constexpr double kDefaultLimitSeconds = 15.0;
    static constexpr double kMinLimitSeconds = 5.0;    // short modes (FT2/FT4); UI also clamps to [5, 60]
    static constexpr double kMaxLimitSeconds = 60.0;   // hard cap for long CW/RTTY

    TxWatchdog() = default;
    ~TxWatchdog() { shutdown(); }
    TxWatchdog(const TxWatchdog&) = delete;
    TxWatchdog& operator=(const TxWatchdog&) = delete;

    void start(Actions actions, std::chrono::milliseconds killWait = std::chrono::milliseconds(3000));
    void shutdown();

    void txStarting();   // lock-free
    void txStopped();    // lock-free
    bool onAir() const { return onSinceNs_.load() != 0; }
    double onAirSeconds() const;

    void setLimitSeconds(double s);   // any positive value; the UI clamps to [kMin, kMax]
    double limitSeconds() const { return limitMs_.load() / 1000.0; }

    bool tripped() const { return tripped_.load(); }
    bool deviceHung() const { return hung_.load(); }   // TX could not be confirmed off
    int tripCount() const { return trips_.load(); }
    void rearm();   // clears a trip (not a hung device) before a new Start

private:
    void loop();
    void trip(double onSeconds);
    bool runBounded(const std::function<void()>& fn, std::thread& slot, std::atomic<bool>& doneFlag);

    static int64_t nowNs();

    Actions actions_;
    std::chrono::milliseconds killWait_{3000};
    std::thread thread_, killer_, resetter_;
    std::atomic<bool> killerDone_{true}, resetterDone_{true};
    std::atomic<bool> quit_{false};
    std::atomic<int64_t> onSinceNs_{0};
    std::atomic<int64_t> limitMs_{15000};
    std::atomic<bool> tripped_{false}, hung_{false};
    std::atomic<int> trips_{0};
};
