#pragma once

#include "doc/doc_types.hpp"

#include <cstdint>
#include <string>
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
/// ATTENTION : non thread-safe ; ne doit être utilisé que depuis le thread IO (`IoWorker`).
class JournalWriter {
public:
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
    /// Appelle `fdatasync` après chaque `STROKE_END`.
    DocStatus append(RecordType type, std::uint64_t seq, const std::vector<std::uint8_t>& payload);

    /// Force l'écriture sur disque (`fdatasync`).
    DocStatus sync();

private:
    int fd_ = -1;
    bool has_last_seq_ = false;
    std::uint64_t last_seq_ = 0;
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
