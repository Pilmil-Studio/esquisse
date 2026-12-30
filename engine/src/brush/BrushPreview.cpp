#include "brush/BrushPreview.hpp"

#include "brush/StrokeBuilder.hpp"
#include "render_cpu/PixelMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace esquisse {
namespace {

constexpr int kSupersample = 2;
constexpr int kMaxPreviewWidth = 1024;
constexpr int kMaxPreviewHeight = 512;
constexpr int kMinPreviewWidth = 16;
constexpr int kMinPreviewHeight = 8;
constexpr int kSampleCount = 52;
constexpr float kPi = 3.14159265358979323846f;

const std::vector<std::uint8_t>& sharedPaperGrain() {
    static const std::vector<std::uint8_t> kGrain = pixel_math::buildPaperGrainTexture();
    return kGrain;
}

float defaultPreviewRadiusRatio(BrushPreset preset) noexcept {
    switch (preset) {
        case BrushPreset::MechanicalPencil:
            return 0.085f;
        case BrushPreset::Pen:
        case BrushPreset::GPen:
            return 0.135f;
        case BrushPreset::Pencil:
            return 0.145f;
        case BrushPreset::Calligraphy:
            return 0.175f;
        case BrushPreset::Marker:
        case BrushPreset::BrushPen:
            return 0.18f;
        case BrushPreset::Charcoal:
        case BrushPreset::Gouache:
        case BrushPreset::Brush:
            return 0.21f;
        case BrushPreset::Eraser:
        case BrushPreset::KneadedEraser:
            return 0.19f;
        case BrushPreset::Watercolor:
            return 0.24f;
        case BrushPreset::Smudge:
            return 0.23f;
        case BrushPreset::Soft:
        case BrushPreset::Airbrush:
            return 0.27f;
        case BrushPreset::Splatter:
            return 0.16f;
        case BrushPreset::Clone:
            return 0.17f;
    }
    return 0.16f;
}

void cubicBezier(float t,
                 float x0, float y0,
                 float x1, float y1,
                 float x2, float y2,
                 float x3, float y3,
                 float& ox, float& oy) noexcept {
    const float u = 1.0f - t;
    const float u2 = u * u;
    const float t2 = t * t;
    const float w0 = u2 * u;
    const float w1 = 3.0f * u2 * t;
    const float w2 = 3.0f * u * t2;
    const float w3 = t2 * t;
    ox = w0 * x0 + w1 * x1 + w2 * x2 + w3 * x3;
    oy = w0 * y0 + w1 * y1 + w2 * y2 + w3 * y3;
}

float sampleBitmapTip(const BrushPreviewBitmapTip& tip, const Dab& dab, float dx, float dy) noexcept {
    if (tip.alpha == nullptr || tip.w <= 0 || tip.h <= 0 || dab.radius <= 0.0f) {
        return 1.0f;
    }
    const float c = std::cos(dab.angle);
    const float s = std::sin(dab.angle);
    const float invAspect = (dab.aspect < 1.0f) ? (1.0f / std::max(dab.aspect, 0.05f)) : 1.0f;
    const float u = (dx * c + dy * s) / dab.radius;
    const float v = ((-dx * s + dy * c) * invAspect) / dab.radius;
    if (u < -1.0f || u > 1.0f || v < -1.0f || v > 1.0f) {
        return 0.0f;
    }
    const float fx = (u * 0.5f + 0.5f) * static_cast<float>(tip.w - 1);
    const float fy = (v * 0.5f + 0.5f) * static_cast<float>(tip.h - 1);
    const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, tip.w - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, tip.h - 1);
    const int x1 = std::min(x0 + 1, tip.w - 1);
    const int y1 = std::min(y0 + 1, tip.h - 1);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    const float a00 = static_cast<float>(tip.alpha[static_cast<std::size_t>(y0) * tip.w + x0]) / 255.0f;
    const float a10 = static_cast<float>(tip.alpha[static_cast<std::size_t>(y0) * tip.w + x1]) / 255.0f;
    const float a01 = static_cast<float>(tip.alpha[static_cast<std::size_t>(y1) * tip.w + x0]) / 255.0f;
    const float a11 = static_cast<float>(tip.alpha[static_cast<std::size_t>(y1) * tip.w + x1]) / 255.0f;
    const float top = a00 + (a10 - a00) * tx;
    const float bot = a01 + (a11 - a01) * tx;
    return top + (bot - top) * ty;
}

float computeCoverage(const BrushParams& params,
                      const BrushPreviewBitmapTip& tip,
                      const Dab& dab,
                      const pixel_math::DabFrame& frame,
                      float dx,
                      float dy,
                      std::uint64_t seed,
                      std::uint32_t dabIdx) noexcept {
    float dist = pixel_math::dabDistance(frame, dx, dy);
    if (params.contourNoise > 0.0f) {
        const float theta = std::atan2(dy, dx);
        const float phase = static_cast<float>((seed ^ static_cast<std::uint64_t>(dabIdx)) & 0xFFFFu) * 0.001f;
        const float n = 0.5f + 0.5f * std::sin(theta * 7.0f + phase) * std::cos(theta * 13.0f - phase * 1.7f);
        dist += params.contourNoise * dab.radius * 0.25f * n;
    }
    float cov = pixel_math::dabCoverage(dist, dab.radius, params.hardness);
    if (cov <= 0.0f) {
        return 0.0f;
    }
    if (params.bitmapTipId >= 0 && tip.alpha != nullptr) {
        cov *= sampleBitmapTip(tip, dab, dx, dy);
        if (cov <= 0.0f) {
            return 0.0f;
        }
    }
    if (params.dualTipShape >= 0 && params.dualTipStrength > 0.0f) {
        Dab dual = dab;
        dual.tipShape = static_cast<std::uint8_t>(std::clamp(params.dualTipShape, 0, 3));
        dual.radius = std::max(0.5f, dab.radius * std::max(0.1f, params.dualTipScale));
        const pixel_math::DabFrame dualFrame = pixel_math::makeDabFrame(dual);
        const float dualDist = pixel_math::dabDistance(dualFrame, dx, dy);
        const float dualCov = pixel_math::dabCoverage(dualDist, dual.radius, params.hardness);
        cov *= (1.0f - params.dualTipStrength) + params.dualTipStrength * dualCov;
    }
    return cov;
}

std::uint32_t dabColorArgb(const Dab& dab, std::uint32_t baseArgb, const BrushParams& params) noexcept {
    const float rH = static_cast<float>(static_cast<std::int8_t>(dab.colourJitter[0])) / 127.0f;
    const float rS = static_cast<float>(static_cast<std::int8_t>(dab.colourJitter[1])) / 127.0f;
    const float rL = static_cast<float>(static_cast<std::int8_t>(dab.colourJitter[2])) / 127.0f;
    return StrokeBuilder::shiftColour(baseArgb, params, rH, rS, rL);
}

void buildPreviewSamples(float width, float height, const BrushParams& params, std::vector<BrushSample>& out) {
    out.clear();
    out.reserve(kSampleCount);

    // Courbe en S expressive façon Procreate, avec marges adaptées pour ne pas rogner l'effilement.
    const float p0x = width * 0.06f;
    const float p0y = height * 0.62f;
    const float p1x = width * 0.30f;
    const float p1y = height * -0.14f;
    const float p2x = width * 0.70f;
    const float p2y = height * 1.18f;
    const float p3x = width * 0.94f;
    const float p3y = height * 0.38f;

    const bool hasTilt = params.tiltResponse > 0.05f;
    float timeMs = 0.0f;
    for (int i = 0; i < kSampleCount; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleCount - 1);
        BrushSample s;
        cubicBezier(t, p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y, s.x, s.y);
        // Courbe de pression en fuseau symétrique (pointes fines et ventre plein, façon Procreate).
        const float bell = std::sin(t * kPi);
        const float swell = 0.92f + 0.08f * std::sin(t * 2.0f * kPi);
        const float pressure = std::clamp(0.05f + 0.95f * std::pow(bell, 1.18f) * swell, 0.04f, 1.0f);
        s.pressure = pressure;
        s.t = timeMs;
        // Cadence régulière (~0.35 px/ms) évitant le déclenchement extrême de l'attaque rapide en aperçu.
        timeMs += 18.0f;
        if (hasTilt) {
            s.tilt = 0.45f * bell;
            s.orientation = 0.62f;
        }
        out.push_back(s);
    }
}

} // namespace

BrushParams effectivePreviewBrushParams(BrushPreset preset,
                                        float baseRadiusPx,
                                        int outHeight,
                                        const float* grainStrength,
                                        const float* hardness,
                                        const float* speedSensitivity,
                                        const int* startStyle,
                                        const int* endStyle,
                                        const float* scatter,
                                        const float* tiltResponse,
                                        const float* fixedAspect,
                                        const int* tipShape,
                                        const float* wetness,
                                        const float* spacingRatio,
                                        const float* angleJitter,
                                        const float* dwellBoost,
                                        const int* grainAnchor,
                                        const float* hueJitter,
                                        const float* satJitter,
                                        const float* lightJitter,
                                        const float* opacityJitter,
                                        const float* contourNoise,
                                        const int* dualTipShape,
                                        const float* dualTipScale,
                                        const float* dualTipStrength,
                                        const float* pressureGamma,
                                        const int* bitmapTipId) noexcept {
    BrushParams p = presetParams(preset);
    p.erase = false; // Les gommes s'affichent en trait visible dans l'aperçu.
    const float h = static_cast<float>(std::max(outHeight, kMinPreviewHeight));
    const float r = (baseRadiusPx > 0.0f && std::isfinite(baseRadiusPx))
        ? baseRadiusPx
        : (h * defaultPreviewRadiusRatio(preset));
    p.baseRadius = std::clamp(r, 0.8f, h * 0.42f);

    if (grainStrength != nullptr && *grainStrength >= 0.0f) {
        p.grainStrength = std::clamp(*grainStrength, 0.0f, 1.0f);
    }
    if (hardness != nullptr && *hardness >= 0.0f) {
        p.hardness = std::clamp(*hardness, 0.0f, 1.0f);
    }
    if (speedSensitivity != nullptr && *speedSensitivity > 0.0f) {
        p.speedSensitivity = std::clamp(*speedSensitivity, 0.05f, 5.0f);
    }
    if (startStyle != nullptr && *startStyle >= 1 && *startStyle <= 3) {
        p.startStyle = static_cast<EdgeStyle>(*startStyle);
    }
    if (endStyle != nullptr && *endStyle >= 1 && *endStyle <= 3) {
        p.endStyle = static_cast<EdgeStyle>(*endStyle);
    }
    if (scatter != nullptr && *scatter >= 0.0f) {
        p.scatter = std::clamp(*scatter, 0.0f, 4.0f);
    }
    if (tiltResponse != nullptr && *tiltResponse >= 0.0f) {
        p.tiltResponse = std::clamp(*tiltResponse, 0.0f, 1.0f);
    }
    if (fixedAspect != nullptr && *fixedAspect > 0.0f) {
        p.fixedAspect = std::clamp(*fixedAspect, 0.05f, 1.0f);
    }
    if (tipShape != nullptr && *tipShape >= 0 && *tipShape <= 3) {
        p.tipShape = static_cast<TipShape>(*tipShape);
    }
    if (wetness != nullptr && *wetness >= 0.0f) {
        p.mixRatio = std::clamp(*wetness, 0.0f, 1.0f);
    }
    if (spacingRatio != nullptr && *spacingRatio > 0.0f) {
        p.spacingRatio = std::clamp(*spacingRatio, 0.04f, 2.0f);
    }
    if (angleJitter != nullptr && *angleJitter >= 0.0f) {
        p.angleJitter = std::clamp(*angleJitter, 0.0f, kPi);
    }
    if (dwellBoost != nullptr && *dwellBoost >= 0.0f) {
        p.dwellBoost = std::clamp(*dwellBoost, 0.0f, 2.0f);
    }
    if (grainAnchor != nullptr && (*grainAnchor == 0 || *grainAnchor == 1)) {
        p.grainAnchor = static_cast<GrainAnchor>(*grainAnchor);
    }
    if (hueJitter != nullptr) {
        p.hueJitter = std::clamp(*hueJitter, 0.0f, 1.0f);
    }
    if (satJitter != nullptr) {
        p.satJitter = std::clamp(*satJitter, 0.0f, 1.0f);
    }
    if (lightJitter != nullptr) {
        p.lightJitter = std::clamp(*lightJitter, 0.0f, 1.0f);
    }
    if (opacityJitter != nullptr) {
        p.opacityJitter = std::clamp(*opacityJitter, 0.0f, 1.0f);
    }
    if (contourNoise != nullptr) {
        p.contourNoise = std::clamp(*contourNoise, 0.0f, 1.0f);
    }
    if (dualTipShape != nullptr) {
        p.dualTipShape = (*dualTipShape >= 0 && *dualTipShape <= 3) ? *dualTipShape : -1;
    }
    if (dualTipScale != nullptr && *dualTipScale > 0.0f) {
        p.dualTipScale = std::clamp(*dualTipScale, 0.1f, 4.0f);
    }
    if (dualTipStrength != nullptr) {
        p.dualTipStrength = std::clamp(*dualTipStrength, 0.0f, 1.0f);
    }
    if (pressureGamma != nullptr && *pressureGamma > 0.0f) {
        p.pressureGamma = std::clamp(*pressureGamma, 0.2f, 4.0f);
    }
    if (bitmapTipId != nullptr) {
        p.bitmapTipId = (*bitmapTipId >= 0) ? *bitmapTipId : -1;
    }
    return p;
}

bool renderBrushPreview(const BrushPreviewRequest& req, std::uint8_t* outRgba) noexcept {
    if (outRgba == nullptr ||
        req.outWidth < kMinPreviewWidth || req.outWidth > kMaxPreviewWidth ||
        req.outHeight < kMinPreviewHeight || req.outHeight > kMaxPreviewHeight) {
        return false;
    }
    try {
        const int ssW = req.outWidth * kSupersample;
        const int ssH = req.outHeight * kSupersample;
        const std::size_t ssPixels = static_cast<std::size_t>(ssW) * static_cast<std::size_t>(ssH);

        BrushParams params = req.params;
        params.erase = false;
        // Pour un aperçu régulier et symétrique façon Procreate, l'effilement est piloté par la courbe
        // de pression synthétique plutôt que par l'attaque/fin asynchrone liée à la vitesse du doigt.
        params.startStyle = EdgeStyle::Round;
        params.endStyle = EdgeStyle::Round;
        params.baseRadius = std::max(0.8f, req.params.baseRadius) * static_cast<float>(kSupersample);
        params.taperLengthPx = 0.0f;
        // Garde un espacement fin pour les traits continus, mais respecte les brosses à projection/dispersion.
        if (params.scatter < 0.25f) {
            params.spacingRatio = std::min(params.spacingRatio, 0.18f);
        }

        std::vector<BrushSample> samples;
        buildPreviewSamples(static_cast<float>(ssW), static_cast<float>(ssH), params, samples);

        const std::vector<Dab> dabs =
            buildStroke(params, req.seed, samples.data(), static_cast<int>(samples.size()));
        if (dabs.empty()) {
            std::fill_n(outRgba, static_cast<std::size_t>(req.outWidth) * req.outHeight * 4u, std::uint8_t{0});
            return true;
        }

        const bool useGrain = params.grainStrength > 0.01f;
        const std::vector<std::uint8_t>& grain = sharedPaperGrain();
        const float gs = std::clamp(params.grainStrength, 0.0f, 1.0f);
        const bool jitterColour =
            (params.hueJitter > 0.0f || params.satJitter > 0.0f || params.lightJitter > 0.0f);
        const bool isSmudge = req.preset == BrushPreset::Smudge;

        const std::uint8_t baseR = static_cast<std::uint8_t>((req.colorArgb >> 16) & 0xFFu);
        const std::uint8_t baseG = static_cast<std::uint8_t>((req.colorArgb >> 8) & 0xFFu);
        const std::uint8_t baseB = static_cast<std::uint8_t>(req.colorArgb & 0xFFu);
        const float globalOpacity = std::clamp(req.opacity, 0.05f, 1.0f);

        std::vector<std::uint16_t> wet(ssPixels, 0u);
        std::vector<std::uint8_t> wetRgb;
        if (jitterColour) {
            wetRgb.assign(ssPixels * 3u, 0u);
        }

        const float dabCountF = static_cast<float>(std::max<std::size_t>(1, dabs.size() - 1));
        for (std::size_t i = 0; i < dabs.size(); ++i) {
            const Dab& dab = dabs[i];
            if (dab.radius <= 0.0f || dab.flow <= 0.0f) {
                continue;
            }
            float flow = std::clamp(dab.flow, 0.0f, 1.0f);
            if (isSmudge) {
                const float t = static_cast<float>(i) / dabCountF;
                flow *= std::clamp(1.0f - t * 0.85f, 0.08f, 1.0f);
            }
            const float pad = dabBoundsRadius(dab) + 2.0f;
            const int x0 = std::clamp(static_cast<int>(std::floor(dab.x - pad)), 0, ssW);
            const int x1 = std::clamp(static_cast<int>(std::ceil(dab.x + pad)), 0, ssW);
            const int y0 = std::clamp(static_cast<int>(std::floor(dab.y - pad)), 0, ssH);
            const int y1 = std::clamp(static_cast<int>(std::ceil(dab.y + pad)), 0, ssH);
            if (x0 >= x1 || y0 >= y1) {
                continue;
            }

            std::uint8_t dabR = baseR;
            std::uint8_t dabG = baseG;
            std::uint8_t dabB = baseB;
            if (jitterColour) {
                const std::uint32_t jArgb = dabColorArgb(dab, req.colorArgb, params);
                dabR = static_cast<std::uint8_t>((jArgb >> 16) & 0xFFu);
                dabG = static_cast<std::uint8_t>((jArgb >> 8) & 0xFFu);
                dabB = static_cast<std::uint8_t>(jArgb & 0xFFu);
            }

            const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
            for (int y = y0; y < y1; ++y) {
                const float dy = static_cast<float>(y) + 0.5f - dab.y;
                const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(ssW);
                const std::size_t grainRow = static_cast<std::size_t>(y & 255) * 256u;
                for (int x = x0; x < x1; ++x) {
                    const float dx = static_cast<float>(x) + 0.5f - dab.x;
                    float cov = computeCoverage(
                        params, req.bitmapTip, dab, frame, dx, dy, req.seed, static_cast<std::uint32_t>(i));
                    if (cov <= 0.0f) {
                        continue;
                    }
                    if (useGrain) {
                        const float g = static_cast<float>(grain[grainRow + static_cast<std::size_t>(x & 255)]) / 255.0f;
                        // Accentue subtilement la texture à la résolution d'aperçu pour rester lisible en vignette.
                        const float gMod = std::clamp((1.0f - gs * 0.85f) + gs * 0.85f * g, 0.0f, 1.0f);
                        cov *= gMod;
                    }
                    const std::uint16_t cFlow = pixel_math::floatToU16(cov * flow);
                    if (cFlow == 0u) {
                        continue;
                    }
                    const std::size_t idx = row + static_cast<std::size_t>(x);
                    std::uint16_t& w = wet[idx];
                    const std::uint16_t invW = static_cast<std::uint16_t>(65535u - w);
                    const std::uint16_t delta = pixel_math::mul65535(invW, cFlow);
                    const std::uint16_t before = w;
                    w = static_cast<std::uint16_t>(
                        std::min<std::uint32_t>(65535u, static_cast<std::uint32_t>(w) + delta));
                    if (jitterColour && w != before) {
                        std::uint8_t* rgb = wetRgb.data() + idx * 3u;
                        if (before == 0u) {
                            rgb[0] = dabR;
                            rgb[1] = dabG;
                            rgb[2] = dabB;
                        } else {
                            const float share = static_cast<float>(w - before) / static_cast<float>(w);
                            rgb[0] = static_cast<std::uint8_t>(std::lround(rgb[0] + (static_cast<float>(dabR) - rgb[0]) * share));
                            rgb[1] = static_cast<std::uint8_t>(std::lround(rgb[1] + (static_cast<float>(dabG) - rgb[1]) * share));
                            rgb[2] = static_cast<std::uint8_t>(std::lround(rgb[2] + (static_cast<float>(dabB) - rgb[2]) * share));
                        }
                    }
                }
            }
        }

        // Sous-échantillonnage boîte 2×2 en RGBA prémultiplié (format natif Android ARGB_8888).
        const float inv65535 = 1.0f / 65535.0f;
        const bool isWatercolor = req.preset == BrushPreset::Watercolor;
        for (int oy = 0; oy < req.outHeight; ++oy) {
            for (int ox = 0; ox < req.outWidth; ++ox) {
                float sumA = 0.0f;
                float sumR = 0.0f;
                float sumG = 0.0f;
                float sumB = 0.0f;
                for (int sy = 0; sy < kSupersample; ++sy) {
                    const int y = oy * kSupersample + sy;
                    const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(ssW);
                    for (int sx = 0; sx < kSupersample; ++sx) {
                        const int x = ox * kSupersample + sx;
                        const std::size_t idx = row + static_cast<std::size_t>(x);
                        float a = static_cast<float>(wet[idx]) * inv65535 * globalOpacity;
                        if (isWatercolor && a > 0.01f && a < 0.35f) {
                            a *= 1.12f; // Léger bord pigmentaire caractéristique de l'aquarelle.
                        }
                        a = std::clamp(a, 0.0f, 1.0f);
                        const float r = jitterColour ? static_cast<float>(wetRgb[idx * 3u]) : static_cast<float>(baseR);
                        const float g = jitterColour ? static_cast<float>(wetRgb[idx * 3u + 1u]) : static_cast<float>(baseG);
                        const float b = jitterColour ? static_cast<float>(wetRgb[idx * 3u + 2u]) : static_cast<float>(baseB);
                        sumA += a;
                        sumR += r * a;
                        sumG += g * a;
                        sumB += b * a;
                    }
                }
                const float invSamples = 1.0f / static_cast<float>(kSupersample * kSupersample);
                const std::size_t oidx = (static_cast<std::size_t>(oy) * static_cast<std::size_t>(req.outWidth) +
                                          static_cast<std::size_t>(ox)) * 4u;
                outRgba[oidx + 0u] = static_cast<std::uint8_t>(std::clamp(std::lround(sumR * invSamples), 0L, 255L));
                outRgba[oidx + 1u] = static_cast<std::uint8_t>(std::clamp(std::lround(sumG * invSamples), 0L, 255L));
                outRgba[oidx + 2u] = static_cast<std::uint8_t>(std::clamp(std::lround(sumB * invSamples), 0L, 255L));
                outRgba[oidx + 3u] = static_cast<std::uint8_t>(std::clamp(std::lround(sumA * invSamples * 255.0f), 0L, 255L));
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace esquisse
