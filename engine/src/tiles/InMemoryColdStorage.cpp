#include "tiles/InMemoryColdStorage.hpp"

namespace esquisse {

ColdHandle InMemoryColdStorage::put(TileKey key, const std::vector<std::uint8_t>& block) {
    const ColdHandle handle = nextHandle_++;
    auto prev = latestByKey_.find(key);
    if (prev != latestByKey_.end()) {
        auto old = blocks_.find(prev->second);
        if (old != blocks_.end()) {
            totalBytes_ -= old->second.size();
            blocks_.erase(old);
        }
        prev->second = handle;
    } else {
        latestByKey_.emplace(key, handle);
    }
    totalBytes_ += block.size();
    blocks_.emplace(handle, block);
    return handle;
}

bool InMemoryColdStorage::get(ColdHandle handle, std::vector<std::uint8_t>& out) {
    const auto it = blocks_.find(handle);
    if (it == blocks_.end()) {
        return false;
    }
    out = it->second;
    return true;
}

} // namespace esquisse
