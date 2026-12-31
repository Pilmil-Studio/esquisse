#pragma once

#include <cstddef>
#include <cstdint>

namespace esquisse {

/// Piste 1 : Mélange pigmentaire spectral Kubelka-Munk 4 bandes (pixel_math::spectralMix).
struct SpectralMix {
    static std::uint32_t mixRgba(std::uint32_t rgbaA, std::uint32_t rgbaB, float weight);
};

/// Piste 5 : Papier actif et gomme mie-de-pain physique.
struct ActivePaper {
    static float grainHeight(int x, int y, std::uint32_t seed, float scale = 1.0f);
    static std::uint8_t kneadedErase(std::uint8_t pixelAlpha, float grain, float pressure);
    static float capillaryBleed(float ink, float grain, float fiberBias);
};

/// Piste 10 : Brosses à accumulation sèche et grattage multi-passages.
struct DryAccumulation {
    // Part du dépôt selon le temps passé sur place : 0,35 en passant vite, 1 à partir de 800 ms.
    static float dwellFactor(std::uint32_t dwellMs) noexcept;
    static std::uint8_t applyPass(std::uint8_t currentAlpha, float coverage,
                                  std::uint32_t dwellMs, float grain, bool scratchMode);
};

/// Piste 12 : éclairage 2,5D d'une couche de hauteur (1 octet par pixel). Lumière fixe en haut à gauche.
struct ImpastoLighting {
    static constexpr int kSide = 256;
    static constexpr int kWindow = kSide + 2;   // la tuile et un pixel de bordure

    // k[y * kSide + x] dans [-128, 128] : part de 256 à éclaircir (> 0) ou assombrir (< 0). 0 sur une surface plane.
    static void factors(const std::uint8_t* window, std::int16_t* k);
    // Applique k à des pixels RGBA8 prémultipliés : l'alpha ne change pas, aucune couleur ne le dépasse.
    static void shade(std::uint8_t* rgba, const std::int16_t* k, std::size_t first, std::size_t end);
    // Le même éclairage en voile à composer en mode Normal au-dessus de `rgba` (identique si rgba est opaque).
    static void overlay(const std::uint8_t* rgba, const std::int16_t* k, std::uint8_t* out);
};

} // namespace esquisse
