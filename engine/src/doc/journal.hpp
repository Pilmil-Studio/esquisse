#pragma once

#include "doc/doc_types.hpp"
#include "doc/provenance_chain.hpp"
#include "doc/sha256.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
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
    // Authenticité (évolution 20) : sans effet sur les pixels ni sur le nombre d'étapes.
    PROVENANCE_GENESIS = 28,
    PROVENANCE_SESSION = 29,
};

bool isValidRecordType(std::uint8_t raw);

/// PROVENANCE_GENESIS (66 octets), écrit une seule fois en `seq = 1` : version:u8 (= 1), document_id:u8[16],
/// canvas_w:u32, canvas_h:u32, genesis_mode:u8, initial_state_hash:u8[32], created_utc_epoch_s:i64, le tout
/// petit-boutiste.
struct ProvenanceGenesisPayload {
    std::array<std::uint8_t, 16> documentId{};
    std::uint32_t canvasW = 0;
    std::uint32_t canvasH = 0;
    GenesisMode mode = GenesisMode::Blank;
    Digest256 initialStateHash{};
    std::int64_t createdUtcEpochS = 0;   // indicatif
};

inline constexpr std::uint8_t kProvenanceSessionOpen = 1;
inline constexpr std::uint8_t kProvenanceSessionClose = 2;
inline constexpr std::size_t kMaxProvenanceStringBytes = 255;

/// PROVENANCE_SESSION : version:u8 (= 1), session_index:u32, event:u8, active_session_ms:u64 (horloge monotone),
/// wall_utc_epoch_s:i64 (indicatif), engine_version_len:u16, utf8, platform_len:u16, utf8.
struct ProvenanceSessionPayload {
    std::uint32_t sessionIndex = 0;
    std::uint8_t event = kProvenanceSessionOpen;
    std::uint64_t activeSessionMs = 0;
    std::int64_t wallUtcEpochS = 0;
    std::string engineVersion;
    std::string platform;
};

/// Évolution 24 : déclare qu'un enregistrement antérieur a été modifié. Écrite dans un PROVENANCE_SESSION en version 2
/// (version:u8 = 2, seq:u64) et non sous un type neuf : un lecteur tronque le journal au premier type inconnu, mais ceux
/// qui connaissent les types 28 et 29 ignorent une version de session qu'ils ne lisent pas. La v1.3.1 publiée ne les
/// connaît pas.
std::vector<std::uint8_t> encodeHistoryRewrite(std::uint64_t targetSeq);
bool decodeHistoryRewrite(const std::uint8_t* data, std::size_t size, std::uint64_t& targetSeq);
std::vector<std::uint8_t> encodeProvenanceGenesis(const ProvenanceGenesisPayload& in);
bool decodeProvenanceGenesis(const std::uint8_t* data, std::size_t size, ProvenanceGenesisPayload& out);
/// Vide si une chaîne dépasse `kMaxProvenanceStringBytes`.
std::vector<std::uint8_t> encodeProvenanceSession(const ProvenanceSessionPayload& in);
bool decodeProvenanceSession(const std::uint8_t* data, std::size_t size, ProvenanceSessionPayload& out);

inline constexpr std::uint8_t kStrokeBeginVersionInput = 9;   // STROKE_BEGIN avec input_source_flags
// Gomme qui coupe les chemins vectoriels : même charge utile que la version 9, seul le numéro la distingue.
inline constexpr std::uint8_t kStrokeBeginVersionVectorCut = 10;
inline constexpr std::uint8_t kStrokeBeginVersionStudio = 11; // version 9 suivie des réglages facultatifs
constexpr bool strokeBeginHasInputFlags(std::uint8_t version) noexcept {
    return version == kStrokeBeginVersionInput || version == kStrokeBeginVersionVectorCut ||
           version == kStrokeBeginVersionStudio;
}
inline constexpr std::uint8_t kStrokeEndVersionKinematics = 3;

/// STROKE_END v3 (19 octets) : version:u8, puis les champs dans l'ordre. Versions 1 et 2 : 1 octet, tout à zéro.
struct StrokeEndPayload {
    std::uint32_t monoDurationMs = 0;       // durée du trait, horloge monotone
    std::uint16_t pressureMeanMilli = 0;    // pression moyenne, en millièmes
    std::uint32_t pressureM2Scaled = 0;     // variance de la pression, en millièmes²
    std::uint32_t speedMeanPxS = 0;         // longueur / durée, en pixels de toile par seconde
    std::uint32_t interStrokePauseMs = 0;   // depuis la fin du trait précédent ; 0 = inconnue

    bool isEmpty() const noexcept {
        return monoDurationMs == 0 && pressureMeanMilli == 0 && pressureM2Scaled == 0 && speedMeanPxS == 0 &&
               interStrokePauseMs == 0;
    }
};

bool decodeStrokeEndPayload(const std::uint8_t* data, std::size_t size, StrokeEndPayload& out);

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
///
/// Authenticité (évolution 20, §4.1) : avec une chaîne installée, `append` ne fait que recopier l'enregistrement dans
/// un tampon circulaire de 64 Kio alloué d'avance ; le thread de fond le hache avant d'annoncer la synchronisation.
/// Un enregistrement qui n'y tient pas est haché sur place, après ceux qui le précèdent.
class JournalWriter {
public:
    using SyncFn = std::function<bool(int fd)>;
    static constexpr std::size_t kProvenanceRingBytes = 64u * 1024u;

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

    /// Force l'écriture sur disque (`fdatasync`) et attend la fin de toute synchronisation en cours. Au retour, la
    /// chaîne couvre le dernier enregistrement écrit.
    DocStatus sync();

    /// Installe la chaîne arrêtée au dernier enregistrement du fichier (reprise), ou une chaîne neuve que le premier
    /// enregistrement, PROVENANCE_GENESIS en `seq = 1`, initialisera. À appeler après `open` / `openAt`, qui retirent
    /// la chaîne précédente, et avant tout `append`.
    void setProvenanceChain(const ProvenanceChain& chain);
    bool hasProvenanceChain() const noexcept { return provenance_on_; }
    /// Copie de la chaîne à jour jusqu'au dernier `append` (hache ici ce que le thread de fond n'a pas encore pris).
    ProvenanceChain provenanceChain();

    /// SHA-256 du fichier entier, après `sync()`. `visitor` reçoit chaque enregistrement au passage. Hors tracé.
    DocStatus computeFileSha256(Digest256& out, const std::function<void(const JournalRecord&)>& visitor = {});

    /// Injecte une fonction de synchronisation personnalisée (point de test).
    void setSyncFnForTesting(SyncFn sync_fn);

private:
    void syncWorkerLoop();
    bool ringPush(RecordType type, std::uint64_t seq, const std::vector<std::uint8_t>& payload) noexcept;
    void ringDrainLocked();   // chain_mutex_ tenu

    int fd_ = -1;
    std::string path_;
    std::vector<std::uint8_t> frame_;   // trame en cours, capacité réutilisée d'un append à l'autre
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
    bool drain_requested_ = false;   // tampon à moitié plein : hacher sans attendre la fin du trait

    // Chaîne de provenance. Un seul producteur (`append`) ; le consommateur est celui qui tient chain_mutex_.
    bool provenance_on_ = false;     // lu et écrit par le thread propriétaire seulement
    std::unique_ptr<std::uint8_t[]> ring_;
    std::atomic<std::uint64_t> ring_head_{0};   // octets écrits depuis l'ouverture
    std::atomic<std::uint64_t> ring_tail_{0};   // octets consommés
    std::mutex chain_mutex_;
    ProvenanceChain chain_;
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

    /// Parcourt les enregistrements valides sans les garder en mémoire (`records` reste vide dans le résultat).
    /// `prefix_sha256`, s'il est fourni, reçoit l'empreinte du préfixe sain du fichier.
    static JournalReadResult forEach(const std::string& path, const std::function<void(const JournalRecord&)>& visitor,
                                     Digest256* prefix_sha256 = nullptr);
};

} // namespace esquisse
