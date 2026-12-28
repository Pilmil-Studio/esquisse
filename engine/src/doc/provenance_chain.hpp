#pragma once

#include "doc/sha256.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace esquisse {

enum class RecordType : std::uint8_t;   // doc/journal.hpp

// Séparateurs de domaine (specs/evolutions/20, §4.1) ; l'octet nul final fait partie du préfixe haché.
inline constexpr char kDomainGenesis[] = "ESQUISSE-CHAIN-V1-GENESIS";
inline constexpr char kDomainRecord[] = "ESQUISSE-CHAIN-V1-RECORD";
inline constexpr char kDomainPixels[] = "ESQUISSE-PIXELS-V1";
inline constexpr char kDomainSig[] = "ESQUISSE-PROOF-SIG-V1";
static_assert(sizeof(kDomainGenesis) == 26 && sizeof(kDomainRecord) == 25 && sizeof(kDomainPixels) == 19 &&
              sizeof(kDomainSig) == 22, "séparateurs de domaine");

enum class GenesisMode : std::uint8_t { Blank = 0, ImportedOra = 1, ImportedPsd = 2, ForkedVariant = 3 };

// STROKE_BEGIN v9, `input_source_flags`.
inline constexpr std::uint8_t kInputSourceMask = 0x07u;   // 0 inconnu, 1 doigt, 2 stylet, 3 gomme de stylet, 4 souris
inline constexpr std::uint8_t kInputHardwarePressure = 1u << 3;
inline constexpr std::uint8_t kInputHardwareTilt = 1u << 4;
inline constexpr std::uint8_t kInputOsVerified = 1u << 5;
inline constexpr std::uint8_t kInputAccessibility = 1u << 6;
inline constexpr std::uint8_t kInputObscured = 1u << 7;

/// Racine carrée entière (arrondie vers le bas).
std::uint64_t integerSqrt(std::uint64_t v) noexcept;

/// Histogramme logarithmique fixe des pauses entre traits, en ms. Zéro flottant, taille constante.
///
/// Seaux : v < 4 → seau v ; sinon, avec e = position du bit de poids fort de v, seau 4 + 4·(e − 2) + ((v >> (e − 2)) & 3),
/// soit quatre seaux de largeur 2^(e − 2) par octave (124 seaux pour u32). Le quantile q (en %) est le milieu
/// (`borne basse + largeur / 2`) du premier seau dont l'effectif cumulé atteint ceil(n·q / 100) : l'écart avec la
/// valeur exacte est inférieur ou égal à 12,5 %. Une pause nulle signifie « inconnue » et n'est pas comptée.
struct PauseHistogram {
    static constexpr std::size_t kBuckets = 124;
    std::array<std::uint32_t, kBuckets> counts{};

    static std::size_t bucketOf(std::uint32_t ms) noexcept;
    static std::uint32_t bucketMid(std::size_t bucket) noexcept;
    void add(std::uint32_t ms) noexcept;
    std::uint32_t quantile(std::uint32_t percent) const noexcept;

    bool operator==(const PauseHistogram& o) const { return counts == o.counts; }
};

/// Agrégats cinématiques, tous entiers.
/// - Pression (traits à pression matérielle seulement), n = échantillons du trait, m = `pressure_mean_milli`,
///   v = `pressure_m2_scaled` (variance en millièmes²) : somme += n·m ; somme des carrés += n·(v + m²).
/// - Vitesse, une valeur par trait (`speed_mean_px_s`, plafonnée à `kMaxSpeedPxS`) : somme += s ; carrés += s².
/// Moyenne = S / n ; écart type = isqrt(Q / n − moyenne² − 2·moyenne·(S mod n) / n). Additions saturantes.
struct ProvenanceKinematics {
    static constexpr std::uint32_t kMaxSpeedPxS = 1'000'000u;

    std::uint64_t pressureSumMilli = 0;
    std::uint64_t pressureSqSum = 0;
    std::uint64_t pressureSampleCount = 0;
    std::uint64_t speedSumPxS = 0;
    std::uint64_t speedSqSum = 0;
    std::uint64_t speedStrokeCount = 0;
    PauseHistogram pauses;

    std::uint64_t pressureMeanMilli() const noexcept;
    std::uint64_t pressureStddevMilli() const noexcept;
    std::uint64_t speedMeanPxS() const noexcept;
    std::uint64_t speedStddevPxS() const noexcept;
    std::uint32_t pauseP50Ms() const noexcept { return pauses.quantile(50); }
    std::uint32_t pauseP90Ms() const noexcept { return pauses.quantile(90); }

    bool operator==(const ProvenanceKinematics& o) const {
        return pressureSumMilli == o.pressureSumMilli && pressureSqSum == o.pressureSqSum &&
               pressureSampleCount == o.pressureSampleCount && speedSumPxS == o.speedSumPxS &&
               speedSqSum == o.speedSqSum && speedStrokeCount == o.speedStrokeCount && pauses == o.pauses;
    }
};

struct ProvenanceInputIntegrity {
    std::uint64_t osVerifiedEventCount = 0;
    std::uint64_t accessibilityGeneratedCount = 0;
    std::uint64_t obscuredWindowCount = 0;

    bool operator==(const ProvenanceInputIntegrity& o) const {
        return osVerifiedEventCount == o.osVerifiedEventCount &&
               accessibilityGeneratedCount == o.accessibilityGeneratedCount &&
               obscuredWindowCount == o.obscuredWindowCount;
    }
};

/// Fichier extérieur au journal dont dépend le rejeu (image importée, police).
struct ProvenanceExternalAsset {
    std::string kind;              // "import" ou "font"
    std::string path;              // relatif au dossier du document
    std::uint64_t recordSeq = 0;   // premier enregistrement qui le cite
    bool resolved = false;         // faux : fichier absent ou illisible, sha256 sans valeur
    Digest256 sha256{};
};

struct ProvenanceDisclosures {
    static constexpr std::size_t kMaxImportSeqs = 1024;
    static constexpr std::size_t kMaxBitmapTips = 64;
    static constexpr std::size_t kMaxExternalAssets = 1024;

    std::vector<std::uint64_t> importRecordSeqs;   // les kMaxImportSeqs premiers
    std::uint64_t importRecordCount = 0;           // total, y compris au-delà de la borne
    std::uint64_t selectiveUndoCount = 0;
    std::uint64_t forkLayerCount = 0;
    std::uint64_t textRecordCount = 0;

    // Dérivés du journal et des fichiers du document à la préparation du manifeste : jamais persistés ni comparés.
    std::vector<Digest256> customBitmapTipsSha256;
    std::uint64_t customBitmapTipsUnresolved = 0;   // pointes citées dont le contenu n'est plus disponible, ou en excès
    std::vector<ProvenanceExternalAsset> externalAssets;
    std::uint64_t externalAssetsOmitted = 0;

    bool operator==(const ProvenanceDisclosures& o) const {
        return importRecordSeqs == o.importRecordSeqs && importRecordCount == o.importRecordCount &&
               selectiveUndoCount == o.selectiveUndoCount && forkLayerCount == o.forkLayerCount &&
               textRecordCount == o.textRecordCount;
    }
};

/// Compteurs déduits du seul journal : un vérificateur les recalcule à l'identique. Aucun flottant.
struct ProvenanceStats {
    std::uint64_t sessionCount = 0;            // PROVENANCE_SESSION « open »
    // Par session : max(durée active déclarée à la fermeture, somme des durées de ses traits). Une session sans
    // fermeture propre garde ainsi au moins le temps de ses traits.
    std::uint64_t activeDrawDurationMs = 0;
    std::uint64_t strokeCount = 0;             // STROKE_END d'un trait ouvert
    std::uint64_t cancelledStrokeCount = 0;    // STROKE_CANCEL d'un trait ouvert (réécriture d'une forme redressée comprise)
    std::uint64_t totalSampleCount = 0;        // échantillons journalisés, traits annulés compris
    std::uint64_t undoCount = 0;
    std::uint64_t redoCount = 0;
    std::uint64_t fillCount = 0;               // FILL, GRADIENT, PATTERN
    std::uint64_t transformCount = 0;          // TRANSFORM, TRANSFORM_MESH
    std::uint64_t adjustCount = 0;             // ADJUST_COLOR, ADJUST_V2, ADJUST_LAYER
    std::array<std::uint64_t, 5> strokesByInput{};   // traits terminés, indexés par source
    std::uint64_t samplesWithHardwarePressure = 0;
    std::uint64_t samplesWithTilt = 0;
    ProvenanceInputIntegrity inputIntegrity;
    ProvenanceKinematics kinematics;
    ProvenanceDisclosures disclosures;         // textRecordCount : TEXT et TEXT_LAYER

    std::uint64_t cancelledRateBps() const noexcept;

    bool operator==(const ProvenanceStats& o) const {
        return sessionCount == o.sessionCount && activeDrawDurationMs == o.activeDrawDurationMs &&
               strokeCount == o.strokeCount && cancelledStrokeCount == o.cancelledStrokeCount &&
               totalSampleCount == o.totalSampleCount && undoCount == o.undoCount && redoCount == o.redoCount &&
               fillCount == o.fillCount && transformCount == o.transformCount && adjustCount == o.adjustCount &&
               strokesByInput == o.strokesByInput &&
               samplesWithHardwarePressure == o.samplesWithHardwarePressure && samplesWithTilt == o.samplesWithTilt &&
               inputIntegrity == o.inputIntegrity && kinematics == o.kinematics && disclosures == o.disclosures;
    }
};

/// Paramètres du manifeste que le journal ne porte pas.
struct ProvenanceManifestInputs {
    std::string engineVersion;
    std::string platform;
    std::uint32_t canvasWidth = 0;
    std::uint32_t canvasHeight = 0;
    bool withPaper = true;
    std::uint32_t paperTintArgb = 0;
    std::int32_t paperTextureCode = 0;
    std::uint32_t paperGrainMilli = 0;
    Digest256 canonicalPixelsSha256{};
    std::uint64_t phash64 = 0;
    std::uint64_t dhash64 = 0;
    std::string artifactFormat = "png";   // "png", "ora" ou "pdf" : fixe aussi excluded_chunks
    Digest256 artifactSha256{};
    bool hasOraEntries = false;
    Digest256 oraEntriesSha256{};
    Digest256 journalFileSha256{};
    std::int64_t sealedUtcEpochS = 0;
};

/// Chaîne SHA-256 du journal et compteurs associés.
///
///   H_1 = SHA256(kDomainGenesis || document_id || w_le32 || h_le32 || mode_u8 || initial_state_hash || enregistrement_1)
///   H_i = SHA256(kDomainRecord || H_{i−1} || enregistrement_i)
///   enregistrement = type_u8 || seq_le64 || payload_len_le32 || payload
///
/// Non thread-safe : `JournalWriter` en protège l'accès.
class ProvenanceChain {
public:
    bool active = false;   // faux : document antérieur, PROVENANCE_LEGACY_UNCHAINED

    const std::array<std::uint8_t, 16>& documentId() const noexcept { return docId_; }
    GenesisMode genesisMode() const noexcept { return genesisMode_; }
    const Digest256& initialStateHash() const noexcept { return initialStateHash_; }
    const Digest256& chainHead() const noexcept { return head_; }
    std::uint64_t lastSeq() const noexcept { return lastSeq_; }
    std::uint64_t recordCount() const noexcept { return recordCount_; }
    std::int64_t createdUtcEpochS() const noexcept { return createdUtcEpochS_; }
    std::uint32_t lastSessionIndex() const noexcept { return sessionIndex_; }
    const ProvenanceStats& stats() const noexcept { return stats_; }
    ProvenanceDisclosures& disclosures() noexcept { return stats_.disclosures; }

    void initGenesis(const std::uint8_t docId[16], std::uint32_t w, std::uint32_t h, GenesisMode mode,
                     const std::uint8_t initialStateHash[32], std::int64_t createdUtcEpochS,
                     const std::uint8_t* seq1RecordPayload, std::size_t seq1RecordPayloadLen);

    /// Ajoute un enregistrement. Sur une chaîne inactive, seul PROVENANCE_GENESIS en `seq = 1` a un effet (il
    /// l'initialise) : avancer une chaîne neuve sur tout le journal en est donc le hachage complet. Un `seq` déjà
    /// couvert est ignoré. Renvoie vrai si la chaîne a avancé.
    bool advance(RecordType type, std::uint64_t seq, const std::uint8_t* payload, std::size_t len);

    /// Bloc de `state.bin` v8, taille bornée. `deserialize` refuse toute longueur ou valeur hors bornes sans modifier
    /// la chaîne.
    void serialize(std::vector<std::uint8_t>& out) const;
    bool deserialize(const std::uint8_t* data, std::size_t size);

    /// Octets UTF-8 exacts de `manifest.json` (schéma fr.pilmil.esquisse.proof.v1) : ordre des clés fixe, sans espace,
    /// sans nombre à virgule.
    std::string buildCanonicalManifestJson(const ProvenanceManifestInputs& in) const;

    /// Compare ce qui dépend du journal (les divulgations dérivées sont ignorées).
    bool operator==(const ProvenanceChain& o) const;
    bool operator!=(const ProvenanceChain& o) const { return !(*this == o); }

private:
    void hashRecord(Sha256& h, RecordType type, std::uint64_t seq, const std::uint8_t* payload, std::size_t len) const;
    void updateStats(RecordType type, std::uint64_t seq, const std::uint8_t* payload, std::size_t len);
    void onStrokeEnd(const std::uint8_t* payload, std::size_t len);
    void onImport(std::uint64_t seq);
    void onSession(const std::uint8_t* payload, std::size_t len);

    std::array<std::uint8_t, 16> docId_{};
    GenesisMode genesisMode_ = GenesisMode::Blank;
    Digest256 initialStateHash_{};
    Digest256 head_{};
    std::uint64_t lastSeq_ = 0;
    std::uint64_t recordCount_ = 0;
    std::int64_t createdUtcEpochS_ = 0;
    ProvenanceStats stats_;
    // Décodage en cours, persisté pour qu'une reprise au milieu d'un trait donne les mêmes compteurs.
    std::uint32_t sessionIndex_ = 0;
    std::uint64_t sessionAccountedMs_ = 0;   // part de la session courante déjà comptée dans activeDrawDurationMs
    bool strokeOpen_ = false;
    std::uint8_t strokeFlags_ = 0;
    std::uint64_t strokeSamples_ = 0;
};

/// 16 octets de `/dev/urandom` (à défaut std::random_device), avec les bits de version et de variante d'un UUID v4.
std::array<std::uint8_t, 16> generateDocumentId();
std::string formatUuidV4(const std::array<std::uint8_t, 16>& id);
/// `AAAA-MM-JJTHH:MM:SSZ`, indépendant du fuseau et des paramètres régionaux ; borné aux années 0000 à 9999.
std::string formatUtcIso8601(std::int64_t epochS);

// --- Horodatage externe (spec 20, §4.4) ---------------------------------------------------------

/// Requête RFC 3161 `TimeStampReq` DER : version 1, SHA-256, nonce, certReq = TRUE.
std::vector<std::uint8_t> buildRfc3161Tsq(const Digest256& digest, const std::uint8_t nonce[8]);

enum class ReceiptKind : std::uint8_t { Unknown = 0, Rfc3161 = 1, OpenTimestamps = 2 };
enum class ReceiptStatus : std::uint8_t {
    Valid = 0,                  // structure et empreinte conformes ; la signature de l'autorité n'est PAS vérifiée ici
    UnknownFormat = 1,
    Malformed = 2,              // tronqué ou mal encodé
    UnsupportedVersion = 3,
    UnsupportedAlgorithm = 4,   // empreinte autre que SHA-256
    DigestMismatch = 5,
    Refused = 6,                // PKIStatus différent de 0 (granted) et 1 (grantedWithMods)
};

struct TimestampReceipt {
    ReceiptKind kind = ReceiptKind::Unknown;
    ReceiptStatus status = ReceiptStatus::UnknownFormat;
    bool hasGenTime = false;          // RFC 3161 seulement ; une preuve .ots se date par le bloc qu'elle vise
    std::int64_t genTimeEpochS = 0;   // fraction de seconde ignorée
    std::string genTimeUtc;
};

/// Inspection structurelle locale d'un `.tsr` ou d'un `.ots`, bornée sur toute entrée.
TimestampReceipt inspectTimestampReceipt(const std::uint8_t* bytes, std::size_t len, const Digest256& expectedDigest);

} // namespace esquisse
