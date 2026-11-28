#pragma once

#include "doc/doc_state.hpp"
#include "doc/doc_types.hpp"

#include <cstdint>
#include <string>

namespace esquisse {

/// Statistiques d'occupation du fichier pack courant pour décider du compactage (§7.5).
struct CompactionStats {
    std::uint64_t total_file_bytes = 0;
    std::uint64_t live_bytes = 0;
    std::uint64_t obsolete_bytes = 0;
    /// Vrai si plus de la moitié du fichier pack courant est obsolète.
    bool should_compact = false;
};

/// Évalue la proportion d'entrées obsolètes dans le fichier pack pointé par `state`.
DocStatus analyzeTilePack(
    const std::string& doc_dir,
    const DocState& state,
    CompactionStats& out);

/// Compacte le fichier pack (§7.5) :
/// 1. Copie uniquement les tuiles référencées par `state.tile_index` dans un nouveau fichier.
/// 2. Force `fsync` du nouveau fichier.
/// 3. Bascule via un checkpoint (`state.bin`) pointant vers le nouveau fichier.
/// 4. Supprime l'ancien fichier pack uniquement après la bascule réussie.
DocStatus compactTilePack(
    const std::string& doc_dir,
    DocState& state,
    const CheckpointFaultHook& fault_hook = {});

} // namespace esquisse
