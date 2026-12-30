#pragma once

#include <cstdint>

#include <functional>

namespace esquisse {

/// Réglages d'un calque ou d'un groupe qu'une étape d'historique restaure (LAYER_OP SetProps).
struct LayerSettings {
    float opacity = 1.0f;
    std::int32_t blendMode = 0;
    bool visible = true;
    bool alphaLock = false;
    bool clip = false;

    std::uint8_t flags() const noexcept {
        return static_cast<std::uint8_t>((visible ? 1u : 0u) | (alphaLock ? 2u : 0u) | (clip ? 4u : 0u));
    }
    void setFlags(std::uint8_t f) noexcept {
        visible = (f & 1u) != 0u;
        alphaLock = (f & 2u) != 0u;
        clip = (f & 4u) != 0u;
    }
    bool operator==(const LayerSettings& o) const noexcept {
        return opacity == o.opacity && blendMode == o.blendMode && flags() == o.flags();
    }
    bool operator!=(const LayerSettings& o) const noexcept { return !(*this == o); }
};

/// Étape d'historique « réglages d'un calque » : valeurs d'avant et d'après.
struct LayerPropsStep {
    std::uint32_t layerId = 0;
    LayerSettings before;
    LayerSettings after;
    bool operator==(const LayerPropsStep& o) const noexcept {
        return layerId == o.layerId && before == o.before && after == o.after;
    }
};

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
