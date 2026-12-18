#pragma once
// Rendu GLES 3.0 du moteur Esquisse. Référence : docs/architecture.md §6.
// Implémente esquisse::RenderBackend (engine/src/core/RenderBackend.hpp) ; le rendu CPU de référence
// (engine/src/render_cpu/CpuRenderBackend) fait foi pour les pixels (écart toléré : ±1 par canal).
//
// Toutes les méthodes s'appellent avec un contexte GLES 3.0 courant, sur le thread de ce contexte.
// present() dessine dans le framebuffer actuellement lié, avec le viewport courant (glGetIntegerv(GL_VIEWPORT)).
#include <cstdint>
#include <memory>

#include "core/RenderBackend.hpp"

namespace esquisse {

struct GlesCapabilities {
    bool framebufferFetch = false;   // EXT/ARM_shader_framebuffer_fetch
    bool halfFloatRenderable = false;// masque humide en R16F (sinon repli R16UI/R8 documenté)
    int maxTextureSize = 0;
    // Mode final de groupe (évolution 19, §3.3) : programmes de groupe compilés. false : finalTileBeginGrouped et
    // finalGroupPush* renvoient false et le moteur retombe sur un affichage sans isolation (aucune régression).
    bool groupedFinalReady = false;
};

class GlesRenderBackend : public RenderBackend {
public:
    virtual GlesCapabilities capabilities() const = 0;

    // Mémoire GPU des tampons réutilisables de composition par tuile.
    virtual int finalGroupBufferBytes() const = 0;
};

// Crée le rendu. Aucune ressource GL n'est allouée avant init().
std::unique_ptr<GlesRenderBackend> createGlesRenderBackend();

} // namespace esquisse
