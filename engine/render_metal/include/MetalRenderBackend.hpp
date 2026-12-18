#pragma once
// Rendu Metal du moteur Esquisse (iOS / iPadOS), miroir de GlesRenderBackend.
// Implémente esquisse::RenderBackend (engine/src/core/RenderBackend.hpp) ; le rendu CPU de référence
// (engine/src/render_cpu/CpuRenderBackend) fait foi pour les pixels.
//
// En-tête C++ pur (aucun type Objective-C) : les objets Metal passent en void*.
// Toutes les méthodes s'appellent depuis un seul thread.
#include <cstdint>
#include <memory>

#include "core/RenderBackend.hpp"

namespace esquisse {

struct MetalCapabilities {
    int maxTextureSize = 0;
    // Mode final de groupe (évolution 19, §3.3) : pipeline de groupe créée. false : finalTileBeginGrouped et
    // finalGroupPush* renvoient false et le moteur retombe sur un affichage sans isolation.
    bool groupedFinalReady = false;
};

class MetalRenderBackend : public RenderBackend {
public:
    virtual MetalCapabilities capabilities() const = 0;

    // Cible d'affichage : CAMetalLayer* (retenu par le rendu), nullptr pour la détacher. Le rendu règle device,
    // format, espace colorimétrique et nombre de drawables ; la taille de la surface suit layer.drawableSize.
    virtual void setLayer(void* caMetalLayer) = 0;
    // Taille de la surface quand aucune couche n'est attachée (tests, rendu hors écran). Ignorée sinon.
    virtual void setSurfaceSize(int width, int height) = 0;
    // Copie la dernière image composée par present() (width × height × 4 octets, RGBA8). Bloquant : tests seulement.
    virtual bool readSurface(std::uint8_t* rgbaOut) = 0;
    // Mémoire faible : libère les caches reconstructibles (tampons de transit, texture d'écran, tuile de fusion
    // pigmentaire, tampons de relecture inutilisés). Les textures du document sont conservées ; le present() suivant
    // recompose toute la surface.
    virtual void releaseMemory() = 0;

    // Mémoire GPU des tampons réutilisables de composition par tuile.
    virtual int finalGroupBufferBytes() const = 0;
};

// Crée le rendu. mtlDevice : id<MTLDevice>, nullptr = MTLCreateSystemDefaultDevice(). Renvoie nullptr sans GPU.
// Aucune texture n'est allouée avant init().
std::unique_ptr<MetalRenderBackend> createMetalRenderBackend(void* mtlDevice = nullptr);

} // namespace esquisse
