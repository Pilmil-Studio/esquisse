#include "core/TextRasterizer.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace esquisse {
namespace {

std::vector<std::uint32_t> decodeUtf8(const char* s) {
    std::vector<std::uint32_t> out;
    if (!s) return out;
    const auto* p = reinterpret_cast<const std::uint8_t*>(s);
    while (*p) {
        const std::uint8_t c = *p++;
        if (c < 0x80u) {
            out.push_back(c);
        } else if ((c & 0xE0u) == 0xC0u && p[0]) {
            out.push_back(((c & 0x1Fu) << 6u) | (p[0] & 0x3Fu));
            ++p;
        } else if ((c & 0xF0u) == 0xE0u && p[0] && p[1]) {
            out.push_back(((c & 0x0Fu) << 12u) | ((p[0] & 0x3Fu) << 6u) | (p[1] & 0x3Fu));
            p += 2;
        } else if ((c & 0xF8u) == 0xF0u && p[0] && p[1] && p[2]) {
            out.push_back(((c & 0x07u) << 18u) | ((p[0] & 0x3Fu) << 12u) |
                          ((p[1] & 0x3Fu) << 6u) | (p[2] & 0x3Fu));
            p += 3;
        } else {
            out.push_back('?');
        }
    }
    return out;
}

}  // namespace

bool rasterizeUtf8Text(
    const std::uint8_t* fontTtf, std::size_t fontSize,
    const char* utf8Text,
    float x, float y, float fontPx,
    int align,
    float angleDeg,
    int canvasW, int canvasH,
    RasterizedText& out,
    float letterSpacingPx) {
    out = RasterizedText{};
    if (!fontTtf || fontSize < 12 || !utf8Text || fontPx <= 0.5f || canvasW <= 0 || canvasH <= 0) {
        return false;
    }
    const int offset = stbtt_GetFontOffsetForIndex(fontTtf, 0);
    if (offset < 0) return false;
    stbtt_fontinfo font{};
    if (!stbtt_InitFont(&font, fontTtf, offset)) return false;

    const float scale = stbtt_ScaleForPixelHeight(&font, fontPx);
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &lineGap);
    const float lineAdvance = static_cast<float>(ascent - descent + lineGap) * scale;
    const float baseline0 = static_cast<float>(ascent) * scale;

    const std::vector<std::uint32_t> cps = decodeUtf8(utf8Text);
    std::vector<std::vector<std::uint32_t>> lines(1);
    for (std::uint32_t cp : cps) {
        if (cp == '\r') continue;
        if (cp == '\n') {
            lines.emplace_back();
        } else {
            lines.back().push_back(cp);
        }
    }

    struct GlyphDraw {
        int glyphIdx;
        float gx;
        float gy;
        int ix0, iy0, ix1, iy1;
        float shiftX, shiftY;
    };
    std::vector<GlyphDraw> glyphs;
    int minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;

    for (std::size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        float lineW = 0.0f;
        for (std::size_t i = 0; i < line.size(); ++i) {
            const int g = stbtt_FindGlyphIndex(&font, static_cast<int>(line[i]));
            int adv = 0, lsb = 0;
            stbtt_GetGlyphHMetrics(&font, g, &adv, &lsb);
            lineW += static_cast<float>(adv) * scale;
            if (i + 1 < line.size()) {
                const int gNext = stbtt_FindGlyphIndex(&font, static_cast<int>(line[i + 1]));
                lineW += static_cast<float>(stbtt_GetGlyphKernAdvance(&font, g, gNext)) * scale + letterSpacingPx;
            }
        }
        float penX = 0.0f;
        if (align == 1) penX = -lineW * 0.5f;
        else if (align == 2) penX = -lineW;
        const float penY = baseline0 + static_cast<float>(li) * lineAdvance;

        for (std::size_t i = 0; i < line.size(); ++i) {
            const int g = stbtt_FindGlyphIndex(&font, static_cast<int>(line[i]));
            const float fx = penX - std::floor(penX);
            const float fy = penY - std::floor(penY);
            int ix0 = 0, iy0 = 0, ix1 = 0, iy1 = 0;
            stbtt_GetGlyphBitmapBoxSubpixel(&font, g, scale, scale, fx, fy, &ix0, &iy0, &ix1, &iy1);
            const int px = static_cast<int>(std::floor(penX));
            const int py = static_cast<int>(std::floor(penY));
            if (ix1 > ix0 && iy1 > iy0) {
                minX = std::min(minX, px + ix0);
                minY = std::min(minY, py + iy0);
                maxX = std::max(maxX, px + ix1);
                maxY = std::max(maxY, py + iy1);
                glyphs.push_back({g, static_cast<float>(px), static_cast<float>(py), ix0, iy0, ix1, iy1, fx, fy});
            }
            int adv = 0, lsb = 0;
            stbtt_GetGlyphHMetrics(&font, g, &adv, &lsb);
            penX += static_cast<float>(adv) * scale;
            if (i + 1 < line.size()) {
                const int gNext = stbtt_FindGlyphIndex(&font, static_cast<int>(line[i + 1]));
                penX += static_cast<float>(stbtt_GetGlyphKernAdvance(&font, g, gNext)) * scale + letterSpacingPx;
            }
        }
    }

    if (glyphs.empty() || maxX <= minX || maxY <= minY) {
        return true;  // Texte vide ou uniquement des espaces : succès no-op.
    }

    const int localW = std::min(4096, maxX - minX);
    const int localH = std::min(4096, maxY - minY);
    std::vector<std::uint8_t> localBuf(static_cast<std::size_t>(localW) * static_cast<std::size_t>(localH), 0u);
    std::vector<std::uint8_t> scratch;

    for (const auto& gd : glyphs) {
        const int gw = gd.ix1 - gd.ix0;
        const int gh = gd.iy1 - gd.iy0;
        if (gw <= 0 || gh <= 0) continue;
        scratch.assign(static_cast<std::size_t>(gw) * static_cast<std::size_t>(gh), 0u);
        stbtt_MakeGlyphBitmapSubpixel(&font, scratch.data(), gw, gh, gw, scale, scale, gd.shiftX, gd.shiftY, gd.glyphIdx);
        const int dstX0 = static_cast<int>(gd.gx) + gd.ix0 - minX;
        const int dstY0 = static_cast<int>(gd.gy) + gd.iy0 - minY;
        for (int row = 0; row < gh; ++row) {
            const int dy = dstY0 + row;
            if (dy < 0 || dy >= localH) continue;
            for (int col = 0; col < gw; ++col) {
                const int dx = dstX0 + col;
                if (dx < 0 || dx >= localW) continue;
                const std::size_t di = static_cast<std::size_t>(dy) * localW + dx;
                const std::uint8_t sa = scratch[static_cast<std::size_t>(row) * gw + col];
                if (sa > localBuf[di]) localBuf[di] = sa;
            }
        }
    }

    const float rad = angleDeg * 3.14159265358979323846f / 180.0f;
    const float cs = std::cos(rad);
    const float sn = std::sin(rad);
    if (std::abs(angleDeg) < 0.01f) {
        const int cx0 = std::max(0, static_cast<int>(std::floor(x)) + minX);
        const int cy0 = std::max(0, static_cast<int>(std::floor(y)) + minY);
        const int cx1 = std::min(canvasW, static_cast<int>(std::floor(x)) + minX + localW);
        const int cy1 = std::min(canvasH, static_cast<int>(std::floor(y)) + minY + localH);
        if (cx1 <= cx0 || cy1 <= cy0) return true;
        out.x0 = cx0;
        out.y0 = cy0;
        out.w = static_cast<std::uint32_t>(cx1 - cx0);
        out.h = static_cast<std::uint32_t>(cy1 - cy0);
        out.alpha.resize(static_cast<std::size_t>(out.w) * out.h);
        const int baseX = static_cast<int>(std::floor(x)) + minX;
        const int baseY = static_cast<int>(std::floor(y)) + minY;
        for (int cy = cy0; cy < cy1; ++cy) {
            for (int cx = cx0; cx < cx1; ++cx) {
                out.alpha[static_cast<std::size_t>(cy - cy0) * out.w + (cx - cx0)] =
                    localBuf[static_cast<std::size_t>(cy - baseY) * localW + (cx - baseX)];
            }
        }
        return true;
    }

    // Boîte englobante après rotation autour de (0, 0) puis translation (x, y).
    const float lx[2] = {static_cast<float>(minX), static_cast<float>(minX + localW)};
    const float ly[2] = {static_cast<float>(minY), static_cast<float>(minY + localH)};
    float rMinX = 1e9f, rMinY = 1e9f, rMaxX = -1e9f, rMaxY = -1e9f;
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            const float wx = x + cs * lx[i] - sn * ly[j];
            const float wy = y + sn * lx[i] + cs * ly[j];
            rMinX = std::min(rMinX, wx);
            rMinY = std::min(rMinY, wy);
            rMaxX = std::max(rMaxX, wx);
            rMaxY = std::max(rMaxY, wy);
        }
    }
    const int cx0 = std::max(0, static_cast<int>(std::floor(rMinX)));
    const int cy0 = std::max(0, static_cast<int>(std::floor(rMinY)));
    const int cx1 = std::min(canvasW, static_cast<int>(std::ceil(rMaxX)));
    const int cy1 = std::min(canvasH, static_cast<int>(std::ceil(rMaxY)));
    if (cx1 <= cx0 || cy1 <= cy0) return true;
    out.x0 = cx0;
    out.y0 = cy0;
    out.w = static_cast<std::uint32_t>(cx1 - cx0);
    out.h = static_cast<std::uint32_t>(cy1 - cy0);
    out.alpha.assign(static_cast<std::size_t>(out.w) * out.h, 0u);

    for (int cy = cy0; cy < cy1; ++cy) {
        const float dy = static_cast<float>(cy) + 0.5f - y;
        for (int cx = cx0; cx < cx1; ++cx) {
            const float dx = static_cast<float>(cx) + 0.5f - x;
            const float sx = cs * dx + sn * dy - static_cast<float>(minX) - 0.5f;
            const float sy = -sn * dx + cs * dy - static_cast<float>(minY) - 0.5f;
            const int ix = static_cast<int>(std::floor(sx));
            const int iy = static_cast<int>(std::floor(sy));
            if (ix < 0 || iy < 0 || ix >= localW || iy >= localH) continue;
            const float fx = sx - static_cast<float>(ix);
            const float fy = sy - static_cast<float>(iy);
            auto sample = [&](int px, int py) -> float {
                if (px < 0 || py < 0 || px >= localW || py >= localH) return 0.0f;
                return static_cast<float>(localBuf[static_cast<std::size_t>(py) * localW + px]);
            };
            const float v00 = sample(ix, iy);
            const float v10 = sample(ix + 1, iy);
            const float v01 = sample(ix, iy + 1);
            const float v11 = sample(ix + 1, iy + 1);
            const float v = (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) +
                            (v01 * (1.0f - fx) + v11 * fx) * fy;
            out.alpha[static_cast<std::size_t>(cy - cy0) * out.w + (cx - cx0)] =
                static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
        }
    }
    return true;
}

}  // namespace esquisse
