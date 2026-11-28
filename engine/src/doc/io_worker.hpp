#pragma once

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>

namespace esquisse {

/// Thread IO dédié aux écritures/lectures disque (`JournalWriter`, `TilePack`, checkpoints).
/// Ces composants ne sont pas thread-safe et ne doivent être utilisés que depuis ce thread.
class IoWorker {
public:
    IoWorker();
    ~IoWorker();

    IoWorker(const IoWorker&) = delete;
    IoWorker& operator=(const IoWorker&) = delete;

    /// Ajoute un travail dans la file FIFO.
    /// Renvoie false si l'arrêt a déjà été demandé.
    bool post(std::function<void()> task);

    /// Demande l'arrêt, exécute tous les travaux déjà en file, puis joint le thread.
    /// Idempotent.
    void stop();

    bool isStopped() const;
    std::size_t pendingCount() const;

private:
    void runLoop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::queue<std::function<void()>> queue_;
    bool stopping_ = false;
    std::thread thread_;
};

} // namespace esquisse
