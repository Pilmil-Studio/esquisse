#pragma once

#include "doc/async_tile_pack.hpp"
#include "doc/doc_state.hpp"
#include "doc/doc_types.hpp"
#include "doc/journal.hpp"
#include "tiles/ColdStorage.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace esquisse {

/// Tuile modifiée à ajouter au fichier pack lors d'un checkpoint.
struct DirtyTile {
    TileKey key = 0;
    std::vector<std::uint8_t> block;
};

/// Enchaîne les étapes 2 et 3 du checkpoint (§7.3) :
/// ajout des tuiles modifiées dans `tiles.pack` + `fsync`, puis écriture atomique de `state.bin`.
/// L'étape 1 (vider la relecture GPU) est à la charge de l'appelant.
class Checkpointer {
public:
    /// Exécute un checkpoint. `fault_hook` (optionnel) est appelé entre chaque étape
    /// et peut lever une exception pour simuler un arrêt brutal.
    static DocStatus run(
        const std::string& doc_dir,
        const DocState& base_state,
        std::uint64_t new_seq,
        const std::vector<DirtyTile>& dirty_tiles,
        DocState& committed_state,
        const CheckpointFaultHook& fault_hook = {});

    /// Variante qui écrit dans le pack déjà ouvert (asynchrone) du moteur : pas de second écrivain
    /// sur le fichier. `pack.flush()` attend les écritures en file et fait le `fsync` avant `state.bin`.
    static DocStatus run(
        AsyncTilePack& pack,
        const std::string& doc_dir,
        const DocState& base_state,
        std::uint64_t new_seq,
        const std::vector<DirtyTile>& dirty_tiles,
        DocState& committed_state,
        const CheckpointFaultHook& fault_hook = {});
};

/// Résultat d'ouverture / récupération d'un document (§7.4).
struct OpenDocumentResult {
    DocStatus status = DocStatus::Ok;
    DocState state;
    /// Enregistrements du journal dont `seq > state.seq`, prêts à être rejoués.
    std::vector<JournalRecord> pending_journal;
    std::uint64_t journal_valid_end_offset = 0;
    bool journal_stopped_on_corruption = false;
};

/// Charge `state.bin` puis lit les enregistrements de `journal.bin` postérieurs à `state.seq`.
OpenDocumentResult openDocument(const std::string& doc_dir);

} // namespace esquisse
