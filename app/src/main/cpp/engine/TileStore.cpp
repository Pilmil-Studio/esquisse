#include "engine/TileStore.hpp"

#include <algorithm>
#include <cmath>

namespace esquisse {

namespace {

inline uint32_t hash2D(int x, int y) noexcept {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

float tileableNoise(int x, int y, int period) noexcept {
    const int gx = (x / 2) % (period / 2);
    const int gy = (y / 2) % (period / 2);
    const int gx1 = (gx + 1) % (period / 2);
    const int gy1 = (gy + 1) % (period / 2);
    const float fx = static_cast<float>(x % 2) * 0.5f;
    const float fy = static_cast<float>(y % 2) * 0.5f;

    const auto val = [](int ix, int iy) -> float {
        return static_cast<float>(hash2D(ix, iy) & 0xFFu) / 255.0f;
    };
    const float v00 = val(gx, gy);
    const float v10 = val(gx1, gy);
    const float v01 = val(gx, gy1);
    const float v11 = val(gx1, gy1);
    const float nx0 = v00 + (v10 - v00) * fx;
    const float nx1 = v01 + (v11 - v01) * fx;
    return nx0 + (nx1 - nx0) * fy;
}

} // namespace

TileStore::TileStore(int canvasWidth, int canvasHeight, std::size_t maxUndoSteps)
    : width_(canvasWidth), height_(canvasHeight), maxUndoSteps_(maxUndoSteps) {
    initPaperGrain();
}

void TileStore::initPaperGrain() {
    paperGrain_.resize(kTileSize * kTileSize);
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            const float coarse = tileableNoise(x, y, kTileSize);
            const float fine = static_cast<float>(hash2D(x, y) & 0xFFu) / 255.0f;
            const float h = std::clamp(0.65f * coarse + 0.35f * fine, 0.0f, 1.0f);
            paperGrain_[static_cast<std::size_t>(y * kTileSize + x)] =
                static_cast<uint8_t>(h * 255.0f + 0.5f);
        }
    }
}

void TileStore::beginStroke() {
    strokeBefore_.clear();
    inStroke_ = true;
}

void TileStore::snapshotTileBeforeStroke(TileCoord coord) {
    if (!inStroke_ || strokeBefore_.contains(coord)) {
        return;
    }
    auto it = tiles_.find(coord);
    if (it != tiles_.end()) {
        strokeBefore_.emplace(coord, it->second);
    } else {
        strokeBefore_.emplace(coord, std::vector<uint8_t>{});
    }
}

std::vector<uint8_t>& TileStore::ensureTile(TileCoord coord) {
    auto [it, inserted] = tiles_.try_emplace(coord);
    if (inserted) {
        it->second.assign(kTileBytes, 0);
    }
    return it->second;
}

uint8_t TileStore::mulDiv255(uint8_t a, uint8_t b) noexcept {
    const uint32_t p = static_cast<uint32_t>(a) * static_cast<uint32_t>(b) + 128u;
    return static_cast<uint8_t>((p + (p >> 8)) >> 8);
}

void TileStore::stampDab(
    float cx, float cy, float radius, uint32_t rgba, float opacity,
    float hardness, float grainStrength, bool erase
) {
    if (radius <= 0.1f || opacity <= 0.0f) {
        return;
    }

    const int minX = std::max(0, static_cast<int>(std::floor(cx - radius - 1.0f)));
    const int minY = std::max(0, static_cast<int>(std::floor(cy - radius - 1.0f)));
    const int maxX = std::min(width_ - 1, static_cast<int>(std::ceil(cx + radius + 1.0f)));
    const int maxY = std::min(height_ - 1, static_cast<int>(std::ceil(cy + radius + 1.0f)));

    if (minX > maxX || minY > maxY) {
        return;
    }

    const uint8_t srcR = static_cast<uint8_t>((rgba >> 16) & 0xFFu);
    const uint8_t srcG = static_cast<uint8_t>((rgba >> 8) & 0xFFu);
    const uint8_t srcB = static_cast<uint8_t>(rgba & 0xFFu);
    const float clampedOpacity = std::clamp(opacity, 0.0f, 1.0f);
    const float clampedHardness = std::clamp(hardness, 0.05f, 0.98f);
    const float clampedGrain = std::clamp(grainStrength, 0.0f, 1.0f);

    const int minTx = minX / kTileSize;
    const int maxTx = maxX / kTileSize;
    const int minTy = minY / kTileSize;
    const int maxTy = maxY / kTileSize;

    const float innerR = radius * clampedHardness;
    const float edgeSpan = std::max(0.75f, radius - innerR);

    for (int ty = minTy; ty <= maxTy; ++ty) {
        for (int tx = minTx; tx <= maxTx; ++tx) {
            const TileCoord coord{tx, ty};
            snapshotTileBeforeStroke(coord);
            auto& buf = ensureTile(coord);
            dirtyTiles_[coord] = true;

            const int xStart = std::max(minX, tx * kTileSize);
            const int xEnd = std::min(maxX, (tx + 1) * kTileSize - 1);
            const int yStart = std::max(minY, ty * kTileSize);
            const int yEnd = std::min(maxY, (ty + 1) * kTileSize - 1);

            for (int y = yStart; y <= yEnd; ++y) {
                const float dy = static_cast<float>(y) + 0.5f - cy;
                const int localY = y - ty * kTileSize;
                const std::size_t grainRow = static_cast<std::size_t>(localY * kTileSize);

                for (int x = xStart; x <= xEnd; ++x) {
                    const float dx = static_cast<float>(x) + 0.5f - cx;
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    if (dist >= radius) {
                        continue;
                    }

                    float coverage = 1.0f;
                    if (dist > innerR) {
                        const float t = std::clamp((dist - innerR) / edgeSpan, 0.0f, 1.0f);
                        // Smoothstep pour des bords doux sans baver
                        coverage = 1.0f - (t * t * (3.0f - 2.0f * t));
                    }

                    // Interaction avec la heightmap du papier (les sommets accrochent d'abord)
                    if (clampedGrain > 0.01f && !erase) {
                        const int localX = x - tx * kTileSize;
                        const float paperH = static_cast<float>(paperGrain_[grainRow + static_cast<std::size_t>(localX)]) / 255.0f;
                        // Plus on appuie (clampedOpacity), plus les creux se remplissent
                        const float tooth = std::clamp((paperH - (1.0f - clampedOpacity) * 0.45f) * 1.45f, 0.05f, 1.0f);
                        coverage *= (1.0f - clampedGrain) + clampedGrain * tooth;
                    }

                    const float alphaF = std::clamp(coverage * clampedOpacity, 0.0f, 1.0f);
                    const uint8_t a = static_cast<uint8_t>(alphaF * 255.0f + 0.5f);
                    if (a == 0) {
                        continue;
                    }

                    const int localX = x - tx * kTileSize;
                    const std::size_t idx = static_cast<std::size_t>((localY * kTileSize + localX) * 4);

                    if (erase) {
                        const uint8_t invA = static_cast<uint8_t>(255 - a);
                        buf[idx + 0] = mulDiv255(buf[idx + 0], invA);
                        buf[idx + 1] = mulDiv255(buf[idx + 1], invA);
                        buf[idx + 2] = mulDiv255(buf[idx + 2], invA);
                        buf[idx + 3] = mulDiv255(buf[idx + 3], invA);
                    } else {
                        const uint8_t invA = static_cast<uint8_t>(255 - a);
                        const uint8_t pmR = mulDiv255(srcR, a);
                        const uint8_t pmG = mulDiv255(srcG, a);
                        const uint8_t pmB = mulDiv255(srcB, a);
                        buf[idx + 0] = static_cast<uint8_t>(std::min(255, pmR + mulDiv255(buf[idx + 0], invA)));
                        buf[idx + 1] = static_cast<uint8_t>(std::min(255, pmG + mulDiv255(buf[idx + 1], invA)));
                        buf[idx + 2] = static_cast<uint8_t>(std::min(255, pmB + mulDiv255(buf[idx + 2], invA)));
                        buf[idx + 3] = static_cast<uint8_t>(std::min(255, a + mulDiv255(buf[idx + 3], invA)));
                    }
                }
            }
        }
    }
}

void TileStore::commitStroke() {
    if (!inStroke_) {
        return;
    }
    inStroke_ = false;
    if (strokeBefore_.empty()) {
        return;
    }

    UndoStep step;
    step.deltas.reserve(strokeBefore_.size());
    for (auto& [coord, beforeBuf] : strokeBefore_) {
        TileDelta delta;
        delta.coord = coord;
        delta.before = std::move(beforeBuf);
        auto it = tiles_.find(coord);
        if (it != tiles_.end()) {
            delta.after = it->second;
        }
        step.deltas.push_back(std::move(delta));
    }
    strokeBefore_.clear();

    undoStack_.push_back(std::move(step));
    if (undoStack_.size() > maxUndoSteps_) {
        undoStack_.erase(undoStack_.begin());
    }
    redoStack_.clear();
}

void TileStore::cancelStroke() {
    if (!inStroke_) {
        return;
    }
    inStroke_ = false;
    for (auto& [coord, beforeBuf] : strokeBefore_) {
        if (beforeBuf.empty()) {
            tiles_.erase(coord);
        } else {
            tiles_[coord] = std::move(beforeBuf);
        }
        dirtyTiles_[coord] = true;
    }
    strokeBefore_.clear();
}

bool TileStore::undo() {
    if (undoStack_.empty()) {
        return false;
    }
    UndoStep step = std::move(undoStack_.back());
    undoStack_.pop_back();

    for (const auto& delta : step.deltas) {
        if (delta.before.empty()) {
            tiles_.erase(delta.coord);
        } else {
            tiles_[delta.coord] = delta.before;
        }
        dirtyTiles_[delta.coord] = true;
    }
    redoStack_.push_back(std::move(step));
    return true;
}

bool TileStore::redo() {
    if (redoStack_.empty()) {
        return false;
    }
    UndoStep step = std::move(redoStack_.back());
    redoStack_.pop_back();

    for (const auto& delta : step.deltas) {
        if (delta.after.empty()) {
            tiles_.erase(delta.coord);
        } else {
            tiles_[delta.coord] = delta.after;
        }
        dirtyTiles_[delta.coord] = true;
    }
    undoStack_.push_back(std::move(step));
    return true;
}

std::vector<TileCoord> TileStore::consumeDirtyTiles() {
    std::vector<TileCoord> out;
    out.reserve(dirtyTiles_.size());
    for (const auto& [coord, _] : dirtyTiles_) {
        out.push_back(coord);
    }
    dirtyTiles_.clear();
    return out;
}

} // namespace esquisse
