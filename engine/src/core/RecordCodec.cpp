#include "core/RecordCodec.hpp"

#include "doc/posix_io.hpp"

#include <algorithm>
#include <cmath>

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

void appendSelection(std::vector<std::uint8_t>& buf, const SelectionDesc& sel);
bool readSelection(detail::ByteCursor& cursor, SelectionDesc& out);

bool isSupportedVersion(std::uint8_t v) noexcept {
    return v == kRecordPayloadVersionV1 || v == kRecordPayloadVersion;
}

} // namespace

std::vector<std::uint8_t> encodeStrokeBegin(const StrokeBeginPayload& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(98);
    detail::appendU8(buf, in.selection.whole ? kStrokeBeginVersion : kStrokeBeginVersionSelection);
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
    if (!in.selection.whole) {
        appendSelection(buf, in.selection);
    }
    return buf;
}

bool decodeStrokeBegin(const std::vector<std::uint8_t>& buf, StrokeBeginPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    if (!cursor.readU8(version) || !(isSupportedVersion(version) || version == kStrokeBeginVersionV3 ||
                                                                   version == kStrokeBeginVersionV4 || version == kStrokeBeginVersion ||
                                                                   version == kStrokeBeginVersionSelection)) {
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
    if (version >= kStrokeBeginVersionSelection) {
        if (!readSelection(cursor, parsed.selection)) {
            return false;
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

std::vector<std::uint8_t> encodeLayerOp(const LayerOpPayload& in) {
    std::vector<std::uint8_t> buf;
    buf.reserve(15 + in.name.size());
    detail::appendU8(buf, kRecordPayloadVersion);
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
    case LayerOpKind::SetName:
        detail::appendU32Le(buf, static_cast<std::uint32_t>(in.name.size()));
        buf.insert(buf.end(), in.name.begin(), in.name.end());
        break;
    }
    return buf;
}

bool decodeLayerOp(const std::vector<std::uint8_t>& buf, LayerOpPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    std::uint8_t rawOp = 0;
    std::uint32_t layerId = 0;
    if (!cursor.readU8(version) || !isSupportedVersion(version) ||
        !cursor.readU8(rawOp) || !cursor.readU32Le(layerId)) {
        return false;
    }

    LayerOpPayload parsed{};
    parsed.layerId = layerId;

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
    detail::appendU8(buf, in.selection.whole ? kRecordPayloadVersion : kFillVersionSelection);
    detail::appendU32Le(buf, in.layerId);
    detail::appendF32Le(buf, in.cx);
    detail::appendF32Le(buf, in.cy);
    detail::appendU32Le(buf, in.argb);
    detail::appendF32Le(buf, in.tolerance);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.gapPx));
    detail::appendU8(buf, in.referenceAll ? 1u : 0u);
    if (!in.selection.whole) {
        appendSelection(buf, in.selection);
    }
    return buf;
}

bool decodeFill(const std::vector<std::uint8_t>& buf, FillPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    if (!cursor.readU8(version) || !(isSupportedVersion(version) || version == kFillVersionSelection)) {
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
    if (version == kFillVersionSelection && !readSelection(cursor, parsed.selection)) {
        return false;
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
    detail::appendU8(buf, kRecordPayloadVersion);
    detail::appendU32Le(buf, in.layerId);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.insertIndex));
    detail::appendU8(buf, in.mode);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(in.assetPath.size()));
    buf.insert(buf.end(), in.assetPath.begin(), in.assetPath.end());
    return buf;
}

bool decodeImport(const std::vector<std::uint8_t>& buf, ImportPayload& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    if (!cursor.readU8(version) || !isSupportedVersion(version)) {
        return false;
    }

    ImportPayload parsed{};
    std::uint32_t rawIdx = 0;
    std::uint32_t pathLen = 0;
    if (!cursor.readU32Le(parsed.layerId) ||
        !cursor.readU32Le(rawIdx) ||
        !cursor.readU8(parsed.mode) ||
        !cursor.readU32Le(pathLen) ||
        cursor.remaining() != pathLen) {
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
    out = std::move(parsed);
    return true;
}

namespace {

void appendSelection(std::vector<std::uint8_t>& buf, const SelectionDesc& sel) {
    detail::appendU8(buf, sel.whole ? 1u : 0u);
    if (sel.whole) {
        return;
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
    if (!cursor.readU8(whole) || whole > 1u) {
        return false;
    }
    sel.whole = (whole != 0u);
    if (!sel.whole) {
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

std::vector<std::uint8_t> encodeSelectionErase(const SelectionEraseRecord& in) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    appendSelection(buf, in.selection);
    return buf;
}

bool decodeSelectionErase(const std::vector<std::uint8_t>& buf, SelectionEraseRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    SelectionEraseRecord parsed;
    if (!cursor.readU8(version) || version != kSelectionRecordVersion || !cursor.readU32Le(parsed.layerId) ||
        !readSelection(cursor, parsed.selection) || cursor.remaining() != 0) {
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
    detail::appendU8(buf, kSelectionRecordVersion);
    detail::appendU32Le(buf, in.layerId);
    for (float v : in.m) {
        detail::appendF32Le(buf, v);
    }
    appendSelection(buf, in.selection);
    return buf;
}

bool decodeTransform(const std::vector<std::uint8_t>& buf, TransformRecord& out) {
    detail::ByteCursor cursor(buf.data(), buf.size());
    std::uint8_t version = 0;
    TransformRecord parsed;
    if (!cursor.readU8(version) || version != kSelectionRecordVersion || !cursor.readU32Le(parsed.layerId)) {
        return false;
    }
    for (float& v : parsed.m) {
        if (!cursor.readF32Le(v) || !std::isfinite(v)) {
            return false;
        }
    }
    if (!readSelection(cursor, parsed.selection) || cursor.remaining() != 0) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

} // namespace esquisse
