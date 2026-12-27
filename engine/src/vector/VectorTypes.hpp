#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace esquisse {

inline constexpr std::uint32_t kMaxVectorPathsPerLayer = 8192u;
inline constexpr std::uint32_t kMaxVectorNodesPerPath = 4096u;
/// Borne des coordonnées acceptées en entrée (import, API) : très au-delà de toute toile, loin des débordements.
inline constexpr float kMaxVectorCoord = 1.0e7f;

/// Nœud d'une courbe de Bézier cubique vectorielle (coordonnées absolues en px de toile).
struct VectorNode {
    float x = 0.0f;
    float y = 0.0f;
    float in_x = 0.0f;
    float in_y = 0.0f;
    float out_x = 0.0f;
    float out_y = 0.0f;
    float width = 4.0f;

    bool operator==(const VectorNode& other) const noexcept {
        return x == other.x && y == other.y &&
               in_x == other.in_x && in_y == other.in_y &&
               out_x == other.out_x && out_y == other.out_y &&
               width == other.width;
    }
    bool operator!=(const VectorNode& other) const noexcept { return !(*this == other); }
};

/// Chemin vectoriel appartenant à un calque `ES_NODE_VECTOR`.
/// `stroke_argb == 0` désactive le contour ; `fill_argb == 0` désactive le remplissage.
struct VectorPath {
    std::uint32_t id = 0;
    std::uint32_t stroke_argb = 0xFF000000u;
    std::uint32_t fill_argb = 0u;
    float stroke_width = 4.0f;
    float opacity = 1.0f;
    std::uint8_t cap = 0;   // 0 = round, 1 = butt, 2 = square
    std::uint8_t join = 0;  // 0 = round, 1 = miter, 2 = bevel
    bool closed = false;
    bool variable_width = false;
    std::vector<VectorNode> nodes;

    bool hasStroke() const noexcept { return ((stroke_argb >> 24) & 0xFFu) != 0u && stroke_width > 0.0f; }
    bool hasFill() const noexcept { return ((fill_argb >> 24) & 0xFFu) != 0u && nodes.size() >= 2u; }

    bool operator==(const VectorPath& other) const noexcept {
        return id == other.id &&
               stroke_argb == other.stroke_argb &&
               fill_argb == other.fill_argb &&
               stroke_width == other.stroke_width &&
               opacity == other.opacity &&
               cap == other.cap &&
               join == other.join &&
               closed == other.closed &&
               variable_width == other.variable_width &&
               nodes == other.nodes;
    }
    bool operator!=(const VectorPath& other) const noexcept { return !(*this == other); }
};

/// Données géométriques complètes d'un calque vectoriel.
struct VectorLayerData {
    std::uint32_t next_path_id = 1u;
    std::vector<VectorPath> paths;

    bool operator==(const VectorLayerData& other) const noexcept {
        return next_path_id == other.next_path_id && paths == other.paths;
    }
    bool operator!=(const VectorLayerData& other) const noexcept { return !(*this == other); }
};

namespace vector_io {

inline void appendU8(std::vector<std::uint8_t>& out, std::uint8_t v) { out.push_back(v); }

inline void appendU32Le(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

inline void appendF32Le(std::vector<std::uint8_t>& out, float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    appendU32Le(out, bits);
}

inline bool readU8(const std::uint8_t*& cur, std::size_t& rem, std::uint8_t& out) noexcept {
    if (rem < 1u) return false;
    out = *cur++;
    --rem;
    return true;
}

inline bool readU32Le(const std::uint8_t*& cur, std::size_t& rem, std::uint32_t& out) noexcept {
    if (rem < 4u) return false;
    out = static_cast<std::uint32_t>(cur[0]) |
          (static_cast<std::uint32_t>(cur[1]) << 8) |
          (static_cast<std::uint32_t>(cur[2]) << 16) |
          (static_cast<std::uint32_t>(cur[3]) << 24);
    cur += 4;
    rem -= 4;
    return true;
}

inline bool readF32Le(const std::uint8_t*& cur, std::size_t& rem, float& out) noexcept {
    std::uint32_t bits = 0;
    if (!readU32Le(cur, rem, bits)) return false;
    std::memcpy(&out, &bits, sizeof(out));
    return std::isfinite(out);
}

inline bool isFiniteNode(const VectorNode& n) noexcept {
    return std::isfinite(n.x) && std::isfinite(n.y) &&
           std::isfinite(n.in_x) && std::isfinite(n.in_y) &&
           std::isfinite(n.out_x) && std::isfinite(n.out_y) &&
           std::isfinite(n.width) && n.width >= 0.0f && n.width <= 4096.0f;
}

inline bool isValidPath(const VectorPath& p) noexcept {
    if (p.nodes.size() > kMaxVectorNodesPerPath) return false;
    if (!std::isfinite(p.stroke_width) || p.stroke_width < 0.0f || p.stroke_width > 4096.0f) return false;
    if (!std::isfinite(p.opacity) || p.opacity < 0.0f || p.opacity > 1.0f) return false;
    if (p.cap > 2u || p.join > 2u) return false;
    return std::all_of(p.nodes.begin(), p.nodes.end(), isFiniteNode);
}

inline bool isWithinCoordRange(const VectorPath& p) noexcept {
    return std::all_of(p.nodes.begin(), p.nodes.end(), [](const VectorNode& n) {
        for (const float v : {n.x, n.y, n.in_x, n.in_y, n.out_x, n.out_y}) {
            if (!(std::fabs(v) <= kMaxVectorCoord)) return false;
        }
        return true;
    });
}

inline void appendPath(std::vector<std::uint8_t>& out, const VectorPath& p) {
    appendU32Le(out, p.id);
    appendU32Le(out, p.stroke_argb);
    appendU32Le(out, p.fill_argb);
    appendF32Le(out, p.stroke_width);
    appendF32Le(out, p.opacity);
    appendU8(out, p.cap);
    appendU8(out, p.join);
    const std::uint8_t flags = (p.closed ? 1u : 0u) | (p.variable_width ? 2u : 0u);
    appendU8(out, flags);
    const std::uint32_t count = static_cast<std::uint32_t>(std::min<std::size_t>(p.nodes.size(), kMaxVectorNodesPerPath));
    appendU32Le(out, count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const VectorNode& n = p.nodes[i];
        appendF32Le(out, n.x);
        appendF32Le(out, n.y);
        appendF32Le(out, n.in_x);
        appendF32Le(out, n.in_y);
        appendF32Le(out, n.out_x);
        appendF32Le(out, n.out_y);
        appendF32Le(out, n.width);
    }
}

inline bool readPath(const std::uint8_t*& cur, std::size_t& rem, VectorPath& out) {
    VectorPath p;
    std::uint8_t flags = 0;
    std::uint32_t count = 0;
    if (!readU32Le(cur, rem, p.id) ||
        !readU32Le(cur, rem, p.stroke_argb) ||
        !readU32Le(cur, rem, p.fill_argb) ||
        !readF32Le(cur, rem, p.stroke_width) ||
        !readF32Le(cur, rem, p.opacity) ||
        !readU8(cur, rem, p.cap) ||
        !readU8(cur, rem, p.join) ||
        !readU8(cur, rem, flags) ||
        !readU32Le(cur, rem, count)) {
        return false;
    }
    if ((flags & ~0x03u) != 0u || p.cap > 2u || p.join > 2u || count > kMaxVectorNodesPerPath ||
        static_cast<std::size_t>(count) > rem / 28u) {
        return false;
    }
    p.closed = (flags & 1u) != 0u;
    p.variable_width = (flags & 2u) != 0u;
    p.nodes.resize(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto& n = p.nodes[i];
        if (!readF32Le(cur, rem, n.x) || !readF32Le(cur, rem, n.y) ||
            !readF32Le(cur, rem, n.in_x) || !readF32Le(cur, rem, n.in_y) ||
            !readF32Le(cur, rem, n.out_x) || !readF32Le(cur, rem, n.out_y) ||
            !readF32Le(cur, rem, n.width)) {
            return false;
        }
    }
    if (!isValidPath(p)) return false;
    out = std::move(p);
    return true;
}

inline void appendLayerData(std::vector<std::uint8_t>& out, const VectorLayerData& d) {
    appendU32Le(out, d.next_path_id);
    const std::uint32_t count = static_cast<std::uint32_t>(std::min<std::size_t>(d.paths.size(), kMaxVectorPathsPerLayer));
    appendU32Le(out, count);
    for (std::uint32_t i = 0; i < count; ++i) {
        appendPath(out, d.paths[i]);
    }
}

inline bool readLayerData(const std::uint8_t*& cur, std::size_t& rem, VectorLayerData& out) {
    VectorLayerData d;
    std::uint32_t count = 0;
    if (!readU32Le(cur, rem, d.next_path_id) || !readU32Le(cur, rem, count)) {
        return false;
    }
    if (count > kMaxVectorPathsPerLayer || static_cast<std::size_t>(count) > rem / 23u) {
        return false;
    }
    d.paths.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        VectorPath p;
        if (!readPath(cur, rem, p)) return false;
        d.paths.push_back(std::move(p));
    }
    out = std::move(d);
    return true;
}

} // namespace vector_io

} // namespace esquisse
