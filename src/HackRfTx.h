#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <hackrf.h>   // libhackrf-dev (pkg-config libhackrf)
#include "TxWatchdog.h"

// Thin table over the linked libhackrf (same interface as the Windows build, where the
// DLL is loaded at run time). hackrf_reset is looked up with dlsym because very old
// libhackrf versions lack it.
class HackRfLibrary {
public:
    HackRfLibrary() = default;
    ~HackRfLibrary();
    HackRfLibrary(const HackRfLibrary&) = delete;
    HackRfLibrary& operator=(const HackRfLibrary&) = delete;

    bool load(std::string& error);
    bool loaded() const { return initialised_; }


    int (*init)() = nullptr;
    int (*exit)() = nullptr;
    int (*open)(hackrf_device**) = nullptr;
    int (*close)(hackrf_device*) = nullptr;
    int (*setFreq)(hackrf_device*, uint64_t) = nullptr;
    int (*setSampleRate)(hackrf_device*, double) = nullptr;
    int (*setBasebandFilterBandwidth)(hackrf_device*, uint32_t) = nullptr;
    uint32_t (*computeBasebandFilterBw)(uint32_t) = nullptr;
    int (*setTxVgaGain)(hackrf_device*, uint32_t) = nullptr;
    int (*setAmpEnable)(hackrf_device*, uint8_t) = nullptr;
    int (*setAntennaEnable)(hackrf_device*, uint8_t) = nullptr;
    int (*startTx)(hackrf_device*, hackrf_sample_block_cb_fn, void*) = nullptr;
    int (*stopTx)(hackrf_device*) = nullptr;
    int (*isStreaming)(hackrf_device*) = nullptr;
    const char* (*errorName)(enum hackrf_error) = nullptr;
    int (*boardPartIdSerialNoRead)(hackrf_device*, read_partid_serialno_t*) = nullptr;
    int (*versionStringRead)(hackrf_device*, char*, uint8_t) = nullptr;
    int (*reset)(hackrf_device*) = nullptr;   // optional (hackrf_reset), used only by the watchdog

private:
    bool initialised_ = false;
};

struct HackRfInfo {
    std::string serial;
    std::string firmware;
};

// One open HackRF in TX configuration. Close/stop happen in the destructor.
class HackRfTx {
public:
    explicit HackRfTx(HackRfLibrary& lib) : lib_(lib) {}
    void setWatchdog(TxWatchdog* wd) { wd_ = wd; }
    ~HackRfTx();
    HackRfTx(const HackRfTx&) = delete;
    HackRfTx& operator=(const HackRfTx&) = delete;

    bool open(HackRfInfo& info, std::string& error);
    void close();
    bool isOpen() const { return dev_ != nullptr; }

    // loHz is the hardware LO; sample rate is fixed at 2.4 MS/s.
    bool configure(uint64_t loHz, uint32_t txVgaDb, bool ampOn, std::string& error);
    bool setGain(uint32_t txVgaDb, std::string& error);

    // Streams leadSamples of zeros, then burst (interleaved int8 I/Q), then zeros.
    bool startBurst(const std::vector<int8_t>* burst, int64_t leadSamples, std::string& error);
    bool burstDone() const { return done_.load(); }
    double burstProgress() const;
    void stopTx();
    bool streaming() const { return streaming_.load(); }

    // Watchdog / shutdown path. Never waits more than ~0.3 s for the normal lock; if the
    // lock is held by a stuck call it goes straight to libhackrf: gain 0, amp off,
    // hackrf_stop_tx. Also makes the USB callback stop feeding samples.
    void emergencyOff();
    // Last resort: hackrf_reset (reboots the HackRF MCU, which ends TX). Lock-free.
    void emergencyReset();

private:
    static int txCallback(hackrf_transfer* transfer);
    std::string err(const char* what, int rc) const;

    HackRfLibrary& lib_;
    hackrf_device* dev_ = nullptr;
    std::timed_mutex mu_;
    std::atomic<bool> streaming_{false};
    std::atomic<hackrf_device*> devAtomic_{nullptr};   // copy of dev_ for the lock-free paths
    std::atomic<bool> killed_{false};                  // callback: stop sending samples
    int64_t maxBytes_ = 0;                             // callback hard cap for one burst
    TxWatchdog* wd_ = nullptr;

    const std::vector<int8_t>* burst_ = nullptr;
    int64_t leadBytes_ = 0;
    int64_t posBytes_ = 0;           // touched only by the libusb callback thread
    std::atomic<int64_t> sentBytes_{0};
    std::atomic<bool> done_{false};
};
