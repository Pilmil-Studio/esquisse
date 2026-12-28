#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace esquisse {

struct RasterizedText {
    std::int32_t x0 = 0;
    std::int32_t y0 = 0;
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    std::vector<std::uint8_t> alpha;
};

/// Rastérise une chaîne UTF-8 avec stb_truetype dans une boîte englobante coupée à la toile.
bool rasterizeUtf8Text(
    const std::uint8_t* fontTtf, std::size_t fontSize,
    const char* utf8Text,
    float x, float y, float fontPx,
    int align,
    float angleDeg,
    int canvasW, int canvasH,
    RasterizedText& out,
    float letterSpacingPx = 0.0f);

}  // namespace esquisse
