#pragma once

#include "doc/doc_state.hpp"
#include "doc/tile_pack.hpp"

namespace esquisse {

// Vue en lecture seule du dernier point de reprise d'un calque raster.
class SheetRasterSource {
public:
    static bool linkable(const LayerState& layer);
    DocStatus open(const std::string& document, std::uint16_t layerId);
    bool readTile(std::uint16_t tx, std::uint16_t ty, std::uint8_t* output);
    std::uint64_t sequence() const noexcept { return sequence_; }

private:
    bool readBlock(TileKey key, std::uint8_t* output, std::size_t bytes);
    TilePack pack_;
    std::map<TileKey, ColdHandle> index_;
    std::vector<std::uint8_t> block_;
    std::vector<std::uint8_t> mask_;
    std::uint16_t layer_ = 0;
    std::uint8_t maskDefault_ = 255;
    bool masked_ = false;
    std::uint64_t sequence_ = 0;
};

} // namespace esquisse
