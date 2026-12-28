// Sélection au lasso et transformation (v3) : même modèle que le remplissage (opération CPU sur les tuiles du calque,
// une entrée d'historique par instantanés de tuiles, un enregistrement au journal rejoué à l'identique).
// Mémoire : aucun tampon de la taille de la toile. Masque par tuiles (cache de 32 tuiles = 2 Mo), fenêtre source
// de 1 Mpx au plus pour la transformation (4 Mo + pyramide), 4 tuiles de travail (1 Mo), texture d'aperçu <= 2048².
// Pic d'une transformation d'un calque 4096² entier : ~2 Mo (masque) + ~5,5 Mo (fenêtre et pyramide) + ~1 Mo (tuiles)
// + au plus ~4 Mo d'instantanés d'historique en RAM (le reste est versé dans undo.pack au fil de l'eau) côté CPU ;
// côté GPU : la texture d'aperçu de 2048² × 4 = 16 Mo.
#include "core/Engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <iterator>
#include <unordered_map>

#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTile = static_cast<int>(kTileWidth);
constexpr std::size_t kSpillThresholdBytes = 4u * 1024u * 1024u;
constexpr int kMaxPreviewTexSide = 2048;
constexpr float kMaxCoord = 1.0e6f;

std::uint32_t packTile(int tx, int ty) noexcept {
    return (static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx);
}

CanvasRect intersectRect(const CanvasRect& a, const CanvasRect& b) noexcept {
    const CanvasRect r{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
    return r.empty() ? CanvasRect{} : r;
}

struct TileRange {
    int tx0 = 0, ty0 = 0, tx1 = -1, ty1 = -1;   // bornes incluses ; vide si tx1 < tx0
    bool empty() const noexcept { return tx1 < tx0 || ty1 < ty0; }
    bool contains(int tx, int ty) const noexcept { return tx >= tx0 && tx <= tx1 && ty >= ty0 && ty <= ty1; }
};

TileRange tileRangeOf(const CanvasRect& r) noexcept {
    if (r.empty()) {
        return TileRange{};
    }
    return TileRange{r.x0 / kTile, r.y0 / kTile, (r.x1 - 1) / kTile, (r.y1 - 1) / kTile};
}

long floorDivL(long a, long b) noexcept {
    long q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) {
        --q;
    }
    return q;
}

// pixel × (255 − couverture) sur toute une tuile ; renvoie vrai si la tuile change.
bool hollowTile(std::uint8_t* px, SelectionTileKind kind, const std::uint8_t* mask) noexcept {
    bool changed = false;
    if (kind == SelectionTileKind::Full) {
        for (std::size_t i = 0; i < kTileBytes; ++i) {
            if (px[i] != 0) {
                changed = true;
                px[i] = 0;
            }
        }
    } else if (kind == SelectionTileKind::Partial) {
        for (std::size_t p = 0; p < kTilePixels; ++p) {
            const std::uint8_t cov = mask[p];
            if (cov == 0) {
                continue;
            }
            const std::uint8_t inv = static_cast<std::uint8_t>(255u - cov);
            for (int c = 0; c < 4; ++c) {
                const std::uint8_t v = pixel_math::mul255(px[4 * p + c], inv);
                if (v != px[4 * p + c]) {
                    changed = true;
                    px[4 * p + c] = v;
                }
            }
        }
    }
    return changed;
}

// pixel × couverture (le contenu soulevé ou copié) ; out peut être distinct de px.
void liftTile(const std::uint8_t* px, SelectionTileKind kind, const std::uint8_t* mask, std::uint8_t* out) noexcept {
    if (kind == SelectionTileKind::Full) {
        std::memcpy(out, px, kTileBytes);
    } else if (kind == SelectionTileKind::Partial) {
        for (std::size_t p = 0; p < kTilePixels; ++p) {
            const std::uint8_t cov = mask[p];
            for (int c = 0; c < 4; ++c) {
                out[4 * p + c] = (cov == 255) ? px[4 * p + c] : pixel_math::mul255(px[4 * p + c], cov);
            }
        }
    } else {
        std::memset(out, 0, kTileBytes);
    }
}

bool allZero(const std::uint8_t* px) noexcept {
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        std::uint32_t v = 0;
        std::memcpy(&v, px + i, 4);
        if (v != 0u) {
            return false;
        }
    }
    return true;
}

// Pixels d'origine × couverture, fournis à TransformRenderer ; lit les tuiles d'origine par `readTile`.
class TileLiftSource final : public LiftedSource {
public:
    using ReadTile = std::function<void(int tx, int ty, std::uint8_t* out)>;

    TileLiftSource(ReadTile read, SelectionMaskCache& cache, const CanvasRect& box, int canvasW, int canvasH)
        : read_(std::move(read)), cache_(cache), box_(box), canvasW_(canvasW), canvasH_(canvasH),
          tile_(kTileBytes) {}

    void readRegion(int x0, int y0, int w, int h, std::uint8_t* out) override {
        std::memset(out, 0, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        const CanvasRect want = intersectRect(CanvasRect{x0, y0, x0 + w, y0 + h},
                                              intersectRect(box_, CanvasRect{0, 0, canvasW_, canvasH_}));
        const TileRange tr = tileRangeOf(want);
        if (tr.empty()) {
            return;
        }
        for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
            for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
                const std::uint8_t* mask = nullptr;
                const SelectionTileKind kind = cache_.get(tx, ty, mask);
                if (kind == SelectionTileKind::Empty) {
                    continue;
                }
                read_(tx, ty, tile_.data());
                const CanvasRect r = intersectRect(want, CanvasRect{tx * kTile, ty * kTile, (tx + 1) * kTile, (ty + 1) * kTile});
                for (int y = r.y0; y < r.y1; ++y) {
                    for (int x = r.x0; x < r.x1; ++x) {
                        const std::size_t lp = static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                                               static_cast<std::size_t>(x - tx * kTile);
                        const std::uint8_t cov = (kind == SelectionTileKind::Full) ? 255 : mask[lp];
                        if (cov == 0) {
                            continue;
                        }
                        std::uint8_t* d = out + (static_cast<std::size_t>(y - y0) * static_cast<std::size_t>(w) +
                                                 static_cast<std::size_t>(x - x0)) * 4u;
                        const std::uint8_t* s = tile_.data() + lp * 4u;
                        for (int c = 0; c < 4; ++c) {
                            d[c] = (cov == 255) ? s[c] : pixel_math::mul255(s[c], cov);
                        }
                    }
                }
            }
        }
    }

private:
    ReadTile read_;
    SelectionMaskCache& cache_;
    CanvasRect box_;
    int canvasW_;
    int canvasH_;
    std::vector<std::uint8_t> tile_;
};

CanvasRect coverageSupport(const SelectionDesc& desc, int canvasW, int canvasH) {
    return esquisse::selectionCoverageBounds(desc, canvasW, canvasH);
}

// Couverture de la sélection (et non des pixels) fournie à MeshRenderer pour déformer le voile comme le contenu : un
// pixel prémultiplié (0, 0, 0, couverture) ; hors du cadre ou de la toile, 0.
class MaskLiftSource final : public LiftedSource {
public:
    MaskLiftSource(SelectionMaskCache& cache, const CanvasRect& box, int canvasW, int canvasH)
        : cache_(cache), box_(box), canvasW_(canvasW), canvasH_(canvasH) {}

    void readRegion(int x0, int y0, int w, int h, std::uint8_t* out) override {
        std::memset(out, 0, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        const CanvasRect want = intersectRect(CanvasRect{x0, y0, x0 + w, y0 + h},
                                              intersectRect(box_, CanvasRect{0, 0, canvasW_, canvasH_}));
        const TileRange tr = tileRangeOf(want);
        if (tr.empty()) {
            return;
        }
        for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
            for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
                const std::uint8_t* mask = nullptr;
                const SelectionTileKind kind = cache_.get(tx, ty, mask);
                if (kind == SelectionTileKind::Empty) {
                    continue;
                }
                const CanvasRect r = intersectRect(want, CanvasRect{tx * kTile, ty * kTile, (tx + 1) * kTile, (ty + 1) * kTile});
                for (int y = r.y0; y < r.y1; ++y) {
                    for (int x = r.x0; x < r.x1; ++x) {
                        const std::uint8_t cov = (kind == SelectionTileKind::Full)
                            ? 255
                            : mask[static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                                   static_cast<std::size_t>(x - tx * kTile)];
                        out[(static_cast<std::size_t>(y - y0) * static_cast<std::size_t>(w) +
                             static_cast<std::size_t>(x - x0)) * 4u + 3u] = cov;
                    }
                }
            }
        }
    }

private:
    SelectionMaskCache& cache_;
    CanvasRect box_;
    int canvasW_;
    int canvasH_;
};

} // namespace

// --- Aides internes ---------------------------------------------------------------------------------

void Engine::spillGrowingEntry(UndoEntry& entry) {
    // Un grand calque (4096²) ne doit pas garder des dizaines de Mo d'instantanés en RAM pendant l'opération.
    if (entry.ramBytes > kSpillThresholdBytes) {
        entry.spilled = false;
        spillUndoEntry(entry);
    }
}

void Engine::uploadTilesFromStore(std::uint32_t layerId, const std::vector<std::uint32_t>& packedTiles) {
    if (!backendReady() || layerId != activeLayerId_) {
        return;
    }
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
    for (const std::uint32_t packed : packedTiles) {
        const int tx = static_cast<int>(packed & 0xFFFFu);
        const int ty = static_cast<int>(packed >> 16);
        const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
        if (tileStore_->state(key) == TileState::Empty) {
            backend_->uploadActiveTile(tx, ty, nullptr);
        } else {
            tileStore_->read(key, scratchTileA_.data());
            backend_->uploadActiveTile(tx, ty, scratchTileA_.data());
        }
    }
}

void Engine::refreshBackendAfterTileEdits(std::uint32_t layerId, const std::vector<std::uint32_t>& packedTiles) {
    if (!backendReady() || packedTiles.empty()) {
        return;
    }
    const int layerIdx = findLayerIndex(layerId);
    const int activeIdx = findLayerIndex(activeLayerId_);
    if (layerIdx < 0 || activeIdx < 0) {
        return;
    }
    if (layerId == activeLayerId_) {
        uploadTilesFromStore(layerId, packedTiles);
        if (finalMode_) {
            for (const std::uint32_t packed : packedTiles) {
                updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
            }
        }
    } else if (layerIdx < activeIdx) {
        rebuildComposite(RenderBackend::Composite::Below);
        syncActiveClipBase();
        if (finalMode_) {
            updateFinalTilesForRect(CanvasRect{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)});
        }
    } else if (finalMode_) {
        for (const std::uint32_t packed : packedTiles) {
            updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
        }
    } else {
        rebuildComposite(RenderBackend::Composite::Above);
    }
}

CanvasRect Engine::computeLiftBox(std::uint32_t layerId, const SelectionDesc& desc, SelectionMaskCache& cache) {
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const CanvasRect bounds = esquisse::selectionCoverageBounds(desc, cw, ch);
    const TileRange tr = tileRangeOf(bounds);
    CanvasRect box{};
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
    for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
        for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(key) == TileState::Empty) {
                continue;
            }
            const std::uint8_t* mask = nullptr;
            if (cache.get(tx, ty, mask) == SelectionTileKind::Empty) {
                continue;
            }
            const CanvasRect r = intersectRect(bounds, CanvasRect{tx * kTile, ty * kTile, (tx + 1) * kTile, (ty + 1) * kTile});
            box = unionRect(box, r);
        }
    }
    return box;
}

// --- Effacer ------------------------------------------------------------------------------------------

int Engine::executeSelectionErase(std::uint32_t layerId, const SelectionDesc& desc, bool updateBackend,
                                  bool targetMask) {
    noteSourceEdit(layerId);
    const int nodeIdx = findLayerIndex(layerId);
    if (nodeIdx < 0 || (targetMask && !hasMask(layers_[static_cast<std::size_t>(nodeIdx)]))) {
        return ES_ERR_CORRUPTED;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const TileRange tr = tileRangeOf(esquisse::selectionCoverageBounds(desc, cw, ch));
    if (tr.empty()) {
        return ES_OK;
    }
    SelectionMaskCache cache(desc);
    UndoEntry entry;
    if (targetMask) {
        // Effacer un masque : niveau 0 (caché), dans la sélection.
        const LayerState& node = layers_[static_cast<std::size_t>(nodeIdx)];
        std::vector<std::uint8_t> coverage(kMaskTileBytes);
        for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
            for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
                const std::uint8_t* mask = nullptr;
                const SelectionTileKind kind = cache.get(tx, ty, mask);
                if (kind == SelectionTileKind::Empty) {
                    continue;
                }
                if (kind == SelectionTileKind::Full) {
                    std::fill(coverage.begin(), coverage.end(), std::uint8_t{255});
                } else {
                    std::memcpy(coverage.data(), mask, kMaskTileBytes);
                }
                blendMaskTile(node, tx, ty, coverage.data(), 0, 255, entry);
            }
        }
        if (!entry.tiles.empty()) {
            entry.spilled = false;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
            if (updateBackend && backendReady()) {
                syncBackendLayersAndComposites();
            }
        }
        return ES_OK;
    }
    std::vector<std::uint32_t> modified;
    std::vector<std::uint8_t> tile(kTileBytes);
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);

    for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
        for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(key) == TileState::Empty) {
                continue;
            }
            const std::uint8_t* mask = nullptr;
            const SelectionTileKind kind = cache.get(tx, ty, mask);
            if (kind == SelectionTileKind::Empty) {
                continue;
            }
            tileStore_->read(key, tile.data());
            if (!hollowTile(tile.data(), kind, mask)) {
                continue;
            }
            UndoTileSnapshot snap = captureSnapshotFromStore(key);   // état d'avant, lu dans le magasin
            entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            entry.tiles.push_back(std::move(snap));
            tileStore_->write(key, tile.data());
            dirtyKeys_.insert(key);
            modified.push_back(packTile(tx, ty));
            spillGrowingEntry(entry);
        }
    }

    if (!entry.tiles.empty()) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
        if (updateBackend) {
            refreshBackendAfterTileEdits(layerId, modified);
        }
    }
    return ES_OK;
}

// --- Copier / couper vers un nouveau calque -------------------------------------------------------------

int Engine::executeSelectionToLayer(std::uint32_t layerId, std::uint32_t newLayerId, bool cut,
                                    const SelectionDesc& desc, bool updateBackend) {
    noteSourceEdit(layerId);
    const int srcIdx = findLayerIndex(layerId);
    if (srcIdx < 0) {
        return ES_ERR_CORRUPTED;
    }
    if (newLayerId == 0 || newLayerId > 0xFFFFu || findLayerIndex(newLayerId) >= 0) {
        return ES_ERR_CORRUPTED;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);

    // Au-dessus du calque source et des calques écrêtés qui lui sont rattachés (sinon ils s'écrêteraient sur la copie).
    int insertIdx = srcIdx + 1;
    while (insertIdx < static_cast<int>(layers_.size()) && layers_[static_cast<std::size_t>(insertIdx)].clip) {
        ++insertIdx;
    }
    LayerState ls;
    ls.id = newLayerId;
    ls.opacity = 1.0f;
    ls.blend_mode = ES_BLEND_NORMAL;
    ls.visible = true;
    ls.alpha_lock = false;
    ls.clip = false;
    ls.name = "Sélection";
    layers_.insert(layers_.begin() + insertIdx, ls);
    renumberLayers();
    nextLayerId_ = std::max(nextLayerId_, newLayerId + 1u);

    SelectionMaskCache cache(desc);
    const TileRange tr = tileRangeOf(esquisse::selectionCoverageBounds(desc, cw, ch));
    UndoEntry entry;
    entry.layerChange = LayerChange::Remove;
    entry.layerState.id = newLayerId;
    std::vector<std::uint32_t> modified;
    std::vector<std::uint8_t> src(kTileBytes);
    std::vector<std::uint8_t> copy(kTileBytes);
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
    const std::uint16_t nid = static_cast<std::uint16_t>(newLayerId);

    for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
        for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (tileStore_->state(key) == TileState::Empty) {
                continue;
            }
            const std::uint8_t* mask = nullptr;
            const SelectionTileKind kind = cache.get(tx, ty, mask);
            if (kind == SelectionTileKind::Empty) {
                continue;
            }
            tileStore_->read(key, src.data());
            liftTile(src.data(), kind, mask, copy.data());
            if (!allZero(copy.data())) {
                const TileKey nkey = makeTileKey(nid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                tileStore_->write(nkey, copy.data());
                dirtyKeys_.insert(nkey);
            }
            if (cut && hollowTile(src.data(), kind, mask)) {
                UndoTileSnapshot snap = captureSnapshotFromStore(key);
                entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
                entry.tiles.push_back(std::move(snap));
                tileStore_->write(key, src.data());
                dirtyKeys_.insert(key);
                modified.push_back(packTile(tx, ty));
                spillGrowingEntry(entry);
            }
        }
    }

    entry.spilled = false;
    undoStack_.push_back(std::move(entry));
    redoStack_.clear();
    enforceUndoLimits();

    if (updateBackend && backendReady()) {
        uploadTilesFromStore(layerId, modified);
        syncBackendLayersAndComposites();
    }
    return ES_OK;
}

// --- Masque lié (évolution 19, §4.5) ---------------------------------------------------------------------

// Tuile de masque d'origine, en pixels (v, v, v, 255) pour les rééchantillonneurs prémultipliés : une tuile déjà
// réécrite se relit dans son instantané. Hors toile : transparent.
void Engine::expandOriginalMask(UndoEntry& entry, const std::unordered_map<TileKey, std::size_t>& captured,
                                std::uint32_t nodeId, int tx, int ty, std::uint8_t* out) {
    std::memset(out, 0, kTileBytes);
    const LayerState* node = findNode(nodeId);
    if (node == nullptr || tx < 0 || ty < 0 || tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
        return;
    }
    const std::vector<std::uint8_t> values = originalMaskTile(entry, captured, *node, tx, ty);
    for (std::size_t p = 0; p < kTilePixels; ++p) {
        out[p * 4u] = out[p * 4u + 1u] = out[p * 4u + 2u] = values[p];
        out[p * 4u + 3u] = 255;
    }
}

std::vector<std::uint8_t> Engine::originalMaskTile(UndoEntry& entry,
                                                   const std::unordered_map<TileKey, std::size_t>& captured,
                                                   const LayerState& node, int tx, int ty) {
    std::vector<std::uint8_t> values;
    const TileKey key = makeTileKey(static_cast<std::uint16_t>(node.id), static_cast<std::uint16_t>(tx),
                                    static_cast<std::uint16_t>(ty)) | kLayerMask8Plane;
    const auto it = captured.find(key);
    if (it != captured.end()) {
        bool isEmpty = false;
        if (decodeSnapshotToPixels(entry.tiles[it->second], values, isEmpty)) {
            if (isEmpty) {
                std::fill(values.begin(), values.end(), node.mask_default);
            }
            return values;
        }
    }
    values.resize(kMaskTileBytes);
    readMaskTile(node, tx, ty, values.data());
    return values;
}

// Le masque suit le contenu : la zone quittée reprend mask_default, les valeurs soulevées sont reposées par-dessus.
template <class Renderer>
void Engine::transformMaskTiles(std::uint32_t nodeId, Renderer& renderer, SelectionMaskCache& cache,
                                const CanvasRect& liftBox, const CanvasRect& dstRect, UndoEntry& entry,
                                std::unordered_map<TileKey, std::size_t>& captured) {
    const LayerState* node = findNode(nodeId);
    if (node == nullptr || liftBox.empty()) {
        return;
    }
    const std::uint8_t def = node->mask_default;
    // Masque encore uniforme : toute transformation le laisse tel quel.
    bool allocated = false;
    for (int ty = 0; ty < static_cast<int>(tilesY_) && !allocated; ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_) && !allocated; ++tx) {
            allocated = tileStore_->state(makeTileKey(static_cast<std::uint16_t>(nodeId), static_cast<std::uint16_t>(tx),
                                                      static_cast<std::uint16_t>(ty)) | kLayerMask8Plane) !=
                        TileState::Empty;
        }
    }
    if (!allocated) {
        return;
    }
    const CanvasRect canvas{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)};
    const TileRange ra = tileRangeOf(liftBox);
    const TileRange rb = tileRangeOf(dstRect);
    TileRange all = ra;
    if (!rb.empty()) {
        all.tx0 = std::min(ra.tx0, rb.tx0);
        all.ty0 = std::min(ra.ty0, rb.ty0);
        all.tx1 = std::max(ra.tx1, rb.tx1);
        all.ty1 = std::max(ra.ty1, rb.ty1);
    }
    std::vector<std::uint8_t> lifted(kTileBytes);
    for (int ty = all.ty0; ty <= all.ty1; ++ty) {
        for (int tx = all.tx0; tx <= all.tx1; ++tx) {
            const bool inA = ra.contains(tx, ty);
            const bool inB = rb.contains(tx, ty);
            if (!inA && !inB) {
                continue;
            }
            const std::vector<std::uint8_t> orig = originalMaskTile(entry, captured, *node, tx, ty);
            std::vector<std::uint8_t> res = orig;
            const CanvasRect tileRect{tx * kTile, ty * kTile, (tx + 1) * kTile, (ty + 1) * kTile};
            if (inA) {
                const std::uint8_t* sel = nullptr;
                const SelectionTileKind kind = cache.get(tx, ty, sel);
                const CanvasRect r = intersectRect(tileRect, canvas);
                for (int y = r.y0; y < r.y1 && kind != SelectionTileKind::Empty; ++y) {
                    for (int x = r.x0; x < r.x1; ++x) {
                        const std::size_t p = static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                                              static_cast<std::size_t>(x - tx * kTile);
                        const std::uint8_t c = kind == SelectionTileKind::Full ? 255 : sel[p];
                        if (c == 0 || res[p] == def) {
                            continue;
                        }
                        const unsigned v = static_cast<unsigned>(pixel_math::mul255(res[p], static_cast<std::uint8_t>(255 - c))) +
                                           pixel_math::mul255(def, c);
                        res[p] = static_cast<std::uint8_t>(std::min(v, 255u));
                    }
                }
            }
            if (inB) {
                const CanvasRect r = intersectRect(intersectRect(tileRect, canvas), dstRect);
                if (!r.empty()) {
                    const int rw = r.x1 - r.x0;
                    renderer.render(r, lifted.data());
                    for (int y = r.y0; y < r.y1; ++y) {
                        for (int x = r.x0; x < r.x1; ++x) {
                            const std::uint8_t* s = lifted.data() + (static_cast<std::size_t>(y - r.y0) * rw +
                                                                     static_cast<std::size_t>(x - r.x0)) * 4u;
                            if (s[3] == 0) {
                                continue;
                            }
                            std::uint8_t& d = res[static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                                                  static_cast<std::size_t>(x - tx * kTile)];
                            const unsigned v = static_cast<unsigned>(s[0]) +
                                               pixel_math::mul255(d, static_cast<std::uint8_t>(255 - s[3]));
                            d = static_cast<std::uint8_t>(std::min(v, 255u));
                        }
                    }
                }
            }
            if (orig == res) {
                continue;
            }
            const TileKey key = makeTileKey(static_cast<std::uint16_t>(nodeId), static_cast<std::uint16_t>(tx),
                                            static_cast<std::uint16_t>(ty)) | kLayerMask8Plane;
            captured[key] = entry.tiles.size();
            captureInto(entry, key);
            writeMaskTile(key, res.data(), def);
            spillGrowingEntry(entry);
        }
    }
}

// --- Transformation (commit) ----------------------------------------------------------------------------

int Engine::executeTransform(std::uint32_t layerId, const Affine& m, const SelectionDesc& desc, bool updateBackend,
                             std::vector<std::uint32_t>* outTouched, bool withMask) {
    noteSourceEdit(layerId);
    if (findLayerIndex(layerId) < 0) {
        return ES_ERR_CORRUPTED;
    }
    if (!isUsableAffine(m)) {
        return ES_ERR_ARGUMENT;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const CanvasRect canvas{0, 0, cw, ch};
    SelectionMaskCache cache(desc);
    const CanvasRect liftBox = computeLiftBox(layerId, desc, cache);
    const LayerState* node = findNode(layerId);
    withMask = withMask && node != nullptr && hasMask(*node);
    if (liftBox.empty() && !withMask) {
        return ES_OK;
    }
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);

    UndoEntry entry;
    std::unordered_map<TileKey, std::size_t> captured;   // tuile déjà réécrite -> instantané de l'original
    std::vector<std::uint8_t> decodeBuf;

    // Les pixels sources viennent toujours de l'ORIGINAL : une tuile déjà réécrite se relit dans l'instantané.
    auto readOriginal = [&](int tx, int ty, std::uint8_t* out) {
        const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
        const auto it = captured.find(key);
        if (it != captured.end()) {
            bool isEmpty = false;
            if (decodeSnapshotToPixels(entry.tiles[it->second], decodeBuf, isEmpty)) {
                std::memcpy(out, decodeBuf.data(), kTileBytes);
                return;
            }
        }
        tileStore_->read(key, out);
    };

    TileLiftSource source(readOriginal, cache, liftBox, cw, ch);
    TransformRenderer renderer(m, liftBox, source);
    if (!liftBox.empty() && !renderer.valid()) {
        return ES_ERR_ARGUMENT;
    }
    const CanvasRect dstRect =
        liftBox.empty() ? CanvasRect{} : intersectRect(transformedBounds(m, liftBox), canvas);
    const TileRange ra = tileRangeOf(liftBox);
    const TileRange rb = tileRangeOf(dstRect);
    TileRange all = ra;
    if (!rb.empty()) {
        all.tx0 = std::min(ra.tx0, rb.tx0);
        all.ty0 = std::min(ra.ty0, rb.ty0);
        all.tx1 = std::max(ra.tx1, rb.tx1);
        all.ty1 = std::max(ra.ty1, rb.ty1);
    }

    std::vector<std::uint8_t> orig(kTileBytes);
    std::vector<std::uint8_t> res(kTileBytes);
    std::vector<std::uint8_t> lifted(kTileBytes);
    std::vector<std::uint32_t> modified;

    for (int ty = all.ty0; ty <= all.ty1; ++ty) {
        for (int tx = all.tx0; tx <= all.tx1; ++tx) {
            const bool inA = ra.contains(tx, ty);
            const bool inB = rb.contains(tx, ty);
            if (!inA && !inB) {
                continue;
            }
            if (outTouched != nullptr) {
                outTouched->push_back(packTile(tx, ty));
            }
            readOriginal(tx, ty, orig.data());
            std::memcpy(res.data(), orig.data(), kTileBytes);

            if (inA) {
                const std::uint8_t* mask = nullptr;
                const SelectionTileKind kind = cache.get(tx, ty, mask);
                hollowTile(res.data(), kind, mask);
            }
            if (inB) {
                const CanvasRect tileRect{tx * kTile, ty * kTile, (tx + 1) * kTile, (ty + 1) * kTile};
                const CanvasRect r = intersectRect(intersectRect(tileRect, canvas), dstRect);
                if (!r.empty()) {
                    const int rw = r.x1 - r.x0;
                    renderer.render(r, lifted.data());
                    for (int y = r.y0; y < r.y1; ++y) {
                        for (int x = r.x0; x < r.x1; ++x) {
                            const std::uint8_t* s = lifted.data() + (static_cast<std::size_t>(y - r.y0) * rw +
                                                                     static_cast<std::size_t>(x - r.x0)) * 4u;
                            if (s[3] == 0 && s[0] == 0 && s[1] == 0 && s[2] == 0) {
                                continue;
                            }
                            std::uint8_t* d = res.data() + (static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                                                            static_cast<std::size_t>(x - tx * kTile)) * 4u;
                            pixel_math::blendSourceOver(d, s[0], s[1], s[2], s[3]);
                        }
                    }
                }
            }
            if (std::memcmp(orig.data(), res.data(), kTileBytes) == 0) {
                continue;
            }
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            UndoTileSnapshot snap = captureSnapshotFromStore(key);
            entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            captured[key] = entry.tiles.size();
            entry.tiles.push_back(std::move(snap));
            tileStore_->write(key, res.data());
            dirtyKeys_.insert(key);
            modified.push_back(packTile(tx, ty));
            spillGrowingEntry(entry);
        }
    }

    if (withMask) {
        // Masque lié : même matrice sur la même sélection, même étape d'historique.
        const CanvasRect maskBox = intersectRect(esquisse::selectionBounds(desc, cw, ch), canvas);
        std::unordered_map<TileKey, std::size_t> maskCaptured;
        TileLiftSource maskSource(
            [&](int tx, int ty, std::uint8_t* out) {
                expandOriginalMask(entry, maskCaptured, layerId, tx, ty, out);
            },
            cache, maskBox, cw, ch);
        TransformRenderer maskRenderer(m, maskBox, maskSource);
        if (maskRenderer.valid()) {
            transformMaskTiles(layerId, maskRenderer, cache, maskBox,
                               intersectRect(transformedBounds(m, maskBox), canvas), entry, maskCaptured);
        }
    }

    if (!entry.tiles.empty()) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
        if (updateBackend) {
            refreshBackendAfterTileEdits(layerId, modified);
            if (withMask) {
                syncBackendLayersAndComposites();
            }
        }
    }
    return ES_OK;
}

int Engine::executeTransformMesh(std::uint32_t layerId, const MeshGrid3x3& mesh, const SelectionDesc& desc,
                                 bool updateBackend, std::vector<std::uint32_t>* outTouched, bool preview,
                                 bool withMask) {
    noteSourceEdit(layerId);
    if (findLayerIndex(layerId) < 0) {
        return ES_ERR_CORRUPTED;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const CanvasRect canvas{0, 0, cw, ch};
    SelectionMaskCache cache(desc);
    const CanvasRect liftBox = preview ? transform_.liftBox : computeLiftBox(layerId, desc, cache);
    const LayerState* node = findNode(layerId);
    withMask = withMask && !preview && node != nullptr && hasMask(*node);
    if (liftBox.empty() && !withMask) {
        return ES_OK;
    }

    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
    UndoEntry entry;
    std::unordered_map<TileKey, std::size_t> captured;
    std::vector<std::uint8_t> decodeBuf;
    auto readOriginal = [&](int tx, int ty, std::uint8_t* out) {
        if (tx < 0 || ty < 0 || tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
            std::memset(out, 0, kTileBytes);
            return;
        }
        const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
        // Une tuile déjà réécrite se relit dans son instantané, quel qu'en soit le codage (vide, uniforme, compressé,
        // brut, déversé) : sinon un voisin échantillonne des pixels déjà déformés.
        const auto it = captured.find(key);
        if (it != captured.end()) {
            bool isEmpty = false;
            if (decodeSnapshotToPixels(entry.tiles[it->second], decodeBuf, isEmpty)) {
                std::memcpy(out, decodeBuf.data(), kTileBytes);
                return;
            }
        }
        tileStore_->read(key, out);
    };

    TileLiftSource source(readOriginal, cache, liftBox, cw, ch);
    // La grille 3×3 couvre le cadre de la sélection (es_selection_bounds, toute la toile sans sélection), pas la seule
    // zone qui porte des pixels : une grille inchangée doit rendre le contenu à l'identique.
    MeshRenderer renderer(mesh, esquisse::selectionBounds(desc, cw, ch), source);
    if (!renderer.valid()) {
        return ES_ERR_ARGUMENT;
    }
    const CanvasRect dstRect = liftBox.empty() ? CanvasRect{} : intersectRect(meshBounds(mesh), canvas);
    const TileRange ra = tileRangeOf(liftBox);
    const TileRange rb = tileRangeOf(dstRect);
    TileRange all = ra;
    if (!rb.empty()) {
        all.tx0 = std::min(ra.tx0, rb.tx0);
        all.ty0 = std::min(ra.ty0, rb.ty0);
        all.tx1 = std::max(ra.tx1, rb.tx1);
        all.ty1 = std::max(ra.ty1, rb.ty1);
    }

    std::vector<std::uint8_t> orig(kTileBytes);
    std::vector<std::uint8_t> res(kTileBytes);
    std::vector<std::uint8_t> lifted(kTileBytes);
    std::vector<std::uint32_t> modified;

    for (int ty = all.ty0; ty <= all.ty1; ++ty) {
        for (int tx = all.tx0; tx <= all.tx1; ++tx) {
            const bool inA = ra.contains(tx, ty);
            const bool inB = rb.contains(tx, ty);
            if (!inA && !inB) continue;
            if (outTouched != nullptr) outTouched->push_back(packTile(tx, ty));
            readOriginal(tx, ty, orig.data());
            std::memcpy(res.data(), orig.data(), kTileBytes);
            if (inA) {
                const std::uint8_t* mask = nullptr;
                const SelectionTileKind kind = cache.get(tx, ty, mask);
                hollowTile(res.data(), kind, mask);
            }
            if (inB) {
                const CanvasRect tileRect{tx * kTile, ty * kTile, (tx + 1) * kTile, (ty + 1) * kTile};
                const CanvasRect r = intersectRect(intersectRect(tileRect, canvas), dstRect);
                if (!r.empty()) {
                    const int rw = r.x1 - r.x0;
                    renderer.render(r, lifted.data());
                    for (int y = r.y0; y < r.y1; ++y) {
                        for (int x = r.x0; x < r.x1; ++x) {
                            const std::uint8_t* s = lifted.data() + (static_cast<std::size_t>(y - r.y0) * rw +
                                                                     static_cast<std::size_t>(x - r.x0)) * 4u;
                            if (s[3] == 0 && s[0] == 0 && s[1] == 0 && s[2] == 0) continue;
                            std::uint8_t* d = res.data() + (static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                                                            static_cast<std::size_t>(x - tx * kTile)) * 4u;
                            pixel_math::blendSourceOver(d, s[0], s[1], s[2], s[3]);
                        }
                    }
                }
            }
            if (preview) {
                backend_->uploadActiveTile(tx, ty, res.data());
                if (finalMode_) updateFinalTile(tx, ty, res.data());
                continue;
            }
            if (std::memcmp(orig.data(), res.data(), kTileBytes) == 0) continue;
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            UndoTileSnapshot snap = captureSnapshotFromStore(key);
            entry.ramBytes += (snap.kind == UndoTileSnapshot::Kind::Uniform) ? 4u : snap.data.size();
            captured[key] = entry.tiles.size();
            entry.tiles.push_back(std::move(snap));
            tileStore_->write(key, res.data());
            dirtyKeys_.insert(key);
            modified.push_back(packTile(tx, ty));
            spillGrowingEntry(entry);
        }
    }
    if (withMask) {
        const CanvasRect maskBox = intersectRect(esquisse::selectionBounds(desc, cw, ch), canvas);
        std::unordered_map<TileKey, std::size_t> maskCaptured;
        TileLiftSource maskSource(
            [&](int tx, int ty, std::uint8_t* out) {
                expandOriginalMask(entry, maskCaptured, layerId, tx, ty, out);
            },
            cache, maskBox, cw, ch);
        MeshRenderer maskRenderer(mesh, esquisse::selectionBounds(desc, cw, ch), maskSource);
        if (maskRenderer.valid()) {
            transformMaskTiles(layerId, maskRenderer, cache, maskBox, intersectRect(meshBounds(mesh), canvas), entry,
                               maskCaptured);
        }
    }
    if (!entry.tiles.empty()) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
        if (updateBackend) {
            refreshBackendAfterTileEdits(layerId, modified);
            if (withMask) syncBackendLayersAndComposites();
        }
    }
    return ES_OK;
}

// --- API : sélection ------------------------------------------------------------------------------------

int Engine::selectionLasso(const float* xy, int nPoints, int mode) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (xy == nullptr || nPoints < 3 || static_cast<std::size_t>(nPoints) > kSelectionMaxPoints ||
        mode < 0 || mode > 2) {
        return ES_ERR_ARGUMENT;
    }
    for (int i = 0; i < 2 * nPoints; ++i) {
        if (!std::isfinite(xy[i]) || std::abs(xy[i]) > kMaxCoord) {
            return ES_ERR_ARGUMENT;
        }
    }
    if (selection_.pointCount() + static_cast<std::size_t>(nPoints) > kSelectionMaxPoints ||
        selection_.polys.size() >= kSelectionMaxPolygons) {
        if (mode != 0) {
            return ES_ERR_STATE;   // description trop lourde : remplacer ou désélectionner d'abord
        }
    }
    SelectionPolygon poly;
    poly.mode = kSelectionModeAdd;
    poly.xy.assign(xy, xy + 2 * nPoints);

    if (mode == 2 && selection_.whole) {
        return ES_OK;   // rien à retirer d'une absence de sélection
    }
    if (mode == 0 || selection_.whole) {
        SelectionDesc fresh;
        fresh.whole = false;
        fresh.invert = false;
        fresh.polys.push_back(std::move(poly));
        selection_ = std::move(fresh);
        refreshSelectionVeil();
        return ES_OK;
    }
    // L'inversion s'applique après les polygones : ajouter à une sélection inversée revient à retirer du support.
    const bool add = (mode == 1);
    poly.mode = (add != selection_.invert) ? kSelectionModeAdd : kSelectionModeSubtract;
    selection_.polys.push_back(std::move(poly));
    refreshSelectionVeil();
    return ES_OK;
}

int Engine::selectionAll() {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    SelectionDesc d;
    d.whole = false;
    d.invert = true;
    selection_ = std::move(d);
    refreshSelectionVeil();
    return ES_OK;
}

int Engine::selectionInvert() {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (selection_.whole) {
        selection_ = SelectionDesc{};
        selection_.whole = false;   // inverse de « tout » : sélection vide
        refreshSelectionVeil();
        return ES_OK;
    }
    selection_.invert = !selection_.invert;
    refreshSelectionVeil();
    return ES_OK;
}

int Engine::selectionClear() {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    selection_ = SelectionDesc{};
    refreshSelectionVeil();
    return ES_OK;
}

int Engine::saveNamedSelection(std::vector<std::uint8_t>& bytes) const {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (selection_.whole) {
        return ES_ERR_ARGUMENT;
    }
    bytes = encodeNamedSelection(selection_);
    return ES_OK;
}

int Engine::restoreNamedSelection(const std::vector<std::uint8_t>& bytes) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    SelectionDesc parsed;
    if (!decodeNamedSelection(bytes, parsed)) {
        return ES_ERR_ARGUMENT;
    }
    selection_ = std::move(parsed);
    refreshSelectionVeil();
    return ES_OK;
}

int Engine::selectionFeather(float radiusPx) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!std::isfinite(radiusPx) || radiusPx < 0.0f) {
        return ES_ERR_ARGUMENT;
    }
    if (selection_.whole) {
        return ES_OK;
    }
    selection_.featherPx = std::min(radiusPx, 32.0f);
    refreshSelectionVeil();
    return ES_OK;
}

int Engine::selectionExpand(float deltaPx) {
    if (!docOpen_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (!std::isfinite(deltaPx)) {
        return ES_ERR_ARGUMENT;
    }
    if (selection_.whole) {
        return ES_OK;
    }
    selection_.expand(deltaPx);
    refreshSelectionVeil();
    return ES_OK;
}

int Engine::selectionBounds(float outXywh[4]) const {
    if (outXywh == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    outXywh[0] = outXywh[1] = outXywh[2] = outXywh[3] = 0.0f;
    if (!docOpen_ || selection_.whole) {
        return 0;
    }
    const CanvasRect r = esquisse::selectionBounds(selection_, static_cast<int>(cfg_.canvas_w),
                                                   static_cast<int>(cfg_.canvas_h));
    if (r.empty()) {
        return 0;
    }
    outXywh[0] = static_cast<float>(r.x0);
    outXywh[1] = static_cast<float>(r.y0);
    outXywh[2] = static_cast<float>(r.x1 - r.x0);
    outXywh[3] = static_cast<float>(r.y1 - r.y0);
    return 1;
}

int Engine::selectionErase() {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    const bool maskTarget = editingMask();
    const std::uint32_t carrier = maskTarget ? editCarrier() : activeLayerId_;
    if (isProjectedLayer(carrier)) return ES_ERR_UNSUPPORTED;
    const int idx = findLayerIndex(carrier);
    // Le verrou alpha ne s'applique pas au masque.
    if (idx < 0 || (!maskTarget && layers_[static_cast<std::size_t>(idx)].alpha_lock)) {
        return ES_ERR_STATE;
    }
    if (!maskTarget && isVectorLayer(carrier)) {
        return ES_ERR_UNSUPPORTED;
    }
    const CanvasRect bounds = esquisse::selectionCoverageBounds(selection_, static_cast<int>(cfg_.canvas_w),
                                                        static_cast<int>(cfg_.canvas_h));
    if (bounds.empty()) {
        return ES_OK;
    }
    flushAndCollectReadbacks();

    SelectionEraseRecord rec;
    rec.layerId = carrier;
    rec.targetMask = maskTarget;
    rec.selection = selection_;
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::SELECTION_ERASE, encodeSelectionErase(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeSelectionErase(carrier, selection_, true, maskTarget);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}

int Engine::selectionToNewLayer(bool cut) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    const int idx = findLayerIndex(activeLayerId_);
    if (idx < 0 || (cut && layers_[static_cast<std::size_t>(idx)].alpha_lock)) {
        return ES_ERR_STATE;
    }
    if (cut && isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    const CanvasRect bounds = esquisse::selectionCoverageBounds(selection_, static_cast<int>(cfg_.canvas_w),
                                                                static_cast<int>(cfg_.canvas_h));
    if (bounds.empty()) {
        return ES_ERR_STATE;
    }
    if (nextLayerId_ > 0xFFFFu) {
        return ES_ERR_MEMORY;
    }
    flushAndCollectReadbacks();

    const std::uint32_t newId = nextLayerId_;
    SelectionToLayerRecord rec;
    rec.layerId = activeLayerId_;
    rec.newLayerId = newId;
    rec.cut = cut;
    rec.selection = selection_;
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::SELECTION_TO_LAYER, encodeSelectionToLayer(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeSelectionToLayer(activeLayerId_, newId, cut, selection_, true);
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return static_cast<int>(newId);
}

// --- API : transformation -------------------------------------------------------------------------------

CanvasRect Engine::transformPreviewDirty() const {
    CanvasRect r = transform_.liftBox;
    if (r.empty()) return r;
    if (transform_.isMesh) return clipToCanvas(unionRect(r, meshBounds(transform_.mesh)));
    const CanvasRect moved = transformedBounds(transform_.m, transform_.liftBox);
    r = unionRect(r, CanvasRect{moved.x0 - 2, moved.y0 - 2, moved.x1 + 2, moved.y1 + 2});
    return clipToCanvas(r);
}

bool Engine::transformSetupPreview() {
    transform_.previewReady = false;
    if (!backendReady() || !tileStore_ || transform_.liftBox.empty()) {
        return false;
    }
    if (transform_.isMesh) {
        transform_.meshPreviewTiles.clear();
        transformRenderMeshPreview();
        return transform_.previewReady;
    }
    const CanvasRect box = transform_.liftBox;
    const int w = box.x1 - box.x0;
    const int h = box.y1 - box.y0;
    int f = 1;
    long bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    for (;;) {
        bx0 = floorDivL(box.x0, f) * f;
        by0 = floorDivL(box.y0, f) * f;
        bx1 = ((box.x1 + f - 1) / f) * static_cast<long>(f);
        by1 = ((box.y1 + f - 1) / f) * static_cast<long>(f);
        if ((bx1 - bx0) / f <= kMaxPreviewTexSide && (by1 - by0) / f <= kMaxPreviewTexSide) {
            break;
        }
        f *= 2;
    }
    (void)w;
    (void)h;
    const int texW = static_cast<int>((bx1 - bx0) / f);
    const int texH = static_cast<int>((by1 - by0) / f);
    if (!backend_->liftedBegin(static_cast<int>(bx0), static_cast<int>(by0), texW, texH, f)) {
        return false;
    }
    transform_.texel = f;

    SelectionMaskCache cache(transform_.desc);
    const std::uint16_t lid = static_cast<std::uint16_t>(transform_.layerId);
    const TileRange tr = tileRangeOf(CanvasRect{static_cast<int>(bx0), static_cast<int>(by0),
                                                static_cast<int>(bx1), static_cast<int>(by1)});
    std::vector<std::uint8_t> src(kTileBytes);
    std::vector<std::uint8_t> lifted(kTileBytes);
    std::vector<std::uint8_t> texels(kTileBytes);
    for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
        for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
            if (tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
                continue;
            }
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            const std::uint8_t* mask = nullptr;
            SelectionTileKind kind = SelectionTileKind::Empty;
            bool hasContent = tileStore_->state(key) != TileState::Empty;
            if (hasContent) {
                kind = cache.get(tx, ty, mask);
                hasContent = (kind != SelectionTileKind::Empty);
            }
            if (hasContent) {
                tileStore_->read(key, src.data());
                liftTile(src.data(), kind, mask, lifted.data());
                applyLayerMask(key, lifted.data());   // le contenu soulevé emporte son masque
            } else {
                std::memset(lifted.data(), 0, kTileBytes);
            }

            // Texels couvrant l'intersection de la tuile et de la boîte alignée.
            const long tx0 = static_cast<long>(tx) * kTile;
            const long ty0 = static_cast<long>(ty) * kTile;
            const long ax0 = std::max(tx0, bx0);
            const long ay0 = std::max(ty0, by0);
            const long ax1 = std::min(tx0 + kTile, bx1);
            const long ay1 = std::min(ty0 + kTile, by1);
            if (ax1 <= ax0 || ay1 <= ay0) {
                continue;
            }
            const int i0 = static_cast<int>((ax0 - bx0) / f);
            const int j0 = static_cast<int>((ay0 - by0) / f);
            const int tw = static_cast<int>((ax1 - ax0) / f);
            const int th = static_cast<int>((ay1 - ay0) / f);
            const int denom = f * f;
            for (int j = 0; j < th; ++j) {
                for (int i = 0; i < tw; ++i) {
                    const int lx = static_cast<int>(ax0 - tx0) + i * f;
                    const int ly = static_cast<int>(ay0 - ty0) + j * f;
                    std::uint8_t* o = texels.data() + (static_cast<std::size_t>(j) * tw + i) * 4u;
                    for (int c = 0; c < 4; ++c) {
                        unsigned sum = 0;
                        for (int dy = 0; dy < f; ++dy) {
                            for (int dx = 0; dx < f; ++dx) {
                                sum += lifted[(static_cast<std::size_t>(ly + dy) * kTileWidth +
                                               static_cast<std::size_t>(lx + dx)) * 4u + c];
                            }
                        }
                        o[c] = static_cast<std::uint8_t>((sum + static_cast<unsigned>(denom) / 2u) /
                                                         static_cast<unsigned>(denom));
                    }
                }
            }
            backend_->liftedUploadRect(i0, j0, tw, th, texels.data());

            // Calque affiché avec la zone sélectionnée vidée.
            if (hasContent) {
                hollowTile(src.data(), kind, mask);
                backend_->uploadActiveTile(tx, ty, src.data());
            }
        }
    }
    float mf[6] = {static_cast<float>(transform_.m.a), static_cast<float>(transform_.m.b),
                   static_cast<float>(transform_.m.c), static_cast<float>(transform_.m.d),
                   static_cast<float>(transform_.m.tx), static_cast<float>(transform_.m.ty)};
    backend_->liftedSetTransform(mf);
    if (finalMode_) {
        updateFinalTilesForRect(box);
    }
    transform_.previewReady = true;
    return true;
}

void Engine::transformRenderMeshPreview() {
    // Réutilise l'échantillonnage du commit, sur les tuiles d'aperçu du calque actif uniquement.
    std::vector<std::uint32_t> tiles;
    const int rc = executeTransformMesh(transform_.layerId, transform_.mesh, transform_.desc, false, &tiles, true);
    if (rc != ES_OK) return;

    // Les deux listes sont dans l'ordre des tuiles (ligne puis colonne).
    std::vector<std::uint32_t> stale;
    std::set_difference(transform_.meshPreviewTiles.begin(), transform_.meshPreviewTiles.end(),
                        tiles.begin(), tiles.end(), std::back_inserter(stale));
    uploadTilesFromStore(transform_.layerId, stale);
    if (finalMode_) {
        for (const auto packed : stale) {
            updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
        }
    }
    transform_.meshPreviewTiles = std::move(tiles);
    transform_.previewReady = true;
}

void Engine::transformRestoreMeshPreview() {
    uploadTilesFromStore(transform_.layerId, transform_.meshPreviewTiles);
    if (finalMode_) {
        for (const auto packed : transform_.meshPreviewTiles) {
            updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
        }
    }
    transform_.meshPreviewTiles.clear();
}

void Engine::transformTeardownPreview() {
    if (!backendReady()) {
        return;
    }
    backend_->liftedEnd();
}

int Engine::transformBegin() {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (isProjectedLayer(activeLayerId_)) return ES_ERR_UNSUPPORTED;
    const int idx = findLayerIndex(activeLayerId_);
    if (idx < 0 || layers_[static_cast<std::size_t>(idx)].alpha_lock) {
        return ES_ERR_STATE;
    }
    if (isVectorLayer(activeLayerId_)) {
        return ES_ERR_UNSUPPORTED;
    }
    const CanvasRect bounds = esquisse::selectionBounds(selection_, static_cast<int>(cfg_.canvas_w),
                                                        static_cast<int>(cfg_.canvas_h));
    if (bounds.empty()) {
        return ES_ERR_STATE;
    }
    flushAndCollectReadbacks();
    leaveMaskSurface();   // l'aperçu travaille avec les pixels dans la texture active

    SelectionMaskCache cache(selection_);
    transform_ = TransformSession{};
    transform_.active = true;
    transform_.layerId = activeLayerId_;
    transform_.desc = selection_;
    transform_.liftBox = computeLiftBox(activeLayerId_, selection_, cache);
    transform_.m = Affine{};
    transformSetupPreview();
    veilFollowTransform();
    postStrokeDirty_ = unionRect(postStrokeDirty_, transform_.liftBox);
    return ES_OK;
}

int Engine::transformUpdate(const float m[6]) {
    if (!docOpen_ || !transform_.active) {
        return ES_ERR_STATE;
    }
    if (m == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    const Affine next = affineFromFloats(m);
    if (!isUsableAffine(next)) {
        return ES_ERR_ARGUMENT;
    }
    const CanvasRect before = transformPreviewDirty();
    transform_.m = next;
    if (transform_.isMesh) {
        transform_.isMesh = false;
        if (backendReady()) {
            transformRestoreMeshPreview();
            transformSetupPreview();
        }
    } else if (backendReady() && transform_.previewReady) {
        backend_->liftedSetTransform(m);
    }
    veilFollowTransform();
    postStrokeDirty_ = unionRect(postStrokeDirty_, unionRect(before, transformPreviewDirty()));
    return ES_OK;
}

int Engine::transformUpdateMesh(const float xy18[18]) {
    if (!docOpen_ || !transform_.active) {
        return ES_ERR_STATE;
    }
    if (xy18 == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    MeshGrid3x3 next{};
    for (int i = 0; i < 9; ++i) {
        if (!std::isfinite(xy18[i * 2 + 0]) || !std::isfinite(xy18[i * 2 + 1]) ||
            std::abs(xy18[i * 2 + 0]) > kMaxCoord || std::abs(xy18[i * 2 + 1]) > kMaxCoord) {
            return ES_ERR_ARGUMENT;
        }
        next.x[i] = xy18[i * 2 + 0];
        next.y[i] = xy18[i * 2 + 1];
    }
    if (transform_.isMesh && transform_.previewReady &&
        std::equal(std::begin(next.x), std::end(next.x), std::begin(transform_.mesh.x)) &&
        std::equal(std::begin(next.y), std::end(next.y), std::begin(transform_.mesh.y))) {
        return ES_OK;
    }
    const CanvasRect before = transformPreviewDirty();
    if (!transform_.isMesh) transformTeardownPreview();
    transform_.isMesh = true;
    transform_.mesh = next;
    if (backendReady() && !transform_.liftBox.empty()) transformRenderMeshPreview();
    veilFollowTransform();
    postStrokeDirty_ = unionRect(postStrokeDirty_, unionRect(before, transformPreviewDirty()));
    return ES_OK;
}

int Engine::transformCancel() {
    if (!docOpen_ || !transform_.active) {
        return ES_ERR_STATE;
    }
    const CanvasRect dirty = transformPreviewDirty();
    if (transform_.isMesh && backendReady()) {
        transformRestoreMeshPreview();
    } else if (transform_.previewReady && backendReady()) {
        std::vector<std::uint32_t> tiles;
        const TileRange tr = tileRangeOf(transform_.liftBox);
        for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
            for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
                tiles.push_back(packTile(tx, ty));
            }
        }
        uploadTilesFromStore(transform_.layerId, tiles);
        if (finalMode_) {
            updateFinalTilesForRect(transform_.liftBox);
        }
    }
    transformTeardownPreview();
    postStrokeDirty_ = unionRect(postStrokeDirty_, dirty);
    transform_ = TransformSession{};
    veilFollowTransform();
    return ES_OK;
}

int Engine::transformCommit() {
    if (!docOpen_ || !transform_.active) {
        return ES_ERR_STATE;
    }
    noteSourceEdit(transform_.layerId);
    const LayerState* node = findNode(transform_.layerId);
    const bool withMask = node != nullptr && hasMask(*node);
    if ((!transform_.isMesh && transform_.m.isIdentity()) || (transform_.liftBox.empty() && !withMask)) {
        return transformCancel();
    }
    flushAndCollectReadbacks();

    std::uint64_t seq = 0;
    const CanvasRect dirty = transformPreviewDirty();
    std::vector<std::uint32_t> touched;
    int rc = ES_OK;
    if (transform_.isMesh) {
        TransformMeshRecord rec;
        rec.layerId = transform_.layerId;
        for (int i = 0; i < 9; ++i) {
            rec.xy[i * 2 + 0] = transform_.mesh.x[i];
            rec.xy[i * 2 + 1] = transform_.mesh.y[i];
        }
        rec.selection = transform_.desc;
        rec.withMask = withMask;
        const int jrc = appendJournal(RecordType::TRANSFORM_MESH, encodeTransformMesh(rec), &seq);
        if (jrc != ES_OK) return jrc;
        rc = executeTransformMesh(transform_.layerId, transform_.mesh, transform_.desc, false, &touched, false,
                                  withMask);
    } else {
        TransformRecord rec;
        rec.layerId = transform_.layerId;
        rec.m[0] = static_cast<float>(transform_.m.a);
        rec.m[1] = static_cast<float>(transform_.m.b);
        rec.m[2] = static_cast<float>(transform_.m.c);
        rec.m[3] = static_cast<float>(transform_.m.d);
        rec.m[4] = static_cast<float>(transform_.m.tx);
        rec.m[5] = static_cast<float>(transform_.m.ty);
        rec.selection = transform_.desc;
        rec.withMask = withMask;
        const int jrc = appendJournal(RecordType::TRANSFORM, encodeTransform(rec), &seq);
        if (jrc != ES_OK) return jrc;
        rc = executeTransform(transform_.layerId, transform_.m, transform_.desc, false, &touched, withMask);
    }
    // Le magasin fait foi : réenvoyer aussi les tuiles modifiées uniquement par l'aperçu.
    if (backendReady() && transform_.isMesh && !transform_.meshPreviewTiles.empty()) {
        transformRestoreMeshPreview();
    } else if (backendReady()) {
        uploadTilesFromStore(transform_.layerId, touched);
        if (finalMode_) {
            for (const std::uint32_t packed : touched) {
                updateFinalTile(static_cast<int>(packed & 0xFFFFu), static_cast<int>(packed >> 16));
            }
        }
    }
    transformTeardownPreview();
    postStrokeDirty_ = unionRect(postStrokeDirty_, dirty);
    transform_ = TransformSession{};
    veilFollowTransform();
    if (withMask) {
        // Le masque a bougé : découpe du calque actif et composites à reprendre, sur toute la toile.
        syncBackendLayersAndComposites();
        postStrokeDirty_ = CanvasRect{0, 0, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h)};
    }
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return ES_OK;
}


// --- Peindre dans la sélection (partie C) -----------------------------------------------------------------------
// Mémoire : le cache de masques (32 tuiles, 2 Mo) plus, côté GPU, une texture R8 de la taille de la toile allouée à la
// première utilisation (16 Mo pour 4096²) ; côté CPU de référence, les tuiles envoyées (64 Ko chacune).

void Engine::beginSelectionPaint(const SelectionDesc& desc) {
    if (!backendReady() || desc.whole) {
        return;
    }
    strokeSelCache_.reset();
    strokeSelection_ = desc;
    strokeSelCache_ = std::make_unique<SelectionMaskCache>(strokeSelection_);
    strokeSelUploaded_.clear();
    strokeSelActive_ = true;
    backend_->setSelectionActive(true);
}

void Engine::ensureSelectionTiles(const CanvasRect& rect) {
    if (!strokeSelActive_ || !strokeSelCache_ || !backendReady()) {
        return;
    }
    const CanvasRect r = clipToCanvas(rect);
    if (r.empty()) {
        return;
    }
    static const std::vector<std::uint8_t> kFullTile(kSelectionTilePixels, 255);
    const int tx0 = r.x0 / kTile;
    const int ty0 = r.y0 / kTile;
    const int tx1 = (r.x1 - 1) / kTile;
    const int ty1 = (r.y1 - 1) / kTile;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            if (!strokeSelUploaded_.insert(packTile(tx, ty)).second) {
                continue;
            }
            const std::uint8_t* mask = nullptr;
            switch (strokeSelCache_->get(tx, ty, mask)) {
            case SelectionTileKind::Empty:
                backend_->setSelectionTile(tx, ty, nullptr);
                break;
            case SelectionTileKind::Full:
                backend_->setSelectionTile(tx, ty, kFullTile.data());
                break;
            case SelectionTileKind::Partial:
                backend_->setSelectionTile(tx, ty, mask);
                break;
            }
        }
    }
}

void Engine::ensureSelectionTilesForDabs(const Dab* dabs, int n) {
    if (!strokeSelActive_ || dabs == nullptr || n <= 0) {
        return;
    }
    ensureSelectionTiles(computeDabBounds(dabs, n));
}

void Engine::endSelectionPaint() {
    if (!strokeSelActive_) {
        return;
    }
    strokeSelActive_ = false;
    strokeSelUploaded_.clear();
    strokeSelCache_.reset();
    strokeSelection_ = SelectionDesc{};
    if (backendReady()) {
        backend_->setSelectionActive(false);
    }
}

// --- Voile hors sélection --------------------------------------------------------------------------------------
// Le rendu reçoit la couverture réelle de SelectionMask (contour progressif compris), tuile par tuile, dans une texture
// qui lui est propre. Tant que la sélection ne change pas, rien n'est renvoyé ; les tuiles vides ou pleines déjà envoyées
// ne sont pas renvoyées. Mémoire côté moteur : une table d'au plus une entrée par tuile (1 octet) et le cache de masques
// (32 tuiles, 2 Mo) le temps d'une mise à jour. Côté GPU : une texture R8 de la taille de la toile, seulement tant qu'un
// voile est affiché (16 Mo pour 4096²).

int Engine::setSelectionVeil(float alpha) {
    if (!std::isfinite(alpha) || alpha < 0.0f || alpha > 1.0f) {
        return ES_ERR_ARGUMENT;
    }
    const bool wasOn = veilAlpha_ > 0.0f;
    veilAlpha_ = alpha;
    if (backendReady() && veilBackendOn_ && wasOn && alpha > 0.0f) {
        backend_->setSelectionVeil(alpha);   // seule l'opacité change : la couverture envoyée reste valable
        return ES_OK;
    }
    refreshSelectionVeil(true);
    if (transform_.active) {
        veilFollowTransform();
    }
    return ES_OK;
}

void Engine::veilUploadTile(int tx, int ty, SelectionMaskCache& cache) {
    static const std::vector<std::uint8_t> kFullTile(kSelectionTilePixels, 255);
    const std::uint32_t packed = packTile(tx, ty);
    const auto known = veilTileKind_.find(packed);
    const std::uint8_t before = known == veilTileKind_.end() ? 0 : known->second;
    const std::uint8_t* mask = nullptr;
    std::uint8_t now = 0;
    switch (cache.get(tx, ty, mask)) {
    case SelectionTileKind::Empty:
        now = 0;
        break;
    case SelectionTileKind::Full:
        now = 1;
        break;
    case SelectionTileKind::Partial:
        now = 2;
        break;
    }
    if (now != 2 && now == before) {
        return;
    }
    backend_->setVeilTile(tx, ty, now == 0 ? nullptr : (now == 1 ? kFullTile.data() : mask));
    if (now == 0) {
        veilTileKind_.erase(packed);
    } else {
        veilTileKind_[packed] = now;
    }
}

void Engine::refreshSelectionVeil(bool force) {
    if (!backendReady()) {
        return;
    }
    // « Tout sélectionner » : rien n'est hors de la sélection.
    const bool selectsAll = !selection_.whole && selection_.invert && selection_.polys.empty();
    const bool want = docOpen_ && veilAlpha_ > 0.0f && !selection_.whole && !selectsAll;
    if (!want) {
        if (veilBackendOn_) {
            backend_->setVeilTransform(nullptr);
            backend_->setSelectionVeil(0.0f);
        }
        veilBackendOn_ = false;
        veilHasDesc_ = false;
        veilTileKind_.clear();
        veilBox_ = CanvasRect{};
        return;
    }
    if (force && veilBackendOn_) {
        backend_->setSelectionVeil(0.0f);   // texture neuve, entièrement à 0
        veilBackendOn_ = false;
    }
    if (!veilBackendOn_) {
        backend_->setSelectionVeil(veilAlpha_);
        veilBackendOn_ = true;
        veilHasDesc_ = false;
        veilTileKind_.clear();
        veilBox_ = CanvasRect{};
    }
    if (veilHasDesc_ && veilDesc_ == selection_) {
        return;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const CanvasRect bounds = coverageSupport(selection_, cw, ch);
    const CanvasRect region = clipToCanvas(unionRect(bounds, veilBox_));
    SelectionMaskCache cache(selection_);
    const TileRange tr = tileRangeOf(region);
    for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
        for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
            if (tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
                continue;
            }
            veilUploadTile(tx, ty, cache);
        }
    }
    veilBox_ = bounds;
    veilDesc_ = selection_;
    veilHasDesc_ = true;
}

// Déforme la couverture comme le contenu (même grille 3×3, même cadre, même échantillonneur) et l'envoie au rendu.
void Engine::veilWarpMesh() {
    if (!backendReady() || !veilBackendOn_ || !transform_.active || !transform_.isMesh) {
        return;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    const CanvasRect canvas{0, 0, cw, ch};
    const CanvasRect frame = esquisse::selectionBounds(transform_.desc, cw, ch);
    SelectionMaskCache cache(transform_.desc);
    MaskLiftSource source(cache, frame, cw, ch);
    MeshRenderer renderer(transform_.mesh, frame, source);
    if (!renderer.valid()) {
        return;
    }
    backend_->setVeilTransform(nullptr);
    const CanvasRect dst = intersectRect(meshBounds(transform_.mesh), canvas);
    const CanvasRect region = clipToCanvas(unionRect(veilBox_, dst));
    const TileRange tr = tileRangeOf(region);
    std::vector<std::uint8_t> rgba(kTileBytes);
    std::vector<std::uint8_t> cov(kSelectionTilePixels);
    for (int ty = tr.ty0; ty <= tr.ty1; ++ty) {
        for (int tx = tr.tx0; tx <= tr.tx1; ++tx) {
            if (tx >= static_cast<int>(tilesX_) || ty >= static_cast<int>(tilesY_)) {
                continue;
            }
            std::fill(cov.begin(), cov.end(), 0);
            bool any = false;
            const CanvasRect r = intersectRect(intersectRect(CanvasRect{tx * kTile, ty * kTile, (tx + 1) * kTile, (ty + 1) * kTile},
                                                             canvas), dst);
            if (!r.empty()) {
                const int rw = r.x1 - r.x0;
                renderer.render(r, rgba.data());
                for (int y = r.y0; y < r.y1; ++y) {
                    for (int x = r.x0; x < r.x1; ++x) {
                        const std::uint8_t a = rgba[(static_cast<std::size_t>(y - r.y0) * rw +
                                                     static_cast<std::size_t>(x - r.x0)) * 4u + 3u];
                        cov[static_cast<std::size_t>(y - ty * kTile) * kTileWidth +
                            static_cast<std::size_t>(x - tx * kTile)] = a;
                        any = any || a != 0;
                    }
                }
            }
            const std::uint32_t packed = packTile(tx, ty);
            if (!any && veilTileKind_.find(packed) == veilTileKind_.end()) {
                continue;   // déjà vide côté rendu
            }
            backend_->setVeilTile(tx, ty, any ? cov.data() : nullptr);
            if (any) {
                veilTileKind_[packed] = 2;
            } else {
                veilTileKind_.erase(packed);
            }
        }
    }
    veilBox_ = dst;
    veilHasDesc_ = false;   // la couverture envoyée n'est plus celle de la sélection
}

// Appelé quand la transformation change de forme : affine (couverture échantillonnée par le rendu via M⁻¹), maillage
// (couverture recalculée ici) ou fin de transformation (couverture de la sélection).
void Engine::veilFollowTransform() {
    if (!backendReady() || !veilBackendOn_) {
        return;
    }
    if (!transform_.active) {
        backend_->setVeilTransform(nullptr);
        refreshSelectionVeil();
        return;
    }
    if (transform_.isMesh) {
        veilWarpMesh();
        return;
    }
    // Revenir à la couverture d'origine si un maillage l'avait remplacée, puis laisser le rendu suivre la matrice.
    if (!veilHasDesc_) {
        refreshSelectionVeil();
    }
    const float m[6] = {static_cast<float>(transform_.m.a), static_cast<float>(transform_.m.b),
                        static_cast<float>(transform_.m.c), static_cast<float>(transform_.m.d),
                        static_cast<float>(transform_.m.tx), static_cast<float>(transform_.m.ty)};
    backend_->setVeilTransform(transform_.m.isIdentity() ? nullptr : m);
}

} // namespace esquisse
