#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "brush/BrushParams.hpp"
#include "core/RecordCodec.hpp"
#include "core/RenderBackend.hpp"
#include "doc/journal.hpp"
#include "esquisse_engine.h"

namespace esquisse {

class Engine;
class CpuRenderBackend;

/// Aperçus de la frise d'historique. Garde un moteur temporaire CPU persistant et un curseur « étape
/// rejouée » : demander l'étape s ≥ curseur ne rejoue que les enregistrements manquants.
/// Points de reprise : au passage des multiples de K étapes (K adaptatif), l'état du moteur temporaire
/// (tuiles de tous les calques, calques, piles undo/redo) est figé dans un instantané compressé. Reculer
/// vers une étape inédite restaure l'instantané le plus proche en amont puis rejoue au plus K étapes.
/// Instantanés : tuiles uniformes en 4 octets, tuiles mixtes en LZ4, tuiles inchangées d'un instantané
/// à l'autre partagées (shared_ptr, détectées par empreinte 64 bits) ; les entrées undo/redo sont
/// versées dans `undo.pack` du dossier temporaire, l'instantané ne garde que leurs poignées.
/// Budget : instantanés <= kMaxSnapshotBytes ; au-delà, K double (on garde les multiples du nouveau K)
/// puis, à défaut, on évince les plus éloignés du curseur. Un cache LRU de vignettes par (étape, taille)
/// rend instantanés les retours sur les étapes déjà vues (vignettes <= kMaxThumbBytes).
/// Thread moteur uniquement. Possédé par `Engine` (`historyPreview_`), libéré par `historyPreviewEnd()`.
class HistoryPreviewCache {
public:
    explicit HistoryPreviewCache(Engine& owner);
    ~HistoryPreviewCache();

    HistoryPreviewCache(const HistoryPreviewCache&) = delete;
    HistoryPreviewCache& operator=(const HistoryPreviewCache&) = delete;

    int preview(int step, int maxSide, std::uint8_t* out, int* outW, int* outH);
    int markers(std::vector<es_history_marker>& out);
    int forkLayer(int step, int layerId);
    int strokeAt(float x, float y, float tolerance);
    int canSelectiveUndo(int step);
    // Calque que le retrait de l'étape modifierait, 0 si elle ne peut pas être retirée.
    int stepLayer(int step);
    int selectiveUndo(int step, float keep);
    int selectivePreview(int step, float keep, int maxSide, std::uint8_t* out, int* outW, int* outH);

    static constexpr std::size_t kMaxThumbs = 32;
    static constexpr std::size_t kMaxThumbBytes = 8u * 1024u * 1024u;
    static constexpr std::uint32_t kMaxBudgetBytes = 24u * 1024u * 1024u;
    // Instantanés + vignettes = au plus 24 Mo (16 + 8).
    static constexpr std::size_t kMaxSnapshotBytes = 8u * 1024u * 1024u;  // + 8 Mo de vignettes + moteur temporaire : reste sous ~40 Mo au total
    static constexpr int kInitialStride = 8;
    static constexpr int kMaxStride = 1024;

    struct Stats {
        std::size_t snapshotBytes = 0;
        std::size_t thumbBytes = 0;
        std::size_t peakBytes = 0;      // plus haut de snapshotBytes + thumbBytes
        std::size_t snapshotCount = 0;
        int stride = 0;
        std::uint32_t enginePoolBytes = 0;   // mémoire du magasin de tuiles du moteur temporaire
    };
    Stats stats() const;

private:
    struct Thumb {
        int step = 0;
        int maxSide = 0;
        int w = 0;
        int h = 0;
        std::vector<std::uint8_t> rgba;
    };

    struct Snapshot;
    struct SnapTile;

    // Index borné des traits récents (gomme de traits sur la toile). Construit à partir du journal chargé, invalidé
    // dès que celui-ci change. Au plus kStrokeIndexSteps étapes ; chaque entrée est rangée par calque et par tuile de
    // toile (liste d'indices, au plus kStrokeIndexMaxTilesPerEntry tuiles par entrée, au-delà : liste « large »).
    // Mémoire : au plus 512 entrées de 64 octets plus 512 × 64 indices de 2 octets (environ 100 Ko).
    static constexpr std::size_t kStrokeIndexSteps = 512;
    static constexpr int kStrokeIndexMaxTilesPerEntry = 64;
    static constexpr float kStrokeIndexMaxTolerance = 24.f;

    enum class IndexKind : std::uint8_t {
        Stroke,   // trait de peinture que le repérage sait reconstruire
        Blocker,  // trait qui modifie les pixels existants (gomme, estompe, aquarelle...) : gêne seulement sous son emprise
    };
    struct IndexEntry {
        std::uint32_t step = 0;          // étape de la frise (1 = la première)
        std::uint32_t layerId = 0;
        IndexKind kind = IndexKind::Stroke;
        float minX = 0.f, minY = 0.f, maxX = 0.f, maxY = 0.f;   // emprise, portée du pinceau comprise, sans tolérance
        std::size_t beginIdx = 0;        // indice du STROKE_BEGIN dans records_
        std::size_t endIdx = 0;          // indice du STROKE_END (exclu : fin de l'étape)
        float arc = 0.f;
        std::uint8_t tileableMode = 0;   // trait raccordé : 0=off, 1=X+Y, 2=X seul, 3=Y seul
    };
    struct StrokeIndex {
        bool valid = false;
        std::int64_t journalSize = -1;
        std::size_t recordCount = 0;
        std::uint64_t lastSeq = 0;
        std::vector<IndexEntry> entries;                                     // du plus ancien au plus récent
        std::unordered_map<std::uint64_t, std::vector<std::uint16_t>> tiles;  // (calque, tuile) -> indices d'entrées
        std::unordered_map<std::uint32_t, std::vector<std::uint16_t>> wide;   // calque -> entrées trop larges
        std::unordered_map<std::uint32_t, std::uint32_t> barrier;             // calque (0 = tous) -> dernière étape infranchissable
    };

    void rebuildStrokeIndex();
    bool decodeStrokeEntry(const IndexEntry& entry, StrokeBeginPayload& stroke, std::vector<BrushSample>& samples,
                           float& arc, float& maxSegment);
    bool strokeHitsPoint(const IndexEntry& entry, float x, float y, float tolerance, float& arc, bool& unsupported);

    // Retrait sélectif présent dans le journal.
    struct SelectiveStep {
        int step = 0;
        int target = 0;
        std::uint32_t layerId = 0;
        bool undone = false;             // annulé à l'étape suivante : les deux se compensent au rejeu
        float keep = 0.f;                // part d'opacité conservée (0 = retiré)
    };
    // Enregistrements à sauter pour rejouer l'histoire comme si une étape n'avait pas eu lieu.
    struct SelectiveReplay {
        int firstStep = 0;                                          // première étape sautée ou réécrite
        std::vector<std::pair<std::size_t, std::size_t>> skips;     // intervalles [début, fin) croissants
        std::vector<std::pair<std::size_t, float>> fades;           // (STROKE_BEGIN, part d'opacité conservée)
    };
    // Un retrait antérieur est un correctif de tuiles calculé AVEC l'étape visée : le rejouer la ferait réapparaître.
    // Il est donc sauté avec sa propre cible. Faux si l'étape est déjà retirée ou si un annuler/rétablir s'intercale.
    bool planSelectiveReplay(int step, std::uint32_t layerId, float keep, SelectiveReplay& plan) const;
    // Rejoue dans le moteur temporaire l'histoire modifiée par `plan`, puis relève les tuiles du calque qui diffèrent
    // du document. ES_ERR_UNSUPPORTED si l'alpha du calque est verrouillé et que la transparence changerait.
    // `tiles` nul : aperçu, les correctifs ne sont pas gardés.
    int replayAltered(const SelectiveReplay& plan, std::uint32_t layerId, std::vector<TilePatchEntry>* tiles);
    void restoreOtherLayers(std::uint32_t layerId);
    bool undoTargetsStayKnown(const SelectiveReplay& plan) const;
    int prepareSelective(int step, float keep, std::uint32_t& layerId, SelectiveReplay& plan);
    // Indice du premier enregistrement propre à l'étape (STROKE_BEGIN pour un trait) ; faux si le journal est incohérent.
    bool stepHead(int step, std::size_t& startIdx) const;
    bool isTargetOfSelectiveUndo(int step, std::uint32_t layerId) const;
    // Vrai si un masque du calque ou d'un de ses groupes cache entièrement le pixel touché ; sinon `visible` dit s'il
    // reste un pixel non transparent et non masqué à moins de `radius`.
    bool hiddenByMask(std::uint32_t layerId, float x, float y, float radius, bool& visible) const;

    int reloadJournalIfChanged();
    std::uint32_t selectiveUndoTarget(int step, std::size_t& startIdx);
    bool takeSnapshot(int step, std::size_t idx);
    bool restoreSnapshot(const Snapshot& snap);
    void clearSnapshots();
    void enforceSnapshotBudget();
    std::size_t snapshotBytes() const;
    void notePeak();
    int rebuildTempEngine();
    void destroyTempEngine();
    bool presentOptionsChanged() const;
    const Thumb* findThumb(int step, int maxSide);
    void storeThumb(int step, int maxSide, int w, int h, const std::uint8_t* rgba);

    Engine& owner_;
    std::string tempDir_;
    std::unique_ptr<CpuRenderBackend> backend_;
    std::unique_ptr<Engine> engine_;
    PresentOptions presentOptions_{};

    std::vector<JournalRecord> records_;
    std::vector<std::size_t> stepEnd_;   // stepEnd_[s - 1] = indice de fin (exclu) de l'étape s
    std::vector<SelectiveStep> selectiveSteps_;
    bool journalLoaded_ = false;
    std::int64_t journalSize_ = -1;

    int cursorStep_ = 0;                 // dernière étape rejouée dans engine_
    std::size_t cursorIdx_ = 0;          // enregistrements déjà rejoués

    std::vector<std::unique_ptr<Snapshot>> snapshots_;   // triés par étape croissante ; [0] = étape 0
    int stride_ = kInitialStride;
    std::size_t peakBytes_ = 0;

    StrokeIndex strokeIndex_;            // gomme de traits sur la toile (voir rebuildStrokeIndex)

    std::list<Thumb> thumbs_;            // tête = plus récent
    std::size_t thumbBytes_ = 0;
};

} // namespace esquisse
