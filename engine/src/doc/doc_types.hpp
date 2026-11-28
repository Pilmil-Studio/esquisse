#pragma once

#include <functional>

namespace esquisse {

/// Codes de retour des opérations de persistance du document.
enum class DocStatus : int {
    Ok = 0,
    MemoryError = -1,
    IoError = -2,
    Corrupted = -3,
    InvalidArgument = -4,
    NotFound = -5,
    UnsupportedVersion = -6
};

/// Étapes observables d'un checkpoint (§7.3) pour l'injection de panne en test.
enum class CheckpointStep {
    BeforePackAppend,
    AfterPackAppend,
    AfterPackFsync,
    BeforeStateTmpWrite,
    AfterStateTmpWrite,
    AfterStateTmpFsync,
    AfterStateRename,
    AfterDirFsync
};

/// Rappel appelé entre chaque étape du checkpoint (peut lever une exception en test).
using CheckpointFaultHook = std::function<void(CheckpointStep)>;

} // namespace esquisse
