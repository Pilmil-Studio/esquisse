#pragma once

#include "doc/doc_types.hpp"

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace esquisse {

/// Types d'enregistrements du journal (`journal.bin`).
enum class RecordType : std::uint8_t {
    STROKE_BEGIN = 1,
    STROKE_SAMPLES = 2,
    STROKE_END = 3,
    STROKE_CANCEL = 4,
    UNDO = 5,
    REDO = 6,
    LAYER_OP = 7,
    FILL = 8,
    IMPORT = 9,
    TRANSFORM = 10,
    SELECTION_ERASE = 11,
    SELECTION_TO_LAYER = 12,
    SELECTIVE_UNDO = 13,
    FORK_LAYER = 14,
    LAYER_EXTRA = 15,
    ADJUST_COLOR = 16,
    GRADIENT = 17,
    PATTERN = 18,
    TRANSFORM_MESH = 19,
    TEXT = 20,
    LIQUIFY = 21,
    ADJUST_V2 = 22,
    TEXT_LAYER = 23,
    CANVAS_OP = 24,
    CLONE_SOURCE = 25,
    ADJUST_LAYER = 26,
    VECTOR_OP = 27,
};

bool isValidRecordType(std::uint8_t raw);

/// Enregistrement lu ou à écrire dans le journal.
struct JournalRecord {
    RecordType type = RecordType::STROKE_BEGIN;
    std::uint64_t seq = 0;
    std::vector<std::uint8_t> payload;

    bool operator==(const JournalRecord& other) const {
        return type == other.type && seq == other.seq && payload == other.payload;
    }
    bool operator!=(const JournalRecord& other) const { return !(*this == other); }
};

/// Rédacteur de journal en ajout seul.
/// ATTENTION : non thread-safe ; les écritures doivent être effectuées depuis un thread unique.
///
/// Note d'architecture (§7.4) : la persistance par fdatasync après STROKE_END est confiée
/// à un thread d'arrière-plan dédié propre au JournalWriter. Ce fdatasync ne protège que d'une
/// coupure de courant (une appli tuée par le système ne perd pas ce qui est écrit, le cache
/// du système le garde). En cas de coupure de courant, au plus le dernier trait est perdu,
/// comme le prévoit docs/architecture.md §7.4.
class JournalWriter {
public:
    using SyncFn = std::function<bool(int fd)>;

    JournalWriter() = default;
    ~JournalWriter();

    JournalWriter(const JournalWriter&) = delete;
    JournalWriter& operator=(const JournalWriter&) = delete;

    /// Ouvre le fichier journal en mode ajout sans jamais le tronquer.
    DocStatus open(const std::string& path);
    /// Variante sans relecture du journal : `valid_end_offset` est la fin du préfixe sain déjà
    /// établie par `JournalReader` (l'ouverture du document vient de le lire). Retire la fin coupée.
    DocStatus openAt(const std::string& path, std::uint64_t valid_end_offset);
    void close();
    bool isOpen() const { return fd_ >= 0; }

    /// Ajoute un enregistrement en fin de fichier.
    /// `seq` doit être strictement croissante par rapport aux écritures précédentes de cette session.
    /// Déclenche une synchronisation en arrière-plan après chaque `STROKE_END`.
    DocStatus append(RecordType type, std::uint64_t seq, const std::vector<std::uint8_t>& payload);

    /// Force l'écriture sur disque (`fdatasync`) et attend la fin de toute synchronisation en cours.
    DocStatus sync();

    /// Injecte une fonction de synchronisation personnalisée (point de test).
    void setSyncFnForTesting(SyncFn sync_fn);

private:
    void syncWorkerLoop();

    int fd_ = -1;
    bool has_last_seq_ = false;
    std::uint64_t last_seq_ = 0;

    // Synchronisation en arrière-plan (fdatasync)
    SyncFn sync_fn_;
    std::thread sync_thread_;
    std::mutex sync_mutex_;
    std::condition_variable sync_cv_;
    std::uint64_t write_seq_ = 0;
    std::uint64_t sync_request_seq_ = 0;
    std::uint64_t sync_started_seq_ = 0;
    std::uint64_t sync_done_seq_ = 0;
    bool sync_in_progress_ = false;
    bool sync_error_ = false;
    bool stop_requested_ = false;
};

/// Résultat d'une lecture de journal.
struct JournalReadResult {
    DocStatus status = DocStatus::Ok;
    std::vector<JournalRecord> records;
    /// Position en octets juste après le dernier enregistrement valide (taille du préfixe sain).
    std::uint64_t valid_end_offset = 0;
    /// Position de début en octets du dernier enregistrement valide (0 s'il n'y en a aucun).
    std::uint64_t last_valid_record_offset = 0;
    /// Indique si au moins un enregistrement valide a été lu.
    bool has_valid_record = false;
    /// Vrai si la lecture s'est arrêtée sur une fin tronquée ou un CRC invalide.
    bool stopped_on_corruption = false;
};

/// Lecteur de journal : s'arrête sans erreur au premier enregistrement tronqué ou au CRC invalide.
class JournalReader {
public:
    /// Lit tous les enregistrements valides avec `seq >= min_seq`.
    static JournalReadResult readFrom(const std::string& path, std::uint64_t min_seq);

    /// Lit tous les enregistrements valides avec `seq > after_seq`.
    static JournalReadResult readAfter(const std::string& path, std::uint64_t after_seq);
};

} // namespace esquisse
