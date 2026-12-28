// Aperçu en direct de la liquéfaction : le résultat du geste en cours est envoyé au rendu sans toucher au magasin de
// tuiles, au journal ni à l'historique. Seuls les disques des points ajoutés sont recalculés : ailleurs rien ne change.

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/Engine.hpp"
#include "core/LiquifyKernel.hpp"
#include "tiles/TileStore.hpp"

namespace esquisse {
namespace {

// Tuiles d'aperçu gardées en RAM (16 Mio) ; une tuile évincée reste affichée et se recalcule entière au besoin.
constexpr std::size_t kMaxPreviewTiles = 64;
constexpr int kTileSize = static_cast<int>(kTileWidth);

}  // namespace

int Engine::liquifyPreview(int mode, float radiusPx, float strength, const float* xy, const float* pressure,
                           int nPoints) {
    const int rc = checkLiquify(mode, radiusPx, strength, xy, pressure, nPoints);
    if (rc != ES_OK) return rc;
    if (mode == 4 && (!liquifySessionActive_ || liquifyLayerId_ != activeLayerId_)) return ES_OK;
    if (!backendReady()) return ES_ERR_STATE;

    const float R = std::clamp(radiusPx, 4.0f, 512.0f);
    const float S = std::clamp(strength, 0.01f, 1.0f);
    LiquifyPreview& pv = liquifyPreview_;
    if (pv.layerId != activeLayerId_ || pv.mode != mode || pv.radius != R || pv.strength != S || nPoints < pv.done) {
        discardLiquifyPreview();
        pv.layerId = activeLayerId_;
        pv.mode = mode;
        pv.radius = R;
        pv.strength = S;
    }
    if (nPoints == pv.done) return ES_OK;
    flushAndCollectReadbacks();

    liquify::Job job{mode, R, S, xy, pressure, nPoints};
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    struct Rect {
        int x0, y0, x1, y1;
    };
    auto around = [&](float ax, float ay, float bx, float by) {
        return Rect{std::max(0, static_cast<int>(std::floor(ax - R - 2.0f))),
                    std::max(0, static_cast<int>(std::floor(ay - R - 2.0f))),
                    std::min(cw, static_cast<int>(std::ceil(bx + R + 2.0f))),
                    std::min(ch, static_cast<int>(std::ceil(by + R + 2.0f)))};
    };
    float minX = xy[0], maxX = xy[0], minY = xy[1], maxY = xy[1];
    for (int i = 1; i < nPoints; ++i) {
        minX = std::min(minX, xy[2 * i]);
        maxX = std::max(maxX, xy[2 * i]);
        minY = std::min(minY, xy[2 * i + 1]);
        maxY = std::max(maxY, xy[2 * i + 1]);
    }
    const Rect all = around(minX, minY, maxX, maxY);
    const int firstNew = pv.done;
    pv.done = nPoints;
    if (all.x0 >= all.x1 || all.y0 >= all.y1) return ES_OK;
    const liquify::Window win{cw, ch, all.x0 / kTileSize, all.y0 / kTileSize, (all.x1 - 1) / kTileSize,
                              (all.y1 - 1) / kTileSize};

    // Disques ajoutés : les pixels hors de leur rayon gardent la valeur déjà affichée.
    std::vector<Rect> fresh;
    std::unordered_set<std::uint32_t> touched;
    for (int i = firstNew; i < nPoints; ++i) {
        const Rect r = around(xy[2 * i], xy[2 * i + 1], xy[2 * i], xy[2 * i + 1]);
        if (r.x0 >= r.x1 || r.y0 >= r.y1) continue;
        fresh.push_back(r);
        for (int ty = r.y0 / kTileSize; ty <= (r.y1 - 1) / kTileSize; ++ty) {
            for (int tx = r.x0 / kTileSize; tx <= (r.x1 - 1) / kTileSize; ++tx) {
                touched.insert((static_cast<std::uint32_t>(ty) << 16) | static_cast<std::uint32_t>(tx));
            }
        }
    }

    const std::uint16_t lid = static_cast<std::uint16_t>(activeLayerId_);
    auto keyOf = [lid](int tx, int ty) {
        return makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
    };
    // Lecture paresseuse : un tampon vide = tuile vide.
    std::unordered_map<TileKey, std::vector<std::uint8_t>> sources;
    auto source = [&](int tx, int ty) -> const std::uint8_t* {
        const TileKey k = keyOf(tx, ty);
        auto [it, added] = sources.try_emplace(k);
        if (added) {
            if (mode == 4) {
                const auto ref = liquifyRefTiles_.find(k);
                bool isEmpty = false;
                if (ref != liquifyRefTiles_.end() &&
                    (!decodeSnapshotToPixels(ref->second, it->second, isEmpty) || isEmpty)) {
                    it->second.clear();
                }
            } else if (tileStore_->state(k) != TileState::Empty) {
                it->second.resize(kTileBytes);
                tileStore_->read(k, it->second.data());
            }
        }
        return it->second.empty() ? nullptr : it->second.data();
    };

    SelectionMaskCache selCache(selection_);
    std::vector<std::uint8_t> current(kTileBytes);
    std::vector<std::uint8_t> todo(static_cast<std::size_t>(kTileSize) * kTileSize);
    for (const std::uint32_t packed : touched) {
        const int tx = static_cast<int>(packed & 0xFFFFu);
        const int ty = static_cast<int>(packed >> 16);
        const std::uint8_t* selMask = nullptr;
        const SelectionTileKind sk = selCache.get(tx, ty, selMask);
        if (sk == SelectionTileKind::Empty) continue;
        const TileKey key = keyOf(tx, ty);
        if (tileStore_->state(key) == TileState::Empty) {
            std::fill(current.begin(), current.end(), std::uint8_t{0});
        } else {
            tileStore_->read(key, current.data());
        }
        auto [it, added] = pv.tiles.try_emplace(key);
        LiquifyPreview::Tile& tile = it->second;
        if (added) tile.pixels = current;
        tile.used = ++pv.clock;

        const int ox = tx * kTileSize;
        const int oy = ty * kTileSize;
        std::fill(todo.begin(), todo.end(), added ? std::uint8_t{1} : std::uint8_t{0});
        if (!added) {
            for (const Rect& r : fresh) {
                const int x1 = std::min(ox + kTileSize, r.x1) - ox;
                const int y1 = std::min(oy + kTileSize, r.y1) - oy;
                for (int ly = std::max(oy, r.y0) - oy; ly < y1; ++ly) {
                    for (int lx = std::max(ox, r.x0) - ox; lx < x1; ++lx) {
                        todo[static_cast<std::size_t>(ly) * kTileSize + lx] = 1;
                    }
                }
            }
        }
        const std::uint8_t* ref = mode == 4 ? source(tx, ty) : nullptr;
        static constexpr std::uint8_t kClear[4] = {0, 0, 0, 0};
        const int x1 = std::min(ox + kTileSize, all.x1) - ox;
        const int y1 = std::min(oy + kTileSize, all.y1) - oy;
        for (int ly = std::max(oy, all.y0) - oy; ly < y1; ++ly) {
            for (int lx = std::max(ox, all.x0) - ox; lx < x1; ++lx) {
                const std::size_t i = static_cast<std::size_t>(ly) * kTileSize + lx;
                if (todo[i] == 0) continue;
                const std::uint8_t sm = sk == SelectionTileKind::Full ? std::uint8_t{255} : selMask[i];
                if (sm == 0) continue;
                liquify::pixel(job, win, ox + lx, oy + ly, current.data() + i * 4u,
                               ref != nullptr ? ref + i * 4u : kClear, sm, source, tile.pixels.data() + i * 4u);
            }
        }
        pv.shown.insert(packed);
        backend_->uploadActiveTile(tx, ty, tile.pixels.data());
        if (finalMode_) updateFinalTile(tx, ty);
    }
    while (pv.tiles.size() > kMaxPreviewTiles) {
        pv.tiles.erase(std::min_element(pv.tiles.begin(), pv.tiles.end(), [](const auto& a, const auto& b) {
            return a.second.used < b.second.used;
        }));
    }
    return ES_OK;
}

int Engine::liquifyPreviewCancel() {
    discardLiquifyPreview();
    return ES_OK;
}

void Engine::discardLiquifyPreview() noexcept {
    LiquifyPreview& pv = liquifyPreview_;
    if (!pv.shown.empty() && tileStore_ && backendReady() && pv.layerId == activeLayerId_) {
        std::vector<std::uint8_t> pixels(kTileBytes);
        for (const std::uint32_t packed : pv.shown) {
            const int tx = static_cast<int>(packed & 0xFFFFu);
            const int ty = static_cast<int>(packed >> 16);
            const TileKey key = makeTileKey(static_cast<std::uint16_t>(pv.layerId), static_cast<std::uint16_t>(tx),
                                            static_cast<std::uint16_t>(ty));
            const bool empty = tileStore_->state(key) == TileState::Empty;
            if (!empty) tileStore_->read(key, pixels.data());
            backend_->uploadActiveTile(tx, ty, empty ? nullptr : pixels.data());
            if (finalMode_) updateFinalTile(tx, ty);
        }
    }
    pv = LiquifyPreview{};
}

}  // namespace esquisse
