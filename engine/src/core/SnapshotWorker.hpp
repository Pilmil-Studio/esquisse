#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace esquisse {

// Fil de compression des instantanés d'historique (évolution 17, phase 3).
//
// Le thread GL copie l'ancienne tuile (256 Ko, en clair) dans un tampon de la réserve et la confie au travailleur,
// qui la classe (vide, uniforme) et la compresse en LZ4 avec l'encodeur fourni. Les résultats reviennent au thread GL
// par takeResults(). La réserve est bornée : sans tampon libre, l'appelant compresse lui-même, comme avant.
// Tout est appelé depuis le thread GL, sauf l'encodeur, appelé sur le fil du travailleur.
class SnapshotWorker {
public:
    // Formes de résultat (le moteur les traduit en UndoTileSnapshot::Kind).
    enum class Kind : std::uint8_t { Empty, Uniform, Compressed, Raw };

    struct Result {
        std::uint64_t entryId = 0;
        std::size_t index = 0;
        Kind kind = Kind::Empty;
        std::uint32_t uniformColor = 0;
        std::vector<std::uint8_t> data;
    };

    // Encode une tuile en clair (kTileBytes octets). scratch est propre au travailleur (au moins kTileBytes octets).
    using Encoder = void (*)(const std::uint8_t* pixels, std::vector<std::uint8_t>& scratch, Result& out);

    SnapshotWorker(std::size_t buffers, Encoder encoder);
    ~SnapshotWorker();

    SnapshotWorker(const SnapshotWorker&) = delete;
    SnapshotWorker& operator=(const SnapshotWorker&) = delete;

    // Tampon libre de kTileBytes octets, ou nullptr si la réserve est vide.
    std::uint8_t* acquireBuffer();
    // Confie un tampon rempli : le résultat portera entryId et index. Le tampon revient à la réserve après encodage.
    void submit(std::uint8_t* buffer, std::uint64_t entryId, std::size_t index);
    // Ajoute à out les résultats prêts (non bloquant). Renvoie true si au moins un résultat a été ajouté.
    bool takeResults(std::vector<Result>& out);
    // Attend que toutes les tuiles confiées soient encodées (les résultats restent à prendre par takeResults).
    void waitIdle();
    // Tuiles confiées dont le résultat n'a pas encore été pris.
    std::size_t outstanding() const;

private:
    struct Job {
        std::uint8_t* buffer = nullptr;
        std::uint64_t entryId = 0;
        std::size_t index = 0;
    };

    void run();

    Encoder encoder_ = nullptr;
    std::vector<std::unique_ptr<std::uint8_t[]>> storage_;

    mutable std::mutex mutex_;
    std::condition_variable workCv_;
    std::condition_variable doneCv_;
    std::vector<std::uint8_t*> free_;
    std::deque<Job> jobs_;
    std::deque<Result> results_;
    std::size_t encoding_ = 0;     // confiées, pas encore encodées
    std::size_t outstanding_ = 0;  // confiées, résultat pas encore pris
    bool stop_ = false;

    std::thread thread_;
};

} // namespace esquisse
