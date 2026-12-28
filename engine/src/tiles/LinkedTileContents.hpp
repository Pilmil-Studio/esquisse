#pragma once

#include <map>
#include <memory>
#include <optional>

#include "tiles/ColdStorage.hpp"

namespace esquisse {

// Deux images liées partagent un même LinkedTileContents. Une image détachée
// garde les références existantes et obtient sa propre table à sa première retouche.
class LinkedTileContents {
public:
    std::optional<TileKey> find(TileKey position) const {
        const auto tile = tiles_->find(position);
        if (tile == tiles_->end()) {
            return std::nullopt;
        }
        return tile->second;
    }

    /// Le propriétaire du TileStore conserve les clés physiques référencées.
    /// Une retouche fournit une nouvelle clé physique pour la position modifiée.
    void replace(TileKey position, TileKey storageKey) {
        const auto previous = find(position);
        if (previous == storageKey) {
            return;
        }
        writable().insert_or_assign(position, storageKey);
    }

    void erase(TileKey position) {
        if (tiles_->find(position) != tiles_->end()) {
            writable().erase(position);
        }
    }

private:
    using TileReferences = std::map<TileKey, TileKey>;

    TileReferences& writable() {
        if (!tiles_.unique()) {
            tiles_ = std::make_shared<TileReferences>(*tiles_);
        }
        return *tiles_;
    }

    std::shared_ptr<TileReferences> tiles_ = std::make_shared<TileReferences>();
};

} // namespace esquisse
