#include "PreviewWorker.h"

#include "IqUsb.h"

#include <algorithm>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

PreviewWorker::PreviewWorker(std::function<void()> notify) : notify_(std::move(notify)), thread_(&PreviewWorker::run, this) {}

PreviewWorker::~PreviewWorker()
{
    {
        std::lock_guard<std::mutex> lock(mu_);
        quit_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void PreviewWorker::request(const PreviewRequest& r)
{
    {
        std::lock_guard<std::mutex> lock(mu_);
        pending_ = r;
    }
    cv_.notify_all();
}

std::unique_ptr<PreviewResult> PreviewWorker::take()
{
    std::lock_guard<std::mutex> lock(mu_);
    return std::move(result_);
}

void PreviewWorker::run()
{
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 15);
    for (;;) {
        PreviewRequest req;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait(lock, [&] { return quit_ || pending_.has_value(); });
            if (quit_) return;
            req = *pending_;
            pending_.reset();
        }

        auto out = std::make_unique<PreviewResult>();
        out->request = req;
        try {
            const ModeBurst built = buildModeBurst(req.spec);
            out->filterLo = built.filterLoHz;
            out->filterHi = built.filterHiHz;
            out->centreHz = built.filterCentreHz;
            out->duration = built.durationSeconds;
            out->spanHz = std::max(500.0, (built.filterHiHz - built.filterLoHz) + 80.0);
            out->audio = std::make_shared<const spec::Spectrogram>(
                spec::fromAudio(built.burst.audio, built.filterCentreHz, out->spanHz));
            out->rf = std::make_shared<const spec::Spectrogram>(spec::fromHackRfIq(
                built.burst.iq, iq::kHackRfRate, req.spec.ifShiftHz + built.filterCentreHz,
                req.dialHz + built.filterCentreHz, out->spanHz));
        } catch (const std::exception& e) {
            out->error = e.what();
        }

        {
            std::lock_guard<std::mutex> lock(mu_);
            if (quit_) return;
            result_ = std::move(out);
        }
        if (notify_) notify_();
    }
}
