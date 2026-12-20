#pragma once

#include <cstdint>

#include "esquisse_engine.h"

namespace esquisse {

struct AdjustV2Record;

/// Construit une structure es_adjust_v2 neutre (courbes identité 0..255, tous réglages à 0).
es_adjust_v2 makeDefaultAdjustV2() noexcept;

/// Renvoie vrai si tous les paramètres de `adj` sont neutres (aucune modification des pixels).
bool isAdjustV2Identity(const es_adjust_v2& adj) noexcept;

/// Conversions entre la structure C publique et l'enregistrement interne du journal.
AdjustV2Record adjustV2FromC(const es_adjust_v2& c, std::uint32_t layerId = 0) noexcept;
es_adjust_v2 adjustV2ToC(const AdjustV2Record& rec) noexcept;

/// Applique les réglages et effets v2 sur un tampon RGBA8 prémultiplié de dimensions `w x h`.
/// `selMask` (optionnel, nullptr = pleine couverture) contient la couverture 8 bits par pixel,
/// avec un pas de `stride` octets par ligne (si <= 0, utilise `w`).
void applyAdjustV2Tile(std::uint32_t* rgba, int w, int h, const es_adjust_v2& adj,
                       const std::uint8_t* selMask, int stride);

/// Variante avec coordonnées d'origine sur la toile `(originX, originY)` (pour flou radial,
/// grain déterministe et trame demi-teintes) et pas explicite en pixels.
void applyAdjustV2Region(std::uint32_t* rgba, int w, int h, int rgbaStridePixels,
                         int originX, int originY, const es_adjust_v2& adj,
                         const std::uint8_t* selMask, int maskStride, bool alphaLock = false);

/// Aides spatiales (tampons RGBA8 prémultipliés `src` -> `dst`, `srcStride`/`dstStride` en pixels).
void applyGaussianBlurRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                           int srcStride, int dstStride, float blurPx, bool alphaLock = false);

void applyMotionBlurRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                         int srcStride, int dstStride, float lengthPx, float angleDeg,
                         bool alphaLock = false);

void applyRadialBlurRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                         int srcStride, int dstStride, int originX, int originY,
                         float amountPx, float cx, float cy, bool alphaLock = false);

void applySharpenRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                      int srcStride, int dstStride, float amount, bool alphaLock = false);

void applyHalftoneRgba(const std::uint32_t* src, std::uint32_t* dst, int w, int h,
                       int srcStride, int dstStride, int originX, int originY, float cellPx);

} // namespace esquisse
