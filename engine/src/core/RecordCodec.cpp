#include "core/RecordCodec.hpp"
#include "doc/doc_state.hpp"
#include "selection/TransformSampler.hpp"

#include "doc/posix_io.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace esquisse {

namespace {

constexpr std::size_t kStrokeSampleBytes = 6 * 4;

bool isFiniteF32(float v) noexcept {
    return std::isfinite(v);
}

// STROKE_BEGIN passe en version 5 (réponse à l'inclinaison en fin de charge utile, après les styles de la version 4) ;
// les versions 1 à 4 restent lues (tiltResponse = 0 : l'inclinaison n'a aucun effet, rendu d'origine).
constexpr std::uint8_t kStrokeBeginVersion = 5;
constexpr std::uint8_t kStrokeBeginVersionV3 = 3;
constexpr std::uint8_t kStrokeBeginVersionV4 = 4;
// Version 6 = version 5 + bloc « sélection » en fin de charge utile. Elle n'est écrite que si une sélection est
// active pendant le trait : sans sélection, la charge utile reste celle de la version 5, octet pour octet.
constexpr std::uint8_t kStrokeBeginVersionSelection = 6;
// FILL passe en version 3 (version 2 + bloc « sélection »), écrite seulement avec une sélection active.
constexpr std::uint8_t kFillVersionSelection = 3;
// Cible Masque (évolution 19) : écrite seulement pour le masque.
constexpr std::uint8_t kStrokeBeginVersionMask = 7;
constexpr std::uint8_t kFillVersionMask = 4;
constexpr std::uint8_t kFillVersionUnder = 5;
constexpr std::uint8_t kSelectionRecordVersionMask = 2;

void appendSelection(std::vector<std::uint8_t>& buf, const SelectionDesc& sel);
bool readSelection(detail::ByteCursor& cursor, SelectionDesc& out);

bool isSupportedVersion(std::uint8_t v) noexcept {
    return v == kRecordPayloadVersionV1 || v == kRecordPayloadVersion;
}

constexpr std::uint8_t kLayerOpVersionGroups = 3;

// Opérations de l'évolution 19 (groupes, masques, duplication), toutes en version 3.
bool isGroupOp(LayerOpKind op) noexcept {
    return op >= LayerOpKind::GroupAdd && op <= LayerOpKind::Duplicate;
}

} // namespace

namespace {

// Réglages facultatifs de la version 11 : un masque, puis les données des seuls réglages utilisés, dans l'ordre des bits.
constexpr std::uint32_t kStudioLiftTaper = 1u << 0;
constexpr std::uint32_t kStudioOrganic = 1u << 1;
constexpr std::uint32_t kStudioGrainLift = 1u << 2;
constexpr std::uint32_t kStudioSpectral = 1u << 3;
constexpr std::uint32_t kStudioDry = 1u << 4;
constexpr std::uint32_t kStudioWet = 1u << 5;
constexpr std::uint32_t kStudioKnown =
    kStudioLiftTaper | kStudioOrganic | kStudioGrainLift | kStudioSpectral | kStudioDry | kStudioWet;

std::uint32_t studioMask(const StrokeBeginPayload& in) {
    std::uint32_t m = 0;
    if (in.params.liftTaper > 0.0f) m |= kStudioLiftTaper;
    if (in.symmetryOrganic > 0.0f) m |= kStudioOrganic;
    if (in.params.grainLift) m |= kStudioGrainLift;
    if (in.params.spectralMix) m |= kStudioSpectral;
    if (in.params.dryAccumulation) m |= kStudioDry;
    if (!in.wetMap.empty()) m |= kStudioWet;
    return m;
}

void appendStudio(std::vector<std::uint8_t>& buf, const StrokeBeginPayload& in, std::uint32_t m) {
    detail::appendU32Le(buf, m);
    if ((m & kStudioLiftTaper) != 0u) detail::appendF32Le(buf, in.params.liftTaper);
    if ((m & kStudioOrganic) != 0u) detail::appendF32Le(buf, in.symmetryOrganic);
    if ((m & kStudioWet) != 0u) {
        const std::size_t n = std::min(in.wetMap.size(), kMaxWetSpots);
        const auto u16 = [&](std::uint16_t v) {
            detail::appendU8(buf, static_cast<std::uint8_t>(v & 0xFFu));
            detail::appendU8(buf, static_cast<std::uint8_t>(v >> 8));
        };
        u16(static_cast<std::uint16_t>(n));
        for (std::size_t i = 0; i < n; ++i) {
            u16(in.wetMap[i].tx);
            u16(in.wetMap[i].ty);
            detail::appendU8(buf, in.wetMap[i].wetness);
        }
    }
}

bool readStudio(detail::ByteCursor& cursor, StrokeBeginPayload& out) {
    std::uint32_t m = 0;
    if (!cursor.readU32Le(m) || m == 0u || (m & ~kStudioKnown) != 0u) return false;
    const auto unit = [&](float& v) { return cursor.readF32Le(v) && v > 0.0f && v <= 1.0f; };
    if ((m & kStudioLiftTaper) != 0u && !unit(out.params.liftTaper)) return false;
    if ((m & kStudioOrganic) != 0u && !unit(out.symmetryOrganic)) return false;
    out.params.grainLift = (m & kStudioGrainLift) != 0u;
    out.params.spectralMix = (m & kStudioSpectral) != 0u;
    out.params.dryAccumulation = (m & kStudioDry) != 0u;
    if ((m & kStudioWet) != 0u) {
        const auto u16 = [&](std::uint16_t& v) {
            std::uint8_t lo = 0, hi = 0;
            if (!cursor.readU8(lo) || !cursor.readU8(hi)) return false;
            v = static_cast<std::uint16_t>(lo | (hi << 8));
            return true;
        };
        std::uint16_t n = 0;
        if (!u16(n) || n == 0 || n > kMaxWetSpots) return false;
        out.wetMap.resize(n);
        for (WetSpot& s : out.wetMap) {
            if (!u16(s.tx) || !u16(s.ty) || !cursor.readU8(s.wetness)) return false;
        }
    }
    return true;
}

}  // namespace

std::vector<std::uint8_t> encodeStrokeBegin(const StrokeBeginPayload& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(192);
    const bool withInput = in.inputSourceFlags != 0u;
    // Un calque vectoriel neutralise les réglages facultatifs : une coupe (v10) n'en porte jamais.
    const std::uint32_t studio = in.vectorCut ? 0u : studioMask(in);
    const bool fullTail = withInput || in.vectorCut || studio != 0u;
    detail::appendU8(buf, in.vectorCut            ? kStrokeBeginVersionVectorCut
                          : studio != 0u          ? kStrokeBeginVersionStudio
                          : withInput             ? kStrokeBeginVersionInput
                          : in.targetMask        ? kStrokeBeginVersionMask
                          : in.selection.whole   ? kStrokeBeginVersion
                                                 : kStrokeBeginVersionSelection);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU8(buf, in.preset);
    detail::appendU32Le(buf, in.color);
    detail::appendF32Le(buf, in.opacity);
    detail::appendU64Le(buf, in.seed);

    detail::appendF32Le(buf, in.params.baseRadius);
    detail::appendF32Le(buf, in.params.minRadiusFactor);
    detail::appendF32Le(buf, in.params.maxRadiusFactor);
    detail::appendF32Le(buf, in.params.minOpacityFactor);
    detail::appendF32Le(buf, in.params.maxOpacityFactor);
    detail::appendF32Le(buf, in.params.hardness);
    detail::appendF32Le(buf, in.params.grainStrength);
    detail::appendF32Le(buf, in.params.spacingRatio);
    detail::appendF32Le(buf, in.params.taperLengthPx);
    detail::appendF32Le(buf, in.params.speedSensitivity);
    detail::appendF32Le(buf, in.params.dwellBoost);
    detail::appendU8(buf, in.params.erase ? 1u : 0u);
    detail::appendF32Le(buf, in.params.scatter);
    detail::appendF32Le(buf, in.params.angleJitter);

    detail::appendU8(buf, in.symmetryMode);
    detail::appendF32Le(buf, in.symmetryCx);
    detail::appendF32Le(buf, in.symmetryCy);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.symmetryRadialCount));
    detail::appendF32Le(buf, in.stabilization);
    detail::appendU8(buf, static_cast<std::uint8_t>(in.params.startStyle));
    detail::appendU8(buf, static_cast<std::uint8_t>(in.params.endStyle));
    detail::appendF32Le(buf, in.params.tiltResponse);
    if (fullTail) {
        detail::appendU8(buf, in.inputSourceFlags);
    }
    if (studio != 0u) {
        appendStudio(buf, in, studio);
    }
    if (in.targetMask || fullTail) {
        appendSelection(buf, in.selection);
        detail::appendU8(buf, in.targetMask ? 1u : 0u);
    } else if (!in.selection.whole) {
        appendSelection(buf, in.selection);
    }
    const bool hasExtended =
        in.params.grainAnchor != GrainAnchor::Stroke ||
        in.params.fixedAspect != 1.0f ||
        in.params.fixedAngle != 0.0f ||
        in.params.mixRatio != 0.0f ||
        in.params.tipShape != TipShape::Circle;
    // Bloc ajouté après smudgeStrength : absent tant qu'aucun de ces réglages ne sert. La version de l'enregistrement ne
    // change pas : une version antérieure de l'appli refuse les traits qui portent ce bloc.
    const bool hasColourBlock = hasColourDynamics(in.params) || in.params.dualGrain != 0.0f ||
                                in.params.dualGrainScale != 1.0f;
    const bool hasV8Tail = hasColourBlock ||
        in.params.hueJitter != 0.0f ||
        in.params.satJitter != 0.0f ||
        in.params.lightJitter != 0.0f ||
        in.params.opacityJitter != 0.0f ||
        in.params.contourNoise != 0.0f ||
        in.params.dualTipShape != -1 ||
        in.params.dualTipScale != 1.0f ||
        in.params.dualTipStrength != 0.0f ||
        in.params.pressureGamma != 1.0f ||
        in.params.bitmapTipId != -1 ||
        in.tileableMode != 0u ||
        in.wetPickup != 0.0f ||
        in.timestampMs != 0.0 ||
        in.hasWetSamplePos || in.smudgeStrength != 0.6f;
    if (hasExtended || hasV8Tail) {
        detail::appendU8(buf, static_cast<std::uint8_t>(in.params.grainAnchor));
        detail::appendF32Le(buf, in.params.fixedAspect);
        detail::appendF32Le(buf, in.params.fixedAngle);
        detail::appendF32Le(buf, in.params.mixRatio);
        detail::appendU8(buf, static_cast<std::uint8_t>(in.params.tipShape));
    }
    if (hasV8Tail) {
        detail::appendF32Le(buf, in.params.hueJitter);
        detail::appendF32Le(buf, in.params.satJitter);
        detail::appendF32Le(buf, in.params.lightJitter);
        detail::appendF32Le(buf, in.params.opacityJitter);
        detail::appendF32Le(buf, in.params.contourNoise);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.params.dualTipShape));
        detail::appendF32Le(buf, in.params.dualTipScale);
        detail::appendF32Le(buf, in.params.dualTipStrength);
        detail::appendF32Le(buf, in.params.pressureGamma);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.params.bitmapTipId));
        detail::appendU8(buf, in.tileableMode);
        detail::appendF32Le(buf, in.wetPickup);
        if (in.timestampMs != 0.0 || in.hasWetSamplePos || in.smudgeStrength != 0.6f || hasColourBlock) {
            std::uint64_t tsBits = 0;
            std::memcpy(&tsBits, &in.timestampMs, sizeof(tsBits));
            detail::appendU64Le(buf, tsBits);
            detail::appendU8(buf, in.hasWetSamplePos ? 1u : 0u);
            if (in.hasWetSamplePos) {
                detail::appendF32Le(buf, in.wetSampleX);
                detail::appendF32Le(buf, in.wetSampleY);
            }
            if (in.smudgeStrength != 0.6f || hasColourBlock) {
                detail::appendF32Le(buf, in.smudgeStrength);
            }
            if (hasColourBlock) {
                for (const auto* shift : {&in.params.strokeColour, &in.params.pressureColour, &in.params.tiltColour,
                                          &in.params.speedColour}) {
                    for (float v : *shift) detail::appendF32Le(buf, v);
                }
                detail::appendF32Le(buf, in.params.dualGrain);
                detail::appendF32Le(buf, in.params.dualGrainScale);
            }
        }
    }
    return buf;
}

bool decodeStrokeBegin(const std::vector<std::uint8_t>& buf, StrokeBeginPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    if (!cursor.readU8(version) || !(isSupportedVersion(version) || version == kStrokeBeginVersionV3 ||
                                                                   version == kStrokeBeginVersionV4 || version == kStrokeBeginVersion ||
                                                                   version == kStrokeBeginVersionSelection ||
                                                                   version == kStrokeBeginVersionMask ||
                                                                   version == kStrokeBeginVersionInput ||
                                                                   version == kStrokeBeginVersionVectorCut ||
                                                                   version == kStrokeBeginVersionStudio)) {
        return false;
    }

    StrokeBeginPayload parsed{};
    std::uint8_t eraseFlag = 0;
    if (!cursor.readU32Le(parsed.layerId) ||
        !cursor.readU8(parsed.preset) ||
        !cursor.readU32Le(parsed.color) ||
        !cursor.readF32Le(parsed.opacity) ||
        !cursor.readU64Le(parsed.seed) ||
        !cursor.readF32Le(parsed.params.baseRadius) ||
        !cursor.readF32Le(parsed.params.minRadiusFactor) ||
        !cursor.readF32Le(parsed.params.maxRadiusFactor) ||
        !cursor.readF32Le(parsed.params.minOpacityFactor) ||
        !cursor.readF32Le(parsed.params.maxOpacityFactor) ||
        !cursor.readF32Le(parsed.params.hardness) ||
        !cursor.readF32Le(parsed.params.grainStrength) ||
        !cursor.readF32Le(parsed.params.spacingRatio) ||
        !cursor.readF32Le(parsed.params.taperLengthPx) ||
        !cursor.readF32Le(parsed.params.speedSensitivity) ||
        !cursor.readF32Le(parsed.params.dwellBoost) ||
        !cursor.readU8(eraseFlag) ||
        !cursor.readF32Le(parsed.params.scatter) ||
        !cursor.readF32Le(parsed.params.angleJitter)) {
        return false;
    }
    if (eraseFlag > 1u || !isFiniteF32(parsed.opacity) ||
        !isFiniteF32(parsed.params.baseRadius)) {
        return false;
    }
    parsed.params.erase = (eraseFlag != 0u);

    if (version >= 2u) {
        std::uint32_t rawRadial = 0;
        if (!cursor.readU8(parsed.symmetryMode) ||
            !cursor.readF32Le(parsed.symmetryCx) ||
            !cursor.readF32Le(parsed.symmetryCy) ||
            !cursor.readU32Le(rawRadial)) {
            return false;
        }
        if (!isFiniteF32(parsed.symmetryCx) || !isFiniteF32(parsed.symmetryCy)) {
            return false;
        }
        parsed.symmetryRadialCount = static_cast<std::int32_t>(rawRadial);
    }
    if (version >= 3u) {
        if (!cursor.readF32Le(parsed.stabilization) || !isFiniteF32(parsed.stabilization)) {
            return false;
        }
        parsed.stabilization = std::clamp(parsed.stabilization, 0.0f, 1.0f);
    }
    if (version >= 4u) {
        std::uint8_t rawStart = 0;
        std::uint8_t rawEnd = 0;
        if (!cursor.readU8(rawStart) || !cursor.readU8(rawEnd) ||
            rawStart > static_cast<std::uint8_t>(EdgeStyle::Tapered) ||
            rawEnd > static_cast<std::uint8_t>(EdgeStyle::Tapered)) {
            return false;
        }
        parsed.params.startStyle = static_cast<EdgeStyle>(rawStart);
        parsed.params.endStyle = static_cast<EdgeStyle>(rawEnd);
    }
    if (version >= 5u) {
        if (!cursor.readF32Le(parsed.params.tiltResponse) || !isFiniteF32(parsed.params.tiltResponse)) {
            return false;
        }
        parsed.params.tiltResponse = std::clamp(parsed.params.tiltResponse, 0.0f, 1.0f);
    }
    parsed.vectorCut = version == kStrokeBeginVersionVectorCut;
    if (strokeBeginHasInputFlags(version) && !cursor.readU8(parsed.inputSourceFlags)) {
        return false;
    }
    if (version == kStrokeBeginVersionStudio && !readStudio(cursor, parsed)) {
        return false;
    }
    if (version >= kStrokeBeginVersionSelection) {
        if (!readSelection(cursor, parsed.selection)) {
            return false;
        }
    }
    if (version >= kStrokeBeginVersionMask) {
        std::uint8_t target = 0;
        if (!cursor.readU8(target) || target > 1u) {
            return false;
        }
        parsed.targetMask = target != 0u;
    }
    if (cursor.remaining() >= 13u) {
        std::uint8_t rawAnchor = 0;
        if (!cursor.readU8(rawAnchor) || rawAnchor > static_cast<std::uint8_t>(GrainAnchor::Canvas) ||
            !cursor.readF32Le(parsed.params.fixedAspect) || !isFiniteF32(parsed.params.fixedAspect) ||
            !cursor.readF32Le(parsed.params.fixedAngle) || !isFiniteF32(parsed.params.fixedAngle) ||
            !cursor.readF32Le(parsed.params.mixRatio) || !isFiniteF32(parsed.params.mixRatio)) {
            return false;
        }
        parsed.params.grainAnchor = static_cast<GrainAnchor>(rawAnchor);
        if (cursor.remaining() >= 1u) {
            std::uint8_t rawTip = 0;
            if (!cursor.readU8(rawTip) || rawTip > static_cast<std::uint8_t>(TipShape::DryBrush)) {
                return false;
            }
            parsed.params.tipShape = static_cast<TipShape>(rawTip);
        }
        if (cursor.remaining() > 0u) {
            std::uint32_t rawDualTip = 0;
            std::uint32_t rawBitmapTip = 0;
            std::uint8_t tileableFlag = 0;
            if (!cursor.readF32Le(parsed.params.hueJitter) || !isFiniteF32(parsed.params.hueJitter) ||
                !cursor.readF32Le(parsed.params.satJitter) || !isFiniteF32(parsed.params.satJitter) ||
                !cursor.readF32Le(parsed.params.lightJitter) || !isFiniteF32(parsed.params.lightJitter) ||
                !cursor.readF32Le(parsed.params.opacityJitter) || !isFiniteF32(parsed.params.opacityJitter) ||
                !cursor.readF32Le(parsed.params.contourNoise) || !isFiniteF32(parsed.params.contourNoise) ||
                !cursor.readU32Le(rawDualTip) ||
                !cursor.readF32Le(parsed.params.dualTipScale) || !isFiniteF32(parsed.params.dualTipScale) ||
                !cursor.readF32Le(parsed.params.dualTipStrength) || !isFiniteF32(parsed.params.dualTipStrength) ||
                !cursor.readF32Le(parsed.params.pressureGamma) || !isFiniteF32(parsed.params.pressureGamma) ||
                !cursor.readU32Le(rawBitmapTip) ||
                !cursor.readU8(tileableFlag) || tileableFlag > 3u ||
                !cursor.readF32Le(parsed.wetPickup) || !isFiniteF32(parsed.wetPickup)) {
                return false;
            }
            parsed.params.dualTipShape = static_cast<std::int32_t>(rawDualTip);
            parsed.params.bitmapTipId = static_cast<std::int32_t>(rawBitmapTip);
            parsed.tileableMode = tileableFlag;
            if (cursor.remaining() > 0u) {
                std::uint64_t tsBits = 0;
                std::uint8_t hasPos = 0;
                if (!cursor.readU64Le(tsBits) || !cursor.readU8(hasPos) || hasPos > 1u) {
                    return false;
                }
                std::memcpy(&parsed.timestampMs, &tsBits, sizeof(tsBits));
                if (!std::isfinite(parsed.timestampMs)) {
                    return false;
                }
                parsed.hasWetSamplePos = (hasPos != 0u);
                if (parsed.hasWetSamplePos) {
                    if (!cursor.readF32Le(parsed.wetSampleX) || !isFiniteF32(parsed.wetSampleX) ||
                        !cursor.readF32Le(parsed.wetSampleY) || !isFiniteF32(parsed.wetSampleY)) {
                        return false;
                    }
                }
                if (cursor.remaining() > 0u &&
                    (!cursor.readF32Le(parsed.smudgeStrength) ||
                     !isFiniteF32(parsed.smudgeStrength) ||
                     parsed.smudgeStrength < 0.f || parsed.smudgeStrength > 1.f)) {
                    return false;
                }
                if (cursor.remaining() > 0u) {
                    auto shifts = {&parsed.params.strokeColour, &parsed.params.pressureColour,
                                   &parsed.params.tiltColour, &parsed.params.speedColour};
                    for (auto* shift : shifts) {
                        for (float& v : *shift) {
                            if (!cursor.readF32Le(v) || !(v >= -1.f && v <= 1.f)) return false;
                        }
                    }
                    if (!cursor.readF32Le(parsed.params.dualGrain) ||
                        !(parsed.params.dualGrain >= 0.f && parsed.params.dualGrain <= 1.f) ||
                        !cursor.readF32Le(parsed.params.dualGrainScale) ||
                        !(parsed.params.dualGrainScale > 0.f && parsed.params.dualGrainScale <= 8.f)) {
                        return false;
                    }
                }
            }
        }
    }

    if (cursor.remaining() != 0) {
        return false;
    }
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeStrokeSamples(const std::vector<StrokeSample>& samples) {
    std::vector<std::uint8_t> buf;
    buf.reserve(5 + samples.size() * kStrokeSampleBytes);
    detail::appendU8(buf, kRecordPayloadVersion);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(samples.size()));
    for (const StrokeSample& s : samples) {
        detail::appendF32Le(buf, s.x);
        detail::appendF32Le(buf, s.y);
        detail::appendF32Le(buf, s.t);
        detail::appendF32Le(buf, s.pressure);
        detail::appendF32Le(buf, s.tilt);
        detail::appendF32Le(buf, s.orientation);
    }
    return buf;
}

bool decodeStrokeSamples(const std::vector<std::uint8_t>& buf, std::vector<StrokeSample>& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    std::uint32_t count = 0;
    if (!cursor.readU8(version) || !isSupportedVersion(version) || !cursor.readU32Le(count)) {
        return false;
    }
    if (static_cast<std::size_t>(count) > cursor.remaining() / kStrokeSampleBytes) {
        return false;
    }

    std::vector<StrokeSample> parsed(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        StrokeSample& s = parsed[i];
        if (!cursor.readF32Le(s.x) ||
            !cursor.readF32Le(s.y) ||
            !cursor.readF32Le(s.t) ||
            !cursor.readF32Le(s.pressure) ||
            !cursor.readF32Le(s.tilt) ||
            !cursor.readF32Le(s.orientation)) {
            return false;
        }
        if (!isFiniteF32(s.x) || !isFiniteF32(s.y) || !isFiniteF32(s.t) ||
            !isFiniteF32(s.pressure) || !isFiniteF32(s.tilt) || !isFiniteF32(s.orientation)) {
            return false;
        }
    }
    if (cursor.remaining() != 0) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeEmptyRecordPayload() {
    return {kRecordPayloadVersion};
}

bool decodeEmptyRecordPayload(const std::vector<std::uint8_t>& buf) {
    return buf.size() == 1 && isSupportedVersion(buf[0]);
}

std::vector<std::uint8_t> encodeStrokeEnd(const StrokeEndPayload& in) {
    if (in.isEmpty()) {
        return encodeEmptyRecordPayload();
    }
    std::vector<std::uint8_t> buf;
    buf.reserve(19);
    detail::appendU8(buf, kStrokeEndVersionKinematics);
    detail::appendU32Le(buf, in.monoDurationMs);
    detail::appendU8(buf, static_cast<std::uint8_t>(in.pressureMeanMilli & 0xFFu));
    detail::appendU8(buf, static_cast<std::uint8_t>(in.pressureMeanMilli >> 8));
    detail::appendU32Le(buf, in.pressureM2Scaled);
    detail::appendU32Le(buf, in.speedMeanPxS);
    detail::appendU32Le(buf, in.interStrokePauseMs);
    return buf;
}

bool decodeStrokeEnd(const std::vector<std::uint8_t>& buf, StrokeEndPayload& out) {
    return decodeStrokeEndPayload(buf.data(), buf.size(), out);
}

namespace {
constexpr std::uint8_t kPropsMarkTag = 0x50;

void appendSettings(std::vector<std::uint8_t>& buf, const LayerSettings& s) {
    detail::appendF32Le(buf, s.opacity);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(s.blendMode));
    detail::appendU8(buf, s.flags());
}

bool readSettings(detail::ByteCursor& cursor, LayerSettings& s) {
    std::uint32_t blend = 0;
    std::uint8_t flags = 0;
    if (!cursor.readF32Le(s.opacity) || !isFiniteF32(s.opacity) || !cursor.readU32Le(blend) || !cursor.readU8(flags) ||
        (flags & ~0x07u) != 0u) {
        return false;
    }
    s.blendMode = static_cast<std::int32_t>(blend);
    s.setFlags(flags);
    return true;
}
}  // namespace

std::vector<std::uint8_t> encodePropsMark(const PropsMarkRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kPropsMarkTag);
    detail::appendU8(buf, static_cast<std::uint8_t>(in.kind));
    detail::appendU32Le(buf, in.layerId);
    if (in.kind != PropsMarkRecord::Kind::Undo) {
        appendSettings(buf, in.before);
    }
    if (in.kind == PropsMarkRecord::Kind::Redo) {
        appendSettings(buf, in.after);
    }
    return buf;
}

bool decodePropsMark(const std::vector<std::uint8_t>& buf, PropsMarkRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t tag = 0;
    std::uint8_t kind = 0;
    PropsMarkRecord parsed;
    if (!cursor.readU8(tag) || tag != kPropsMarkTag || !cursor.readU8(kind) || kind < 1u || kind > 3u ||
        !cursor.readU32Le(parsed.layerId)) {
        return false;
    }
    parsed.kind = static_cast<PropsMarkRecord::Kind>(kind);
    if (parsed.kind != PropsMarkRecord::Kind::Undo && !readSettings(cursor, parsed.before)) {
        return false;
    }
    if (parsed.kind == PropsMarkRecord::Kind::Redo && !readSettings(cursor, parsed.after)) {
        return false;
    }
    if (cursor.remaining() != 0) {
        return false;
    }
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeLayerOp(const LayerOpPayload& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(19 + in.name.size() + in.ids.size() * 4u);
    // Les opérations d'avant l'évolution 19 gardent leur version : journaux identiques octet pour octet.
    detail::appendU8(buf, isGroupOp(in.op) ? kLayerOpVersionGroups : kRecordPayloadVersion);
    detail::appendU8(buf, static_cast<std::uint8_t>(in.op));
    detail::appendU32Le(buf, in.layerId);

    switch (in.op) {
    case LayerOpKind::Add:
    case LayerOpKind::Move:
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.index));
        break;
    case LayerOpKind::Remove:
    case LayerOpKind::SetActive:
        break;
    case LayerOpKind::SetProps: {
        detail::appendF32Le(buf, in.opacity);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.blendMode));
        const std::uint8_t flags =
            (in.visible ? 1u : 0u) |
            (in.alphaLock ? 2u : 0u) |
            (in.clip ? 4u : 0u);
        detail::appendU8(buf, flags);
        break;
    }
    case LayerOpKind::RecolorFlat:
        detail::appendU8(buf, in.flatLabel);
        detail::appendU32Le(buf, in.flatFrom);
        detail::appendU32Le(buf, in.flatTo);
        break;
    case LayerOpKind::DetachRasterLink:
        break;
    case LayerOpKind::ShadePass:
        detail::appendU32Le(buf, in.newLayerId);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.shadeStepX));
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.shadeStepY));
        detail::appendU32Le(buf, in.shadeDistance);
        detail::appendU32Le(buf, in.shadeArgb);
        break;
    case LayerOpKind::DetachSheetRasterLink:
        detail::appendU8(buf, static_cast<std::uint8_t>(in.name.size()));
        buf.insert(buf.end(), in.name.begin(), in.name.end());
        break;
    case LayerOpKind::AddSheetRasterLink:
        detail::appendU32Le(buf, in.parentId);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.index));
        detail::appendU8(buf, static_cast<std::uint8_t>(in.name.size()));
        buf.insert(buf.end(), in.name.begin(), in.name.end());
        break;
    case LayerOpKind::AddRasterLink:
        detail::appendU32Le(buf, in.parentId);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.index));
        break;
    case LayerOpKind::SetRasterAffine:
        for (float value : in.rasterAffine) detail::appendF32Le(buf, value);
        break;
    case LayerOpKind::SetVisibility:
        for (const auto& [id, visible] : in.visibility) {
            detail::appendU32Le(buf, id);
            detail::appendU8(buf, visible ? 1u : 0u);
        }
        break;
    case LayerOpKind::SetMask:
        appendSelection(buf, in.mask);
        break;
    case LayerOpKind::SetName:
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.name.size()));
        buf.insert(buf.end(), in.name.begin(), in.name.end());
        break;
    case LayerOpKind::GroupAdd:
    case LayerOpKind::Reparent:
        detail::appendU32Le(buf, in.parentId);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.index));
        break;
    case LayerOpKind::Ungroup:
    case LayerOpKind::GroupRemove:
        break;
    case LayerOpKind::GroupFlatten:
        detail::appendU32Le(buf, in.newLayerId);
        break;
    case LayerOpKind::GroupWrap:
        detail::appendU32Le(buf, in.parentId);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.ids.size()));
        for (const std::uint32_t id : in.ids) {
            detail::appendU32Le(buf, id);
        }
        break;
    case LayerOpKind::MaskAdd:
        detail::appendU8(buf, in.maskMode);
        appendSelection(buf, in.mask);
        break;
    case LayerOpKind::MaskRemove:
    case LayerOpKind::MaskEnable:
    case LayerOpKind::SetRelief:
        detail::appendU8(buf, in.maskFlag ? 1u : 0u);
        break;
    case LayerOpKind::MaskInvert:
        break;
    case LayerOpKind::Duplicate:
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.ids.size()));
        for (const std::uint32_t id : in.ids) {
            detail::appendU32Le(buf, id);
        }
        break;
    }
    return buf;
}

bool decodeLayerOp(const std::vector<std::uint8_t>& buf, LayerOpPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    std::uint8_t rawOp = 0;
    std::uint32_t layerId = 0;
    if (!cursor.readU8(version) || !(isSupportedVersion(version) || version == kLayerOpVersionGroups) ||
        !cursor.readU8(rawOp) || !cursor.readU32Le(layerId)) {
        return false;
    }

    LayerOpPayload parsed{};
    parsed.layerId = layerId;

    const bool groupOp = isGroupOp(static_cast<LayerOpKind>(rawOp));
    if (groupOp != (version == kLayerOpVersionGroups)) {
        return false;
    }
    if (groupOp) {
        parsed.op = static_cast<LayerOpKind>(rawOp);
        std::uint32_t raw = 0;
        switch (parsed.op) {
        case LayerOpKind::GroupAdd:
        case LayerOpKind::Reparent:
            if (!cursor.readU32Le(parsed.parentId) || !cursor.readU32Le(raw)) {
                return false;
            }
            parsed.index = static_cast<std::int32_t>(raw);
            break;
        case LayerOpKind::GroupFlatten:
            if (!cursor.readU32Le(parsed.newLayerId)) {
                return false;
            }
            break;
        case LayerOpKind::MaskAdd:
            if (!cursor.readU8(parsed.maskMode) || parsed.maskMode > 2u || !readSelection(cursor, parsed.mask)) {
                return false;
            }
            break;
        case LayerOpKind::MaskRemove:
        case LayerOpKind::MaskEnable: {
            std::uint8_t flag = 0;
            if (!cursor.readU8(flag) || flag > 1u) {
                return false;
            }
            parsed.maskFlag = flag != 0u;
            break;
        }
        case LayerOpKind::GroupWrap:
        case LayerOpKind::Duplicate:
            if ((parsed.op == LayerOpKind::GroupWrap && !cursor.readU32Le(parsed.parentId)) || !cursor.readU32Le(raw) ||
                static_cast<std::size_t>(raw) != cursor.remaining() / 4u) {
                return false;
            }
            parsed.ids.resize(raw);
            for (std::uint32_t i = 0; i < raw; ++i) {
                if (!cursor.readU32Le(parsed.ids[i])) {
                    return false;
                }
            }
            break;
        default:
            break;
        }
        if (cursor.remaining() != 0) {
            return false;
        }
        out = std::move(parsed);
        return true;
    }

    switch (rawOp) {
    case static_cast<std::uint8_t>(LayerOpKind::Add): {
        parsed.op = LayerOpKind::Add;
        std::uint32_t rawIdx = 0;
        if (!cursor.readU32Le(rawIdx) || cursor.remaining() != 0) {
            return false;
        }
        parsed.index = static_cast<std::int32_t>(rawIdx);
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::Remove):
        parsed.op = LayerOpKind::Remove;
        if (cursor.remaining() != 0) {
            return false;
        }
        break;
    case static_cast<std::uint8_t>(LayerOpKind::SetActive):
        parsed.op = LayerOpKind::SetActive;
        if (cursor.remaining() != 0) {
            return false;
        }
        break;
    case static_cast<std::uint8_t>(LayerOpKind::SetProps): {
        parsed.op = LayerOpKind::SetProps;
        std::uint32_t rawBlend = 0;
        std::uint8_t flags = 0;
        if (!cursor.readF32Le(parsed.opacity) ||
            !cursor.readU32Le(rawBlend) ||
            !cursor.readU8(flags) ||
            cursor.remaining() != 0) {
            return false;
        }
        if ((flags & ~0x07u) != 0u || !isFiniteF32(parsed.opacity)) {
            return false;
        }
        parsed.blendMode = static_cast<std::int32_t>(rawBlend);
        parsed.visible = (flags & 1u) != 0u;
        parsed.alphaLock = (flags & 2u) != 0u;
        parsed.clip = (flags & 4u) != 0u;
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::RecolorFlat):
        parsed.op = LayerOpKind::RecolorFlat;
        if (!cursor.readU8(parsed.flatLabel) || parsed.flatLabel == 0 ||
            !cursor.readU32Le(parsed.flatFrom) || !cursor.readU32Le(parsed.flatTo) ||
            cursor.remaining() != 0) return false;
        break;
    case static_cast<std::uint8_t>(LayerOpKind::SetRelief): {
        parsed.op = LayerOpKind::SetRelief;
        std::uint8_t flag = 0;
        if (!cursor.readU8(flag) || flag > 1u || cursor.remaining() != 0) return false;
        parsed.maskFlag = flag != 0u;
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::ShadePass): {
        parsed.op = LayerOpKind::ShadePass;
        std::uint32_t stepX = 0;
        std::uint32_t stepY = 0;
        if (!cursor.readU32Le(parsed.newLayerId) || parsed.newLayerId == 0 || parsed.newLayerId > 0xFFFFu ||
            !cursor.readU32Le(stepX) || !cursor.readU32Le(stepY) || !cursor.readU32Le(parsed.shadeDistance) ||
            !cursor.readU32Le(parsed.shadeArgb) || cursor.remaining() != 0) {
            return false;
        }
        parsed.shadeStepX = static_cast<std::int32_t>(stepX);
        parsed.shadeStepY = static_cast<std::int32_t>(stepY);
        // Un pas unitaire : au-delà, la tuile ombrée lirait hors de son voisinage.
        for (const std::int32_t step : {parsed.shadeStepX, parsed.shadeStepY}) {
            if (step < -65536 || step > 65536) return false;
        }
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::DetachRasterLink):
        if (cursor.remaining() != 0) return false;
        parsed.op = LayerOpKind::DetachRasterLink;
        break;
    case static_cast<std::uint8_t>(LayerOpKind::DetachSheetRasterLink): {
        parsed.op = LayerOpKind::DetachSheetRasterLink;
        std::uint8_t length = 0;
        if (!cursor.readU8(length) || length == 0 || length > 20 || cursor.remaining() != length) return false;
        parsed.name.resize(length);
        if (!cursor.readBytes(parsed.name.data(), length) ||
            parsed.name.find_first_not_of("0123456789") != std::string::npos) return false;
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::AddSheetRasterLink): {
        parsed.op = LayerOpKind::AddSheetRasterLink;
        std::uint32_t index = 0;
        std::uint8_t length = 0;
        if (!cursor.readU32Le(parsed.parentId) || parsed.parentId == 0 || parsed.parentId > 0xFFFFu ||
            !cursor.readU32Le(index) || index > 0xFFFFu || !cursor.readU8(length) ||
            length == 0 || length > 128 || cursor.remaining() != length) return false;
        parsed.name.resize(length);
        if (!cursor.readBytes(parsed.name.data(), length) || !validLinkedSheetId(parsed.name)) return false;
        parsed.index = static_cast<std::int32_t>(index);
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::AddRasterLink): {
        parsed.op = LayerOpKind::AddRasterLink;
        std::uint32_t index = 0;
        if (!cursor.readU32Le(parsed.parentId) || !cursor.readU32Le(index) || cursor.remaining() != 0 ||
            parsed.parentId == 0 || parsed.parentId > 0xFFFFu || index > 0xFFFFu) {
            return false;
        }
        parsed.index = static_cast<std::int32_t>(index);
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::SetRasterAffine):
        parsed.op = LayerOpKind::SetRasterAffine;
        for (float& value : parsed.rasterAffine) {
            if (!cursor.readF32Le(value) || !isFiniteF32(value)) return false;
        }
        if (cursor.remaining() != 0 || !isUsableAffine(affineFromFloats(parsed.rasterAffine.data()))) {
            return false;
        }
        break;
    case static_cast<std::uint8_t>(LayerOpKind::SetVisibility): {
        parsed.op = LayerOpKind::SetVisibility;
        if (cursor.remaining() == 0 || cursor.remaining() % 5u != 0 ||
            cursor.remaining() / 5u > 65535u) {
            return false;
        }
        while (cursor.remaining() > 0) {
            std::uint32_t id = 0;
            std::uint8_t visible = 0;
            if (!cursor.readU32Le(id) || !cursor.readU8(visible) || id == 0 || visible > 1u ||
                !parsed.visibility.emplace(id, visible != 0).second) {
                return false;
            }
        }
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::Move): {
        if (version < 2u) {
            return false;
        }
        parsed.op = LayerOpKind::Move;
        std::uint32_t rawIdx = 0;
        if (!cursor.readU32Le(rawIdx) || cursor.remaining() != 0) {
            return false;
        }
        parsed.index = static_cast<std::int32_t>(rawIdx);
        break;
    }
    case static_cast<std::uint8_t>(LayerOpKind::SetMask):
        if (version < 2u || !readSelection(cursor, parsed.mask) || cursor.remaining() != 0) {
            return false;
        }
        parsed.op = LayerOpKind::SetMask;
        break;
    case static_cast<std::uint8_t>(LayerOpKind::SetName): {
        if (version < 2u) {
            return false;
        }
        parsed.op = LayerOpKind::SetName;
        std::uint32_t nameLen = 0;
        if (!cursor.readU32Le(nameLen) || cursor.remaining() != nameLen) {
            return false;
        }
        parsed.name.resize(nameLen);
        if (nameLen > 0 && !cursor.readBytes(&parsed.name[0], nameLen)) {
            return false;
        }
        break;
    }
    default:
        return false;
    }

    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeFill(const FillPayload& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(26);
    detail::appendU8(buf, in.underPx != 0      ? kFillVersionUnder
                          : in.targetMask      ? kFillVersionMask
                          : in.selection.whole ? kRecordPayloadVersion
                                               : kFillVersionSelection);
    detail::appendU32Le(buf, in.layerId);
    detail::appendF32Le(buf, in.cx);
    detail::appendF32Le(buf, in.cy);
    detail::appendU32Le(buf, in.argb);
    detail::appendF32Le(buf, in.tolerance);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.gapPx));
    detail::appendU8(buf, in.referenceAll ? 1u : 0u);
    if (in.underPx != 0) {
        detail::appendU8(buf, in.underPx);
        appendSelection(buf, in.selection);
        detail::appendU8(buf, in.targetMask ? 1u : 0u);
    } else if (in.targetMask) {
        appendSelection(buf, in.selection);
        detail::appendU8(buf, 1u);
    } else if (!in.selection.whole) {
        appendSelection(buf, in.selection);
    }
    return buf;
}

bool decodeFill(const std::vector<std::uint8_t>& buf, FillPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    if (!cursor.readU8(version) ||
        !(isSupportedVersion(version) || version == kFillVersionSelection || version == kFillVersionMask ||
          version == kFillVersionUnder)) {
        return false;
    }

    FillPayload parsed{};
    std::uint32_t rawGap = 0;
    std::uint8_t refFlag = 0;
    if (!cursor.readU32Le(parsed.layerId) ||
        !cursor.readF32Le(parsed.cx) ||
        !cursor.readF32Le(parsed.cy) ||
        !cursor.readU32Le(parsed.argb) ||
        !cursor.readF32Le(parsed.tolerance) ||
        !cursor.readU32Le(rawGap) ||
        !cursor.readU8(refFlag)) {
        return false;
    }
    if (version == kFillVersionUnder &&
        (!cursor.readU8(parsed.underPx) || parsed.underPx < 1u || parsed.underPx > 8u)) {
        return false;
    }
    if (version >= kFillVersionSelection && !readSelection(cursor, parsed.selection)) {
        return false;
    }
    if (version >= kFillVersionMask) {
        std::uint8_t target = 0;
        if (!cursor.readU8(target) || target > 1u) {
            return false;
        }
        parsed.targetMask = target != 0u;
    }
    if (cursor.remaining() != 0) {
        return false;
    }
    parsed.gapPx = static_cast<std::int32_t>(rawGap);
    if (!isFiniteF32(parsed.cx) || !isFiniteF32(parsed.cy) ||
        !isFiniteF32(parsed.tolerance) || parsed.tolerance < 0.0f || parsed.tolerance > 1.0f ||
        parsed.gapPx < 0 || refFlag > 1u) {
        return false;
    }
    parsed.referenceAll = (refFlag != 0u);
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeImport(const ImportPayload& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(14 + in.assetPath.size());
    const bool positioned = in.x >= 0 && in.y >= 0;
    detail::appendU8(buf, positioned ? 3u : kRecordPayloadVersion);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.insertIndex));
    detail::appendU8(buf, in.mode);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.assetPath.size()));
    buf.insert(buf.end(), in.assetPath.begin(), in.assetPath.end());
    if (positioned) {
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.x));
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.y));
    }
    return buf;
}

bool decodeImport(const std::vector<std::uint8_t>& buf, ImportPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    if (!cursor.readU8(version) || !(isSupportedVersion(version) || version == 3u)) {
        return false;
    }

    ImportPayload parsed{};
    std::uint32_t rawIdx = 0;
    std::uint32_t pathLen = 0;
    if (!cursor.readU32Le(parsed.layerId) ||
        !cursor.readU32Le(rawIdx) ||
        !cursor.readU8(parsed.mode) ||
        !cursor.readU32Le(pathLen) ||
        cursor.remaining() != static_cast<std::size_t>(pathLen) + (version == 3u ? 8u : 0u)) {
        return false;
    }
    parsed.insertIndex = static_cast<std::int32_t>(rawIdx);
    if (parsed.mode > 1u || pathLen == 0u || parsed.insertIndex < 0) {
        return false;
    }
    parsed.assetPath.resize(pathLen);
    if (!cursor.readBytes(&parsed.assetPath[0], pathLen)) {
        return false;
    }
    if (version == 3u) {
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        if (!cursor.readU32Le(x) || !cursor.readU32Le(y) ||
            x > 65535u || y > 65535u) {
            return false;
        }
        parsed.x = static_cast<int>(x);
        parsed.y = static_cast<int>(y);
    }
    out = std::move(parsed);
    return true;
}

namespace {

void appendSelection(std::vector<std::uint8_t>& buf, const SelectionDesc& sel) {
    if (sel.whole) {
        detail::appendU8(buf, 1u);
        return;
    }
    // 0 net, 2 adouci, 3 dilaté / érodé, 4 adouci et dilaté / érodé (1 = tout, ci-dessus).
    const bool feather = sel.featherPx > 0.0f;
    const bool expand = sel.expandPx != 0.0f;
    detail::appendU8(buf, feather ? (expand ? 4u : 2u) : (expand ? 3u : 0u));
    if (feather) {
        detail::appendF32Le(buf, sel.featherPx);
    }
    if (expand) {
        detail::appendF32Le(buf, sel.expandPx);
    }
    detail::appendU8(buf, sel.invert ? 1u : 0u);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(sel.polys.size()));
    for (const auto& p : sel.polys) {
        detail::appendU8(buf, p.mode);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(p.xy.size() / 2u));
        for (float v : p.xy) {
            detail::appendF32Le(buf, v);
        }
    }
}

bool readSelection(detail::ByteCursor& cursor, SelectionDesc& out) {
    SelectionDesc sel;
    std::uint8_t whole = 0;
    if (!cursor.readU8(whole) || whole > 4u) {
        return false;
    }
    sel.whole = (whole == 1u);
    if (!sel.whole) {
        if (whole == 2u || whole == 4u) {
            if (!cursor.readF32Le(sel.featherPx) || !std::isfinite(sel.featherPx) || sel.featherPx < 0.0f) {
                return false;
            }
        }
        if (whole == 3u || whole == 4u) {
            if (!cursor.readF32Le(sel.expandPx) || !std::isfinite(sel.expandPx) || std::fabs(sel.expandPx) > 20.0f) {
                return false;
            }
        }
        std::uint8_t inv = 0;
        std::uint32_t count = 0;
        if (!cursor.readU8(inv) || inv > 1u || !cursor.readU32Le(count) || count > kSelectionMaxPolygons) {
            return false;
        }
        sel.invert = (inv != 0u);
        std::size_t total = 0;
        sel.polys.resize(count);
        for (auto& p : sel.polys) {
            std::uint32_t n = 0;
            if (!cursor.readU8(p.mode) ||
                (p.mode != kSelectionModeAdd && p.mode != kSelectionModeSubtract) ||
                !cursor.readU32Le(n) || n < 3u || n > kSelectionMaxPoints - total ||
                static_cast<std::size_t>(n) > cursor.remaining() / 8u) {
                return false;
            }
            total += n;
            p.xy.resize(static_cast<std::size_t>(n) * 2u);
            for (float& v : p.xy) {
                if (!cursor.readF32Le(v) || !std::isfinite(v)) {
                    return false;
                }
            }
        }
    }
    out = std::move(sel);
    return true;
}

} // namespace

std::vector<std::uint8_t> encodeNamedSelection(const SelectionDesc& selection) {
    std::vector<std::uint8_t> bytes{1u};
    appendSelection(bytes, selection);
    return bytes;
}

bool decodeNamedSelection(const std::vector<std::uint8_t>& bytes, SelectionDesc& selection) {
    detail::ByteCursor cursor(bytes.data(), bytes.size());
    std::uint8_t version = 0;
    SelectionDesc parsed;
    if (!cursor.readU8(version) || version != 1u || !readSelection(cursor, parsed) ||
        cursor.remaining() != 0 || parsed.whole) {
        return false;
    }
    selection = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeSelectionErase(const SelectionEraseRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, in.targetMask ? kSelectionRecordVersionMask : kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    appendSelection(buf, in.selection);
    if (in.targetMask) {
        detail::appendU8(buf, 1u);
    }
    return buf;
}

bool decodeSelectionErase(const std::vector<std::uint8_t>& buf, SelectionEraseRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    SelectionEraseRecord parsed;
    if (!cursor.readU8(version) || (version != kSelectionRecordVersion && version != kSelectionRecordVersionMask) ||
        !cursor.readU32Le(parsed.layerId) || !readSelection(cursor, parsed.selection)) {
        return false;
    }
    if (version == kSelectionRecordVersionMask) {
        std::uint8_t target = 0;
        if (!cursor.readU8(target) || target > 1u) {
            return false;
        }
        parsed.targetMask = target != 0u;
    }
    if (cursor.remaining() != 0) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeSelectionToLayer(const SelectionToLayerRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU32Le(buf, in.newLayerId);
    detail::appendU8(buf, in.cut ? 1u : 0u);
    appendSelection(buf, in.selection);
    return buf;
}

bool decodeSelectionToLayer(const std::vector<std::uint8_t>& buf, SelectionToLayerRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    std::uint8_t cut = 0;
    SelectionToLayerRecord parsed;
    if (!cursor.readU8(version) || version != kSelectionRecordVersion || !cursor.readU32Le(parsed.layerId) ||
        !cursor.readU32Le(parsed.newLayerId) || !cursor.readU8(cut) || cut > 1u ||
        !readSelection(cursor, parsed.selection) || cursor.remaining() != 0) {
        return false;
    }
    parsed.cut = (cut != 0u);
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeTransform(const TransformRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, in.withMask ? kSelectionRecordVersionMask : kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    for (float v : in.m) {
        detail::appendF32Le(buf, v);
    }
    appendSelection(buf, in.selection);
    if (in.withMask) {
        detail::appendU8(buf, 1u);
    }
    return buf;
}

bool decodeTransform(const std::vector<std::uint8_t>& buf, TransformRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    TransformRecord parsed;
    if (!cursor.readU8(version) || (version != kSelectionRecordVersion && version != kSelectionRecordVersionMask) ||
        !cursor.readU32Le(parsed.layerId)) {
        return false;
    }
    for (float& v : parsed.m) {
        if (!cursor.readF32Le(v) || !std::isfinite(v)) {
            return false;
        }
    }
    if (!readSelection(cursor, parsed.selection)) {
        return false;
    }
    if (version == kSelectionRecordVersionMask) {
        std::uint8_t flag = 0;
        if (!cursor.readU8(flag) || flag > 1u) {
            return false;
        }
        parsed.withMask = flag != 0u;
    }
    if (cursor.remaining() != 0) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

namespace {

void appendTilePatches(std::vector<std::uint8_t>& buf, const std::vector<TilePatchEntry>& tiles) {
    detail::appendU32Le(buf, static_cast<std::uint32_t>(tiles.size()));
    for (const auto& t : tiles) {
        detail::appendU32Le(buf, t.tx);
        detail::appendU32Le(buf, t.ty);
        detail::appendU8(buf, t.kind);
        detail::appendU32Le(buf, t.uniform);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(t.data.size()));
        if (!t.data.empty()) {
            buf.insert(buf.end(), t.data.begin(), t.data.end());
        }
    }
}

bool readTilePatches(detail::ByteCursor& cursor, std::vector<TilePatchEntry>& out) {
    std::uint32_t count = 0;
    if (!cursor.readU32Le(count) || count > 4096u) {
        return false;
    }
    out.resize(count);
    for (auto& t : out) {
        std::uint32_t ux = 0, uy = 0, dataLen = 0;
        if (!cursor.readU32Le(ux) || !cursor.readU32Le(uy) ||
            ux > 0xFFFFu || uy > 0xFFFFu ||
            !cursor.readU8(t.kind) || t.kind > 3u ||
            !cursor.readU32Le(t.uniform) ||
            !cursor.readU32Le(dataLen) || dataLen > cursor.remaining()) {
            return false;
        }
        t.tx = static_cast<std::uint16_t>(ux);
        t.ty = static_cast<std::uint16_t>(uy);
        t.data.resize(dataLen);
        if (dataLen > 0u && !cursor.readBytes(t.data.data(), dataLen)) {
            return false;
        }
    }
    return true;
}

} // namespace

constexpr std::uint8_t kAttenuationRecordVersion = 2;

std::vector<std::uint8_t> encodeSelectiveUndo(const SelectiveUndoRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, in.keep > 0.f ? kAttenuationRecordVersion : kSelectionRecordVersion);
    detail::appendU32Le(buf, in.targetStep);
    detail::appendU32Le(buf, in.layerId);
    if (in.keep > 0.f) detail::appendF32Le(buf, in.keep);
    appendTilePatches(buf, in.tiles);
    return buf;
}

bool decodeSelectiveUndo(const std::vector<std::uint8_t>& buf, SelectiveUndoRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    SelectiveUndoRecord parsed;
    if (!cursor.readU8(v) || (v != kSelectionRecordVersion && v != kAttenuationRecordVersion) ||
        !cursor.readU32Le(parsed.targetStep) || !cursor.readU32Le(parsed.layerId) ||
        (v == kAttenuationRecordVersion &&
         (!cursor.readF32Le(parsed.keep) || !(parsed.keep > 0.f && parsed.keep < 1.f))) ||
        !readTilePatches(cursor, parsed.tiles) || cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeForkLayer(const ForkLayerRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, in.external ? std::uint8_t{2} : kSelectionRecordVersion);
    detail::appendU32Le(buf, in.step);
    detail::appendU32Le(buf, in.sourceLayerId);
    detail::appendU32Le(buf, in.newLayerId);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.insertIndex));
    detail::appendF32Le(buf, in.opacity);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.blendMode));
    detail::appendU8(buf, in.flags);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.name.size()));
    buf.insert(buf.end(), in.name.begin(), in.name.end());
    appendTilePatches(buf, in.tiles);
    return buf;
}

bool decodeForkLayer(const std::vector<std::uint8_t>& buf, ForkLayerRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    std::uint32_t idx = 0, bm = 0, nameLen = 0;
    ForkLayerRecord parsed;
    if (!cursor.readU8(v) || (v != kSelectionRecordVersion && v != 2u) ||
        !cursor.readU32Le(parsed.step) || !cursor.readU32Le(parsed.sourceLayerId) ||
        !cursor.readU32Le(parsed.newLayerId) || !cursor.readU32Le(idx) ||
        !cursor.readF32Le(parsed.opacity) || !std::isfinite(parsed.opacity) ||
        !cursor.readU32Le(bm) || !cursor.readU8(parsed.flags) ||
        !cursor.readU32Le(nameLen) || nameLen > kMaxForkLayerNameBytes || nameLen > cursor.remaining()) {
        return false;
    }
    parsed.insertIndex = static_cast<std::int32_t>(idx);
    parsed.blendMode = static_cast<std::int32_t>(bm);
    parsed.name.resize(nameLen);
    if (nameLen > 0u && !cursor.readBytes(&parsed.name[0], nameLen)) {
        return false;
    }
    if (!readTilePatches(cursor, parsed.tiles) || cursor.remaining() != 0u) {
        return false;
    }
    parsed.external = v == 2u;
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeLayerExtra(const LayerExtraRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU8(buf, in.op);
    detail::appendU32Le(buf, in.layerId);
    return buf;
}

bool decodeLayerExtra(const std::vector<std::uint8_t>& buf, LayerExtraRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    LayerExtraRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU8(parsed.op) || !cursor.readU32Le(parsed.layerId) ||
        cursor.remaining() != 0u) {
        return false;
    }
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeAdjustColor(const AdjustColorRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    detail::appendF32Le(buf, in.hueDeg);
    detail::appendF32Le(buf, in.saturation);
    detail::appendF32Le(buf, in.lightness);
    detail::appendF32Le(buf, in.contrast);
    detail::appendF32Le(buf, in.blurPx);
    appendSelection(buf, in.selection);
    return buf;
}

bool decodeAdjustColor(const std::vector<std::uint8_t>& buf, AdjustColorRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    AdjustColorRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU32Le(parsed.layerId) ||
        !cursor.readF32Le(parsed.hueDeg) || !cursor.readF32Le(parsed.saturation) ||
        !cursor.readF32Le(parsed.lightness) || !cursor.readF32Le(parsed.contrast) ||
        !cursor.readF32Le(parsed.blurPx) ||
        !readSelection(cursor, parsed.selection) || cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeGradient(const GradientRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    detail::appendF32Le(buf, in.x0);
    detail::appendF32Le(buf, in.y0);
    detail::appendF32Le(buf, in.x1);
    detail::appendF32Le(buf, in.y1);
    detail::appendU32Le(buf, in.color0);
    detail::appendU32Le(buf, in.color1);
    detail::appendU8(buf, in.type);
    appendSelection(buf, in.selection);
    return buf;
}

bool decodeGradient(const std::vector<std::uint8_t>& buf, GradientRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    GradientRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU32Le(parsed.layerId) ||
        !cursor.readF32Le(parsed.x0) || !cursor.readF32Le(parsed.y0) ||
        !cursor.readF32Le(parsed.x1) || !cursor.readF32Le(parsed.y1) ||
        !cursor.readU32Le(parsed.color0) || !cursor.readU32Le(parsed.color1) ||
        !cursor.readU8(parsed.type) ||
        !readSelection(cursor, parsed.selection) || cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodePattern(const PatternRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU8(buf, in.patternId);
    detail::appendF32Le(buf, in.scale);
    detail::appendF32Le(buf, in.angleDeg);
    detail::appendU32Le(buf, in.argb);
    appendSelection(buf, in.selection);
    return buf;
}

bool decodePattern(const std::vector<std::uint8_t>& buf, PatternRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    PatternRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU32Le(parsed.layerId) || !cursor.readU8(parsed.patternId) ||
        !cursor.readF32Le(parsed.scale) || !cursor.readF32Le(parsed.angleDeg) ||
        !cursor.readU32Le(parsed.argb) ||
        !readSelection(cursor, parsed.selection) || cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeTransformMesh(const TransformMeshRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, in.withMask ? kSelectionRecordVersionMask : kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    for (float v : in.xy) {
        detail::appendF32Le(buf, v);
    }
    appendSelection(buf, in.selection);
    if (in.withMask) {
        detail::appendU8(buf, 1u);
    }
    return buf;
}

bool decodeTransformMesh(const std::vector<std::uint8_t>& buf, TransformMeshRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    TransformMeshRecord parsed;
    if (!cursor.readU8(v) || (v != kSelectionRecordVersion && v != kSelectionRecordVersionMask) ||
        !cursor.readU32Le(parsed.layerId)) {
        return false;
    }
    for (float& val : parsed.xy) {
        if (!cursor.readF32Le(val) || !std::isfinite(val)) {
            return false;
        }
    }
    if (!readSelection(cursor, parsed.selection)) {
        return false;
    }
    if (v == kSelectionRecordVersionMask) {
        std::uint8_t flag = 0;
        if (!cursor.readU8(flag) || flag > 1u) {
            return false;
        }
        parsed.withMask = flag != 0u;
    }
    if (cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeText(const TextRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.x0));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.y0));
    detail::appendU32Le(buf, in.w);
    detail::appendU32Le(buf, in.h);
    detail::appendU32Le(buf, in.argb);
    detail::appendU32Le(buf, in.rawBytes);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.lz4Alpha.size()));
    buf.insert(buf.end(), in.lz4Alpha.begin(), in.lz4Alpha.end());
    appendSelection(buf, in.selection);
    return buf;
}

bool decodeText(const std::vector<std::uint8_t>& buf, TextRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    std::uint32_t ux0 = 0, uy0 = 0, compLen = 0;
    TextRecord parsed;
    if (!cursor.readU8(version) || version != kSelectionRecordVersion ||
        !cursor.readU32Le(parsed.layerId) ||
        !cursor.readU32Le(ux0) || !cursor.readU32Le(uy0) ||
        !cursor.readU32Le(parsed.w) || !cursor.readU32Le(parsed.h) ||
        !cursor.readU32Le(parsed.argb) || !cursor.readU32Le(parsed.rawBytes) ||
        !cursor.readU32Le(compLen) || compLen > cursor.remaining()) {
        return false;
    }
    parsed.x0 = static_cast<std::int32_t>(ux0);
    parsed.y0 = static_cast<std::int32_t>(uy0);
    if (static_cast<std::uint64_t>(parsed.w) * parsed.h != parsed.rawBytes ||
        parsed.rawBytes > (64u * 1024u * 1024u)) {
        return false;
    }
    parsed.lz4Alpha.resize(compLen);
    if (compLen > 0u && !cursor.readBytes(parsed.lz4Alpha.data(), compLen)) {
        return false;
    }
    if (!readSelection(cursor, parsed.selection) || cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeLiquify(const LiquifyRecord& in) {
    std::vector<std::uint8_t> buf;
    const std::uint8_t version = !in.pressure.empty() ? 3u : in.refTiles.empty() ? kSelectionRecordVersion : 2u;
    detail::appendU8(buf, version);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU8(buf, in.mode);
    detail::appendF32Le(buf, in.radiusPx);
    detail::appendF32Le(buf, in.strength);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.xy.size() / 2u));
    for (float v : in.xy) {
        detail::appendF32Le(buf, v);
    }
    appendSelection(buf, in.selection);
    if (version >= 2u) {
        appendTilePatches(buf, in.refTiles);
    }
    for (float v : in.pressure) {
        detail::appendF32Le(buf, v);
    }
    return buf;
}

bool decodeLiquify(const std::vector<std::uint8_t>& buf, LiquifyRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    std::uint32_t count = 0;
    LiquifyRecord parsed;
    if (!cursor.readU8(version) || (version != kSelectionRecordVersion && version != 2u && version != 3u) ||
        !cursor.readU32Le(parsed.layerId) ||
        !cursor.readU8(parsed.mode) || parsed.mode > 4u ||
        !cursor.readF32Le(parsed.radiusPx) || !std::isfinite(parsed.radiusPx) || parsed.radiusPx <= 0.0f ||
        !cursor.readF32Le(parsed.strength) || !std::isfinite(parsed.strength) ||
        !cursor.readU32Le(count) || count == 0u || count > 20000u ||
        static_cast<std::size_t>(count) > cursor.remaining() / 8u) {
        return false;
    }
    parsed.xy.resize(static_cast<std::size_t>(count) * 2u);
    for (float& v : parsed.xy) {
        if (!cursor.readF32Le(v) || !std::isfinite(v)) {
            return false;
        }
    }
    if (!readSelection(cursor, parsed.selection)) {
        return false;
    }
    if (version >= 2u && !readTilePatches(cursor, parsed.refTiles)) {
        return false;
    }
    if (version == 3u) {
        parsed.pressure.resize(count);
        for (float& v : parsed.pressure) {
            if (!cursor.readF32Le(v) || !(v >= 0.0f && v <= 1.0f)) {
                return false;
            }
        }
    }
    if (cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

namespace {

void appendAdjustV2Body(std::vector<std::uint8_t>& buf, const AdjustV2Record& in) {
    detail::appendU32Le(buf, in.layerId);
    detail::appendF32Le(buf, in.hueDeg);
    detail::appendF32Le(buf, in.saturation);
    detail::appendF32Le(buf, in.lightness);
    detail::appendF32Le(buf, in.contrast);
    detail::appendF32Le(buf, in.blurPx);
    buf.insert(buf.end(), in.curvesLuma.begin(), in.curvesLuma.end());
    buf.insert(buf.end(), in.curvesR.begin(), in.curvesR.end());
    buf.insert(buf.end(), in.curvesG.begin(), in.curvesG.end());
    buf.insert(buf.end(), in.curvesB.begin(), in.curvesB.end());
    for (float v : in.balShadows) {
        detail::appendF32Le(buf, v);
    }
    for (float v : in.balMidtones) {
        detail::appendF32Le(buf, v);
    }
    for (float v : in.balHighlights) {
        detail::appendF32Le(buf, v);
    }
    detail::appendU8(buf, in.gradientMapEnabled ? 1u : 0u);
    detail::appendU32Le(buf, in.gradColor0);
    detail::appendU32Le(buf, in.gradColor1);
    detail::appendF32Le(buf, in.motionBlurPx);
    detail::appendF32Le(buf, in.motionAngleDeg);
    detail::appendF32Le(buf, in.radialBlurPx);
    detail::appendF32Le(buf, in.radialCx);
    detail::appendF32Le(buf, in.radialCy);
    detail::appendF32Le(buf, in.sharpenAmount);
    detail::appendF32Le(buf, in.grainAmount);
    detail::appendF32Le(buf, in.halftonePx);
    appendSelection(buf, in.selection);
}

bool readAdjustV2Body(detail::ByteCursor& cursor, AdjustV2Record& parsed) {
    if (!cursor.readU32Le(parsed.layerId) ||
        !cursor.readF32Le(parsed.hueDeg) || !isFiniteF32(parsed.hueDeg) ||
        !cursor.readF32Le(parsed.saturation) || !isFiniteF32(parsed.saturation) ||
        !cursor.readF32Le(parsed.lightness) || !isFiniteF32(parsed.lightness) ||
        !cursor.readF32Le(parsed.contrast) || !isFiniteF32(parsed.contrast) ||
        !cursor.readF32Le(parsed.blurPx) || !isFiniteF32(parsed.blurPx) ||
        !cursor.readBytes(parsed.curvesLuma.data(), parsed.curvesLuma.size()) ||
        !cursor.readBytes(parsed.curvesR.data(), parsed.curvesR.size()) ||
        !cursor.readBytes(parsed.curvesG.data(), parsed.curvesG.size()) ||
        !cursor.readBytes(parsed.curvesB.data(), parsed.curvesB.size())) {
        return false;
    }
    for (float& v : parsed.balShadows) {
        if (!cursor.readF32Le(v) || !isFiniteF32(v)) {
            return false;
        }
    }
    for (float& v : parsed.balMidtones) {
        if (!cursor.readF32Le(v) || !isFiniteF32(v)) {
            return false;
        }
    }
    for (float& v : parsed.balHighlights) {
        if (!cursor.readF32Le(v) || !isFiniteF32(v)) {
            return false;
        }
    }
    std::uint8_t gradFlag = 0;
    if (!cursor.readU8(gradFlag) || gradFlag > 1u ||
        !cursor.readU32Le(parsed.gradColor0) ||
        !cursor.readU32Le(parsed.gradColor1) ||
        !cursor.readF32Le(parsed.motionBlurPx) || !isFiniteF32(parsed.motionBlurPx) ||
        !cursor.readF32Le(parsed.motionAngleDeg) || !isFiniteF32(parsed.motionAngleDeg) ||
        !cursor.readF32Le(parsed.radialBlurPx) || !isFiniteF32(parsed.radialBlurPx) ||
        !cursor.readF32Le(parsed.radialCx) || !isFiniteF32(parsed.radialCx) ||
        !cursor.readF32Le(parsed.radialCy) || !isFiniteF32(parsed.radialCy) ||
        !cursor.readF32Le(parsed.sharpenAmount) || !isFiniteF32(parsed.sharpenAmount) ||
        !cursor.readF32Le(parsed.grainAmount) || !isFiniteF32(parsed.grainAmount) ||
        !cursor.readF32Le(parsed.halftonePx) || !isFiniteF32(parsed.halftonePx) ||
        !readSelection(cursor, parsed.selection)) {
        return false;
    }
    parsed.gradientMapEnabled = gradFlag != 0u;
    return true;
}

} // namespace

std::vector<std::uint8_t> encodeAdjustV2(const AdjustV2Record& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(1120);
    detail::appendU8(buf, kSelectionRecordVersion);
    appendAdjustV2Body(buf, in);
    return buf;
}

bool decodeAdjustV2(const std::vector<std::uint8_t>& buf, AdjustV2Record& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    AdjustV2Record parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !readAdjustV2Body(cursor, parsed) || cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeTextLayer(const TextLayerRecord& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(46 + in.fontId.size() + in.utf8Text.size());
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU8(buf, in.op);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU32Le(buf, in.parentId);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.indexInParent));
    detail::appendF32Le(buf, in.x);
    detail::appendF32Le(buf, in.y);
    detail::appendF32Le(buf, in.fontPx);
    detail::appendF32Le(buf, in.angleDeg);
    detail::appendU32Le(buf, in.argb);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.align));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.fontId.size()));
    buf.insert(buf.end(), in.fontId.begin(), in.fontId.end());
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.utf8Text.size()));
    buf.insert(buf.end(), in.utf8Text.begin(), in.utf8Text.end());
    // Absent quand il vaut zéro : un journal sans espacement reste identique octet pour octet.
    if (in.letterSpacing != 0.0f) {
        detail::appendF32Le(buf, in.letterSpacing);
    }
    return buf;
}

bool decodeTextLayer(const std::vector<std::uint8_t>& buf, TextLayerRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    std::uint32_t rawIndex = 0, rawAlign = 0, fontLen = 0, textLen = 0;
    TextLayerRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU8(parsed.op) || (parsed.op != 1u && parsed.op != 2u) ||
        !cursor.readU32Le(parsed.layerId) ||
        !cursor.readU32Le(parsed.parentId) ||
        !cursor.readU32Le(rawIndex) ||
        !cursor.readF32Le(parsed.x) || !isFiniteF32(parsed.x) ||
        !cursor.readF32Le(parsed.y) || !isFiniteF32(parsed.y) ||
        !cursor.readF32Le(parsed.fontPx) || !isFiniteF32(parsed.fontPx) || parsed.fontPx <= 0.0f ||
        !cursor.readF32Le(parsed.angleDeg) || !isFiniteF32(parsed.angleDeg) ||
        !cursor.readU32Le(parsed.argb) ||
        !cursor.readU32Le(rawAlign) ||
        !cursor.readU32Le(fontLen) || fontLen > cursor.remaining()) {
        return false;
    }
    parsed.indexInParent = static_cast<std::int32_t>(rawIndex);
    parsed.align = static_cast<std::int32_t>(rawAlign);
    parsed.fontId.resize(fontLen);
    if (fontLen > 0u && !cursor.readBytes(reinterpret_cast<std::uint8_t*>(parsed.fontId.data()), fontLen)) {
        return false;
    }
    if (!cursor.readU32Le(textLen) || textLen > cursor.remaining()) {
        return false;
    }
    parsed.utf8Text.resize(textLen);
    if (textLen > 0u && !cursor.readBytes(reinterpret_cast<std::uint8_t*>(parsed.utf8Text.data()), textLen)) {
        return false;
    }
    if (cursor.remaining() == 4u &&
        (!cursor.readF32Le(parsed.letterSpacing) || !isFiniteF32(parsed.letterSpacing) ||
         parsed.letterSpacing < kMinLetterSpacing || parsed.letterSpacing > kMaxLetterSpacing)) {
        return false;
    }
    if (cursor.remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeCanvasOp(const CanvasOpRecord& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(30);
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU8(buf, in.op);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.x));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.y));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.width));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.height));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.anchor));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.resample));
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.transformOp));
    return buf;
}

bool decodeCanvasOp(const std::vector<std::uint8_t>& buf, CanvasOpRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    std::uint32_t ux = 0, uy = 0, uw = 0, uh = 0, uanchor = 0, uresample = 0, utransform = 0;
    CanvasOpRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU8(parsed.op) || parsed.op < 1u || parsed.op > 3u ||
        !cursor.readU32Le(ux) || !cursor.readU32Le(uy) ||
        !cursor.readU32Le(uw) || !cursor.readU32Le(uh) ||
        !cursor.readU32Le(uanchor) || !cursor.readU32Le(uresample) ||
        !cursor.readU32Le(utransform) || cursor.remaining() != 0u) {
        return false;
    }
    parsed.x = static_cast<std::int32_t>(ux);
    parsed.y = static_cast<std::int32_t>(uy);
    parsed.width = static_cast<std::int32_t>(uw);
    parsed.height = static_cast<std::int32_t>(uh);
    parsed.anchor = static_cast<std::int32_t>(uanchor);
    parsed.resample = static_cast<std::int32_t>(uresample);
    parsed.transformOp = static_cast<std::int32_t>(utransform);
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeCloneSource(const CloneSourceRecord& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(15);
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU8(buf, in.active ? 1u : 0u);
    detail::appendF32Le(buf, in.srcX);
    detail::appendF32Le(buf, in.srcY);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.layerId));
    detail::appendU8(buf, in.aligned ? 1u : 0u);
    return buf;
}

bool decodeCloneSource(const std::vector<std::uint8_t>& buf, CloneSourceRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0, activeFlag = 0, alignedFlag = 0;
    std::uint32_t rawLayer = 0;
    CloneSourceRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU8(activeFlag) || activeFlag > 1u ||
        !cursor.readF32Le(parsed.srcX) || !isFiniteF32(parsed.srcX) ||
        !cursor.readF32Le(parsed.srcY) || !isFiniteF32(parsed.srcY) ||
        !cursor.readU32Le(rawLayer) ||
        !cursor.readU8(alignedFlag) || alignedFlag > 1u ||
        cursor.remaining() != 0u) {
        return false;
    }
    parsed.active = activeFlag != 0u;
    parsed.layerId = static_cast<std::int32_t>(rawLayer);
    parsed.aligned = alignedFlag != 0u;
    out = parsed;
    return true;
}

std::vector<std::uint8_t> encodeAdjustLayer(const AdjustLayerRecord& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(1134);
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU8(buf, in.op);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU32Le(buf, in.parentId);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.indexInParent));
    appendAdjustV2Body(buf, in.adjust);
    return buf;
}

bool decodeAdjustLayer(const std::vector<std::uint8_t>& buf, AdjustLayerRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t v = 0;
    std::uint32_t rawIndex = 0;
    AdjustLayerRecord parsed;
    if (!cursor.readU8(v) || v != kSelectionRecordVersion ||
        !cursor.readU8(parsed.op) || (parsed.op != 1u && parsed.op != 2u) ||
        !cursor.readU32Le(parsed.layerId) ||
        !cursor.readU32Le(parsed.parentId) ||
        !cursor.readU32Le(rawIndex) ||
        !readAdjustV2Body(cursor, parsed.adjust) || cursor.remaining() != 0u) {
        return false;
    }
    parsed.indexInParent = static_cast<std::int32_t>(rawIndex);
    out = std::move(parsed);
    return true;
}

std::vector<std::uint8_t> encodeVectorOp(const VectorOpRecord& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(64u);
    vector_io::appendU8(buf, kSelectionRecordVersion);
    vector_io::appendU8(buf, in.op);
    vector_io::appendU32Le(buf, in.layerId);
    vector_io::appendU32Le(buf, in.parentId);
    vector_io::appendU32Le(buf, static_cast<std::uint32_t>(in.indexInParent));
    vector_io::appendU32Le(buf, static_cast<std::uint32_t>(in.pathIndex));
    vector_io::appendF32Le(buf, in.dx);
    vector_io::appendF32Le(buf, in.dy);
    if (in.op == 2u || in.op == 3u) {
        vector_io::appendPath(buf, in.path);
    } else if (in.op == 7u) {
        vector_io::appendLayerData(buf, in.layerData);
    } else if (in.op == 8u) {
        vector_io::appendU32Le(buf, static_cast<std::uint32_t>(in.pieces.size()));
        for (const VectorPath& piece : in.pieces) vector_io::appendPath(buf, piece);
    }
    return buf;
}

bool decodeVectorOp(const std::vector<std::uint8_t>& buf, VectorOpRecord& out) {
    const std::uint8_t* cur = buf.data();
    std::size_t rem = buf.size();
    std::uint8_t v = 0;
    std::uint32_t rawParentIdx = 0;
    std::uint32_t rawPathIdx = 0;
    VectorOpRecord parsed;
    if (!vector_io::readU8(cur, rem, v) || v != kSelectionRecordVersion ||
        !vector_io::readU8(cur, rem, parsed.op) || parsed.op < 1u || parsed.op > 8u ||
        !vector_io::readU32Le(cur, rem, parsed.layerId) ||
        !vector_io::readU32Le(cur, rem, parsed.parentId) ||
        !vector_io::readU32Le(cur, rem, rawParentIdx) ||
        !vector_io::readU32Le(cur, rem, rawPathIdx) ||
        !vector_io::readF32Le(cur, rem, parsed.dx) ||
        !vector_io::readF32Le(cur, rem, parsed.dy)) {
        return false;
    }
    parsed.indexInParent = static_cast<std::int32_t>(rawParentIdx);
    parsed.pathIndex = static_cast<std::int32_t>(rawPathIdx);
    if (parsed.op == 2u || parsed.op == 3u) {
        if (!vector_io::readPath(cur, rem, parsed.path)) return false;
    } else if (parsed.op == 7u) {
        if (!vector_io::readLayerData(cur, rem, parsed.layerData)) return false;
    } else if (parsed.op == 8u) {
        std::uint32_t count = 0;
        if (!vector_io::readU32Le(cur, rem, count) || count > kMaxVectorPathsPerLayer) return false;
        for (std::uint32_t i = 0; i < count; ++i) {
            VectorPath piece;
            if (!vector_io::readPath(cur, rem, piece)) return false;
            parsed.pieces.push_back(std::move(piece));
        }
    }
    if (rem != 0u) return false;
    out = std::move(parsed);
    return true;
}

} // namespace esquisse
