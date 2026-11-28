#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace esquisse {

inline constexpr int kTileSize = 256;
inline constexpr int kTileBytes = kTileSize * kTileSize * 4;

struct TileCoord {
    int32_t tx = 0;
    int32_t ty = 0;
    bool operator==(const TileCoord&) const = default;
};

struct TileCoordHash {
    std::size_t operator()(const TileCoord& c) const noexcept {
        const uint64_t packed = (static_cast<uint64_t>(static_cast<uint32_t>(c.tx)) << 32) |
                                static_cast<uint64_t>(static_cast<uint32_t>(c.ty));
        return std::hash<uint64_t>{}(packed);
    }
};

struct TileDelta {
    TileCoord coord;
    std::vector<uint8_t> before; // vide si la tuile n'existait pas avant
    std::vector<uint8_t> after;
};

struct UndoStep {
    std::vector<TileDelta> deltas;
};

/**
 * Stockage de toile RGBA8888 par tuiles 256x256 à allocation paresseuse
 * avec pile d'annulation différentielle (Undo/Redo).
 */
class TileStore {
public:
    TileStore(int canvasWidth, int canvasHeight, std::size_t maxUndoSteps = 40);

    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    std::size_t allocatedTileCount() const noexcept { return tiles_.size(); }

    void beginStroke();
    void stampDab(float cx, float cy, float radius, uint32_t rgba, float opacity,
                  float hardness, float grainStrength, bool erase);
    void commitStroke();
    void cancelStroke();

    const std::vector<uint8_t>& paperGrain() const noexcept { return paperGrain_; }

    bool canUndo() const noexcept { return !undoStack_.empty(); }
    bool canRedo() const noexcept { return !redoStack_.empty(); }
    bool undo();
    bool redo();

    const std::unordered_map<TileCoord, std::vector<uint8_t>, TileCoordHash>& tiles() const noexcept {
        return tiles_;
    }

    std::vector<TileCoord> consumeDirtyTiles();

private:
    std::vector<uint8_t>& ensureTile(TileCoord coord);
    void snapshotTileBeforeStroke(TileCoord coord);
    static uint8_t mulDiv255(uint8_t a, uint8_t b) noexcept;

    int width_;
    int height_;
    std::size_t maxUndoSteps_;

    std::unordered_map<TileCoord, std::vector<uint8_t>, TileCoordHash> tiles_;
    std::unordered_map<TileCoord, std::vector<uint8_t>, TileCoordHash> strokeBefore_;
    std::unordered_map<TileCoord, bool, TileCoordHash> dirtyTiles_;
    std::vector<uint8_t> paperGrain_;

    void initPaperGrain();

    std::vector<UndoStep> undoStack_;
    std::vector<UndoStep> redoStack_;
    bool inStroke_ = false;
};

} // namespace esquisse
