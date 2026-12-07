#include "HackRfTx.h"

#include <dlfcn.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

HackRfLibrary::~HackRfLibrary()
{
    if (initialised_) hackrf_exit();
}

bool HackRfLibrary::load(std::string& error)
{
    if (initialised_) return true;
    init = &hackrf_init;
    exit = &hackrf_exit;
    open = &hackrf_open;
    close = &hackrf_close;
    setFreq = &hackrf_set_freq;
    setSampleRate = &hackrf_set_sample_rate;
    setBasebandFilterBandwidth = &hackrf_set_baseband_filter_bandwidth;
    computeBasebandFilterBw = &hackrf_compute_baseband_filter_bw;
    setTxVgaGain = &hackrf_set_txvga_gain;
    setAmpEnable = &hackrf_set_amp_enable;
    setAntennaEnable = &hackrf_set_antenna_enable;
    startTx = &hackrf_start_tx;
    stopTx = &hackrf_stop_tx;
    isStreaming = &hackrf_is_streaming;
    errorName = &hackrf_error_name;
    boardPartIdSerialNoRead = &hackrf_board_partid_serialno_read;
    versionStringRead = &hackrf_version_string_read;
    reset = reinterpret_cast<int (*)(hackrf_device*)>(dlsym(RTLD_DEFAULT, "hackrf_reset"));

    const int rc = init();
    if (rc != HACKRF_SUCCESS) {
        error = std::string("hackrf_init failed: ") + errorName(static_cast<hackrf_error>(rc));
        return false;
    }
    initialised_ = true;
    return true;
}

HackRfTx::~HackRfTx() { close(); }

std::string HackRfTx::err(const char* what, int rc) const
{
    return std::string(what) + " failed: " + lib_.errorName(static_cast<hackrf_error>(rc)) + " (" + std::to_string(rc) + ")";
}

bool HackRfTx::open(HackRfInfo& info, std::string& error)
{
    std::lock_guard<std::timed_mutex> lock(mu_);
    if (dev_) return true;
    if (!lib_.loaded() && !lib_.load(error)) return false;
    const int rc = lib_.open(&dev_);
    if (rc != HACKRF_SUCCESS) {
        dev_ = nullptr;
        error = err("hackrf_open (is the HackRF plugged in? udev permissions: see README)", rc);
        return false;
    }
    read_partid_serialno_t ps{};
    if (lib_.boardPartIdSerialNoRead(dev_, &ps) == HACKRF_SUCCESS) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%08x%08x", static_cast<unsigned>(ps.serial_no[2]), static_cast<unsigned>(ps.serial_no[3]));
        info.serial = buf;
    }
    char ver[256] = {};
    if (lib_.versionStringRead(dev_, ver, 255) == HACKRF_SUCCESS) info.firmware = ver;
    lib_.setAntennaEnable(dev_, 0);   // never power the antenna port (bias tee)
    devAtomic_ = dev_;
    killed_ = false;
    return true;
}

void HackRfTx::close()
{
    std::unique_lock<std::timed_mutex> lock(mu_, std::chrono::seconds(2));
    if (!lock.owns_lock()) {          // a call is stuck holding the lock: hard path, keep the handle
        emergencyOff();
        return;
    }
    if (!dev_) return;
    if (streaming_) {
        lib_.setTxVgaGain(dev_, 0);
        lib_.setAmpEnable(dev_, 0);
        lib_.stopTx(dev_);
        streaming_ = false;
        if (wd_) wd_->txStopped();
    }
    lib_.setAmpEnable(dev_, 0);
    lib_.setTxVgaGain(dev_, 0);
    devAtomic_ = nullptr;
    lib_.close(dev_);
    dev_ = nullptr;
}

void HackRfTx::emergencyOff()
{
    killed_ = true;   // the USB callback stops supplying samples straight away
    std::unique_lock<std::timed_mutex> lock(mu_, std::chrono::milliseconds(300));
    hackrf_device* d = lock.owns_lock() ? dev_ : devAtomic_.load();
    if (!d || !lib_.loaded()) {
        if (wd_) wd_->txStopped();
        return;
    }
    // Power first (quick control transfers), then stop streaming.
    lib_.setTxVgaGain(d, 0);
    lib_.setAmpEnable(d, 0);
    lib_.stopTx(d);
    streaming_ = false;
    if (wd_) wd_->txStopped();
}

void HackRfTx::emergencyReset()
{
    killed_ = true;
    hackrf_device* d = devAtomic_.load();
    if (d && lib_.reset) lib_.reset(d);
    streaming_ = false;
}

bool HackRfTx::configure(uint64_t loHz, uint32_t txVgaDb, bool ampOn, std::string& error)
{
    std::lock_guard<std::timed_mutex> lock(mu_);
    if (!dev_) { error = "HackRF not open"; return false; }
    int rc = lib_.setSampleRate(dev_, 2400000.0);
    if (rc != HACKRF_SUCCESS) { error = err("hackrf_set_sample_rate(2400000)", rc); return false; }
    rc = lib_.setBasebandFilterBandwidth(dev_, lib_.computeBasebandFilterBw(1750000));
    if (rc != HACKRF_SUCCESS) { error = err("hackrf_set_baseband_filter_bandwidth", rc); return false; }
    rc = lib_.setFreq(dev_, loHz);
    if (rc != HACKRF_SUCCESS) { error = err("hackrf_set_freq", rc); return false; }
    rc = lib_.setTxVgaGain(dev_, std::min<uint32_t>(txVgaDb, 47));
    if (rc != HACKRF_SUCCESS) { error = err("hackrf_set_txvga_gain", rc); return false; }
    rc = lib_.setAmpEnable(dev_, ampOn ? 1 : 0);
    if (rc != HACKRF_SUCCESS) { error = err("hackrf_set_amp_enable", rc); return false; }
    lib_.setAntennaEnable(dev_, 0);
    return true;
}

bool HackRfTx::setGain(uint32_t txVgaDb, std::string& error)
{
    // Called from the UI thread: never wait long for a busy device.
    std::unique_lock<std::timed_mutex> lock(mu_, std::chrono::milliseconds(200));
    if (!lock.owns_lock()) { error = "HackRF busy - gain not changed"; return false; }
    if (!dev_) return true;
    const int rc = lib_.setTxVgaGain(dev_, std::min<uint32_t>(txVgaDb, 47));
    if (rc != HACKRF_SUCCESS) { error = err("hackrf_set_txvga_gain", rc); return false; }
    return true;
}

bool HackRfTx::startBurst(const std::vector<int8_t>* burst, int64_t leadSamples, std::string& error)
{
    std::lock_guard<std::timed_mutex> lock(mu_);
    if (!dev_) { error = "HackRF not open"; return false; }
    if (streaming_ || (wd_ && wd_->onAir())) { error = "already transmitting - refused to start a second TX"; return false; }
    if (wd_ && wd_->tripped()) { error = "TX watchdog has tripped - click Start again"; return false; }
    burst_ = burst;
    leadBytes_ = std::max<int64_t>(0, leadSamples) * 2;
    posBytes_ = 0;
    sentBytes_ = 0;
    done_ = false;
    killed_ = false;
    // Callback-level cap: never feed more than the watchdog limit worth of samples.
    const double limit = wd_ ? wd_->limitSeconds() : TxWatchdog::kDefaultLimitSeconds;
    maxBytes_ = static_cast<int64_t>(limit * 2400000.0) * 2;
    if (wd_) wd_->txStarting();   // armed before the call, in case the call itself hangs
    streaming_ = true;
    const int rc = lib_.startTx(dev_, &HackRfTx::txCallback, this);
    if (rc != HACKRF_SUCCESS) {
        lib_.stopTx(dev_);
        streaming_ = false;
        if (wd_) wd_->txStopped();
        error = err("hackrf_start_tx", rc);
        return false;
    }
    return true;
}

double HackRfTx::burstProgress() const
{
    if (!burst_ || burst_->empty()) return 0.0;
    return std::clamp(static_cast<double>(sentBytes_.load()) / static_cast<double>(burst_->size()), 0.0, 1.0);
}

void HackRfTx::stopTx()
{
    std::unique_lock<std::timed_mutex> lock(mu_, std::chrono::seconds(2));
    if (!lock.owns_lock()) {
        emergencyOff();
        return;
    }
    if (!dev_ || !streaming_) return;
    lib_.stopTx(dev_);
    streaming_ = false;
    if (wd_) wd_->txStopped();
}

int HackRfTx::txCallback(hackrf_transfer* t)
{
    auto* self = static_cast<HackRfTx*>(t->tx_ctx);
    auto* out = reinterpret_cast<int8_t*>(t->buffer);
    const int64_t len = t->buffer_length;
    const auto& b = *self->burst_;
    const int64_t total = static_cast<int64_t>(b.size());

    // Killed by the watchdog / shutdown, or over the hard cap: send silence and ask
    // libhackrf to stop resubmitting transfers.
    if (self->killed_.load() || self->posBytes_ >= self->maxBytes_) {
        std::memset(out, 0, static_cast<size_t>(len));
        t->valid_length = t->buffer_length;
        self->done_ = true;
        return -1;
    }

    int64_t i = 0;
    while (i < len) {
        const int64_t p = self->posBytes_;
        if (p < self->leadBytes_) {
            const int64_t n = std::min(len - i, self->leadBytes_ - p);
            std::memset(out + i, 0, static_cast<size_t>(n));
            i += n;
            self->posBytes_ += n;
        } else if (p < self->leadBytes_ + total) {
            const int64_t off = p - self->leadBytes_;
            const int64_t n = std::min(len - i, total - off);
            std::memcpy(out + i, b.data() + off, static_cast<size_t>(n));
            i += n;
            self->posBytes_ += n;
            self->sentBytes_ = off + n;
        } else {
            std::memset(out + i, 0, static_cast<size_t>(len - i));
            i = len;
            self->done_ = true;
        }
    }
    t->valid_length = t->buffer_length;
    return 0;
}
