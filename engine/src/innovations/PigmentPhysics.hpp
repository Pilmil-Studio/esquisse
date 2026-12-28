#pragma once

#include <cstdint>
#include <vector>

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

/// Piste 12 : Relief d'empâtement 2,5D léger (1 octet/pixel avec élision des tuiles uniformes).
class ImpastoTile {
public:
    static constexpr int kTileSize = 256;

    bool isUniform() const noexcept { return data_.empty(); }
    std::uint8_t uniformValue() const noexcept { return uniform_; }
    std::size_t heapBytes() const noexcept { return data_.size(); }

    std::uint8_t get(int x, int y) const noexcept;
    void set(int x, int y, std::uint8_t height);
    void fill(std::uint8_t height);

private:
    std::uint8_t uniform_ = 0;
    std::vector<std::uint8_t> data_;
};

struct ImpastoLighting {
    static void shadeBuffer(std::uint8_t* rgba, const std::uint8_t* heights, int w, int h,
                            float azimuthRad, float elevationRad, float strength);
};

} // namespace esquisse
