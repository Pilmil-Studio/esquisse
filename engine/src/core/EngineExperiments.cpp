// Expérimentations A/B derrière la variante « mesure » (diag.txt). Sans es_set_experiments, rien ici ne s'active.

#include "core/Engine.hpp"

#include "esquisse_engine.h"

namespace esquisse {

int Engine::setExperiments(std::uint32_t flags) {
    experiments_ = flags;
    if (backend_ != nullptr) {
        backend_->setTipMipmaps((flags & ES_EXPERIMENT_TIP_MIPMAPS) != 0u);
    }
    return ES_OK;
}

// Une tuile à la fois jusqu'à l'échéance, au moins une par appel. Sans perte : read() rend les mêmes octets.
bool Engine::compressInactiveLayers(std::chrono::steady_clock::time_point deadline) {
    if ((experiments_ & ES_EXPERIMENT_LZ4_INACTIVE) == 0u || !tileStore_ || strokeActive_ || transform_.active ||
        !deferredReplay_.empty()) {
        return false;
    }
    const auto active = static_cast<std::uint16_t>(activeLayerId_);
    while (tileStore_->compressInactive(active, 1u) != 0u) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return true;
        }
    }
    return false;
}

// Aperçu allégé pendant le geste : seul l'affichage change, jamais les tuiles du document.
void Engine::presentFront(const float view[9], CanvasRect dirty, const Dab* screenOnly, int count) {
    const bool light = (experiments_ & ES_EXPERIMENT_LOD_GESTURE) != 0u && strokeActive_ &&
                       presentOptions_.paperGrain > 0.0f;
    if (light) {
        PresentOptions options = presentOptions_;
        options.paperGrain = 0.0f;
        backend_->setPresentOptions(options);
        lodDirty_ = unionRect(lodDirty_, dirty);
    }
    backend_->present(view, dirty, screenOnly, count);
    if (light) {
        backend_->setPresentOptions(presentOptions_);
    }
}

} // namespace esquisse
