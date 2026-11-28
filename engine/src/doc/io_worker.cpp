#include "doc/io_worker.hpp"

namespace esquisse {

IoWorker::IoWorker() : thread_(&IoWorker::runLoop, this) {}

IoWorker::~IoWorker() {
    stop();
}

bool IoWorker::post(std::function<void()> task) {
    if (!task) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return false;
        }
        queue_.push(std::move(task));
    }
    cv_.notify_one();
    return true;
}

void IoWorker::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable() && std::this_thread::get_id() != thread_.get_id()) {
        thread_.join();
    }
}

bool IoWorker::isStopped() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stopping_;
}

std::size_t IoWorker::pendingCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

void IoWorker::runLoop() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_) {
                    break;
                }
                continue;
            }
            task = std::move(queue_.front());
            queue_.pop();
        }
        task();
    }
}

} // namespace esquisse
