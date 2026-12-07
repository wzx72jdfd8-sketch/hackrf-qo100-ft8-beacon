#pragma once

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "ModeBurst.h"
#include "Spectrogram.h"

struct PreviewRequest {
    ModeBurstSpec spec;
    double dialHz = 2400040000.0;
};

struct PreviewResult {
    PreviewRequest request;
    std::shared_ptr<const spec::Spectrogram> rf, audio;
    double filterLo = 0, filterHi = 0, centreHz = 0, duration = 0, spanHz = 500;
    std::string error;
};

class PreviewWorker {
public:
    explicit PreviewWorker(std::function<void()> notify);
    ~PreviewWorker();
    PreviewWorker(const PreviewWorker&) = delete;
    PreviewWorker& operator=(const PreviewWorker&) = delete;

    void request(const PreviewRequest& r);
    std::unique_ptr<PreviewResult> take();

private:
    void run();

    std::function<void()> notify_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::optional<PreviewRequest> pending_;
    std::unique_ptr<PreviewResult> result_;
    bool quit_ = false;
    std::thread thread_;
};
