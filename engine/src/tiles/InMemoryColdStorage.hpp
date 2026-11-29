#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "tiles/ColdStorage.hpp"

namespace esquisse {

// Implémentation en mémoire de ColdStorage pour les tests hôtes.
// Un nouveau bloc pour une clé remplace l'ancien : dans le TileStore, l'ancien handle n'est plus référencé
// une fois la tuile réécrite. Sans cela, un test de charge gardait chaque version et montait à plus de 1 Go
// (assez pour faire redémarrer le système d'une tablette de 2 Go).
class InMemoryColdStorage final : public ColdStorage {
public:
    InMemoryColdStorage() = default;

    ColdHandle put(TileKey key, const std::vector<std::uint8_t>& block) override;
    bool get(ColdHandle handle, std::vector<std::uint8_t>& out) override;

    std::size_t entryCount() const noexcept { return blocks_.size(); }
    std::size_t totalStoredBytes() const noexcept { return totalBytes_; }

private:
    ColdHandle nextHandle_ = 1;
    std::size_t totalBytes_ = 0;
    std::unordered_map<ColdHandle, std::vector<std::uint8_t>> blocks_;
    std::unordered_map<TileKey, ColdHandle> latestByKey_;
};

} // namespace esquisse
