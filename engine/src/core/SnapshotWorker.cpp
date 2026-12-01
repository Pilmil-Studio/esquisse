#include "core/SnapshotWorker.hpp"

#include <utility>

#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "tiles/TileConstants.hpp"

namespace esquisse {

SnapshotWorker::SnapshotWorker(std::size_t buffers, Encoder encoder) : encoder_(encoder) {
    storage_.reserve(buffers);
    free_.reserve(buffers);
    for (std::size_t i = 0; i < buffers; ++i) {
        storage_.push_back(std::make_unique<std::uint8_t[]>(kTileBytes));
        free_.push_back(storage_.back().get());
    }
    thread_ = std::thread([this] { run(); });
}

SnapshotWorker::~SnapshotWorker() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    workCv_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

std::uint8_t* SnapshotWorker::acquireBuffer() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (free_.empty()) {
        return nullptr;
    }
    std::uint8_t* b = free_.back();
    free_.pop_back();
    return b;
}

void SnapshotWorker::submit(std::uint8_t* buffer, std::uint64_t entryId, std::size_t index) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        jobs_.push_back(Job{buffer, entryId, index});
        ++encoding_;
        ++outstanding_;
    }
    workCv_.notify_one();
}

bool SnapshotWorker::takeResults(std::vector<Result>& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (results_.empty()) {
        return false;
    }
    while (!results_.empty()) {
        out.push_back(std::move(results_.front()));
        results_.pop_front();
        --outstanding_;
    }
    return true;
}

void SnapshotWorker::waitIdle() {
    std::unique_lock<std::mutex> lock(mutex_);
    doneCv_.wait(lock, [this] { return encoding_ == 0; });
}

std::size_t SnapshotWorker::outstanding() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return outstanding_;
}

void SnapshotWorker::run() {
#if defined(__linux__)
    // Priorité basse : le thread GL (trait) passe toujours devant.
    (void)setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);
#endif
    std::vector<std::uint8_t> scratch(kTileBytes);
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        workCv_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
        if (jobs_.empty()) {
            break; // stop_ et plus rien à encoder
        }
        const Job job = jobs_.front();
        jobs_.pop_front();
        lock.unlock();

        Result r;
        r.entryId = job.entryId;
        r.index = job.index;
        encoder_(job.buffer, scratch, r);

        lock.lock();
        free_.push_back(job.buffer);
        results_.push_back(std::move(r));
        --encoding_;
        doneCv_.notify_all();
    }
}

} // namespace esquisse
