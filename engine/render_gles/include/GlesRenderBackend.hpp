#pragma once
// Rendu GLES 3.0 du moteur Esquisse. Référence : docs/architecture.md §6.
// Implémente esquisse::RenderBackend (engine/src/core/RenderBackend.hpp) ; le rendu CPU de référence
// (engine/src/render_cpu/CpuRenderBackend) fait foi pour les pixels (écart toléré : ±1 par canal).
//
// Toutes les méthodes s'appellent avec un contexte GLES 3.0 courant, sur le thread de ce contexte.
// present() dessine dans le framebuffer actuellement lié, avec le viewport courant (glGetIntegerv(GL_VIEWPORT)).
#include <memory>

#include "core/RenderBackend.hpp"

namespace esquisse {

struct GlesCapabilities {
    bool framebufferFetch = false;   // EXT/ARM_shader_framebuffer_fetch
    bool halfFloatRenderable = false;// masque humide en R16F (sinon repli R16UI/R8 documenté)
    int maxTextureSize = 0;
};

class GlesRenderBackend : public RenderBackend {
public:
    // Couleur du fond de feuille (non prémultipliée, 0xAARRGGBB) : #F7F4EE par défaut.
    virtual void setPaperColor(std::uint32_t rgba) = 0;
    // Couleur de l'espace de travail autour de la feuille : #262628 par défaut (specs/design-system.md).
    virtual void setWorkspaceColor(std::uint32_t rgba) = 0;
    virtual GlesCapabilities capabilities() const = 0;
};

// Crée le rendu. Aucune ressource GL n'est allouée avant init().
std::unique_ptr<GlesRenderBackend> createGlesRenderBackend();

} // namespace esquisse
