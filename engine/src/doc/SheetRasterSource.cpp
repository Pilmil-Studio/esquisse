#include "doc/SheetRasterSource.hpp"

#include <algorithm>
#include <cstring>

#include "doc/posix_io.hpp"
#include "tiles/CompressedArena.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

bool SheetRasterSource::linkable(const LayerState& layer) {
    return layer.kind == kNodeLayer && !layer.has_text && !layer.has_adjust && !layer.has_vector &&
           !layer.requiresRasterProjection();
}

DocStatus SheetRasterSource::open(const std::string& document, std::uint16_t layerId) {
    pack_.close();
    index_.clear();
    layer_ = 0;
    sequence_ = 0;
    DocState state;
    const auto loaded = loadDocState(document, state);
    if (loaded != DocStatus::Ok) return loaded;

    const auto layer = std::find_if(state.layers.begin(), state.layers.end(), [layerId](const auto& entry) {
        return entry.id == layerId;
    });
    if (layer == state.layers.end() || !linkable(*layer)) {
        return DocStatus::InvalidArgument;
    }
    const auto name = state.pack_filename.empty() ? "tiles.pack" : state.pack_filename;
    if (name != "tiles.pack" && name != "tiles.tmp") return DocStatus::Corrupted;

    const auto first = makeTileKey(layerId, 0, 0);
    const auto next = first + (TileKey{1} << 32);
    index_.insert(state.tile_index.lower_bound(first), state.tile_index.lower_bound(next));
    masked_ = (layer->group_flags & (kNodeFlagHasMask | kNodeFlagMaskEnabled)) ==
              (kNodeFlagHasMask | kNodeFlagMaskEnabled);
    maskDefault_ = layer->mask_default;
    if (masked_) {
        index_.insert(state.tile_index.lower_bound(first | kLayerMask8Plane),
                      state.tile_index.lower_bound(next | kLayerMask8Plane));
        mask_.resize(kMaskTileBytes);
    }
    if (!index_.empty()) {
        const auto opened = pack_.openReadOnly(detail::joinPath(document, name));
        if (opened != DocStatus::Ok) return opened;
    }
    layer_ = layerId;
    sequence_ = state.seq;
    return DocStatus::Ok;
}

bool SheetRasterSource::readBlock(TileKey key, std::uint8_t* output, std::size_t bytes) {
    const auto found = index_.find(key);
    std::uint32_t size = 0;
    return found != index_.end() && pack_.readEntrySize(found->second, size) && size <= bytes &&
           pack_.get(found->second, block_) && CompressedArena::decompressPayload(block_, output, bytes);
}

bool SheetRasterSource::readTile(std::uint16_t tx, std::uint16_t ty, std::uint8_t* output) {
    if (layer_ == 0 || output == nullptr) return false;
    const auto key = makeTileKey(layer_, tx, ty);
    if (index_.count(key) == 0) {
        std::memset(output, 0, kTileBytes);
        return true;
    }
    if (!readBlock(key, output, kTileBytes)) return false;
    if (!masked_) return true;
    const auto maskKey = key | kLayerMask8Plane;
    if (index_.count(maskKey) == 0) {
        std::fill(mask_.begin(), mask_.end(), maskDefault_);
    } else if (!readBlock(maskKey, mask_.data(), kMaskTileBytes)) {
        return false;
    }
    for (std::size_t i = 0; i < mask_.size(); ++i) {
        for (std::size_t channel = 0; channel < 4; ++channel) {
            auto& byte = output[i * 4 + channel];
            byte = static_cast<std::uint8_t>((byte * mask_[i] + 127u) / 255u);
        }
    }
    return true;
}

} // namespace esquisse
