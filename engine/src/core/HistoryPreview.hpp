#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <vector>

#include "core/RenderBackend.hpp"
#include "doc/journal.hpp"
#include "esquisse_engine.h"

namespace esquisse {

class Engine;
class CpuRenderBackend;

/// Aperçus de la frise d'historique. Garde un moteur temporaire CPU persistant et un curseur « étape
/// rejouée » : demander l'étape s ≥ curseur ne rejoue que les enregistrements manquants.
/// Pas de points de reprise dans cette version : une étape en arrière réinitialise le moteur
/// temporaire et rejoue 0..s (coût O(s)). La frise se parcourt surtout par petits pas ; un cache LRU
/// de vignettes par (étape, taille) rend instantanés les retours sur les étapes déjà vues.
/// Thread moteur uniquement. Possédé par `Engine` (`historyPreview_`), libéré par `historyPreviewEnd()`.
class HistoryPreviewCache {
public:
    explicit HistoryPreviewCache(Engine& owner);
    ~HistoryPreviewCache();

    HistoryPreviewCache(const HistoryPreviewCache&) = delete;
    HistoryPreviewCache& operator=(const HistoryPreviewCache&) = delete;

    int preview(int step, int maxSide, std::uint8_t* out, int* outW, int* outH);

    static constexpr std::size_t kMaxThumbs = 32;
    static constexpr std::size_t kMaxThumbBytes = 8u * 1024u * 1024u;
    static constexpr std::uint32_t kMaxBudgetBytes = 24u * 1024u * 1024u;

private:
    struct Thumb {
        int step = 0;
        int maxSide = 0;
        int w = 0;
        int h = 0;
        std::vector<std::uint8_t> rgba;
    };

    int reloadJournalIfChanged();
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
    bool journalLoaded_ = false;
    std::int64_t journalSize_ = -1;

    int cursorStep_ = 0;                 // dernière étape rejouée dans engine_
    std::size_t cursorIdx_ = 0;          // enregistrements déjà rejoués

    std::list<Thumb> thumbs_;            // tête = plus récent
    std::size_t thumbBytes_ = 0;
};

} // namespace esquisse
