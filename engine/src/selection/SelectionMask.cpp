#include "selection/SelectionMask.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace esquisse {

namespace {

struct Crossing {
    std::int32_t sub;   // indice de sous-ligne dans la tuile (0 .. 256 × kSelectionSubsamples − 1)
    float x;            // abscisse de toile du croisement
    std::int32_t dir;   // +1 arête descendante, −1 montante
};

struct PolyBox {
    float x0, y0, x1, y1;
};

bool polyBox(const SelectionPolygon& p, PolyBox& out) {
    const std::size_t n = p.xy.size() / 2u;
    if (n < 3u) {
        return false;
    }
    out = PolyBox{p.xy[0], p.xy[1], p.xy[0], p.xy[1]};
    for (std::size_t i = 1; i < n; ++i) {
        out.x0 = std::min(out.x0, p.xy[2 * i]);
        out.x1 = std::max(out.x1, p.xy[2 * i]);
        out.y0 = std::min(out.y0, p.xy[2 * i + 1]);
        out.y1 = std::max(out.y1, p.xy[2 * i + 1]);
    }
    return true;
}

bool boxHitsTile(const PolyBox& b, int tx, int ty) {
    const float tx0 = static_cast<float>(tx * kSelectionTileSize);
    const float ty0 = static_cast<float>(ty * kSelectionTileSize);
    return b.x1 > tx0 && b.x0 < tx0 + static_cast<float>(kSelectionTileSize) &&
           b.y1 > ty0 && b.y0 < ty0 + static_cast<float>(kSelectionTileSize);
}

// Couverture d'un seul polygone sur la tuile (tx, ty), règle non-nul. `acc` : 65 536 flottants (remis à zéro ici).
void rasterizePolygonTile(const SelectionPolygon& poly, int tx, int ty,
                          std::vector<Crossing>& crossings, std::vector<float>& acc, std::uint8_t* out) {
    const std::size_t n = poly.xy.size() / 2u;
    const float X0 = static_cast<float>(tx * kSelectionTileSize);
    const float Y0 = static_cast<float>(ty * kSelectionTileSize);
    constexpr int kSubRows = kSelectionTileSize * kSelectionSubsamples;
    constexpr float kInvSub = 1.0f / static_cast<float>(kSelectionSubsamples);

    crossings.clear();
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1u == n) ? 0u : i + 1u;
        float ax = poly.xy[2 * i];
        float ay = poly.xy[2 * i + 1];
        float bx = poly.xy[2 * j];
        float by = poly.xy[2 * j + 1];
        if (ay == by) {
            continue;   // arête horizontale : aucun croisement de sous-ligne
        }
        std::int32_t dir = 1;
        if (ay > by) {
            std::swap(ax, bx);
            std::swap(ay, by);
            dir = -1;
        }
        // Sous-lignes dont le centre ys = Y0 + (k + 0,5) / S tombe dans [ay, by[.
        const float fs = static_cast<float>(kSelectionSubsamples);
        const double lim = static_cast<double>(kSubRows) + 1.0;
        const double sA = std::clamp((static_cast<double>(ay) - Y0) * fs - 0.5, -1.0, lim);
        const double sB = std::clamp((static_cast<double>(by) - Y0) * fs - 0.5, -1.0, lim);
        const int kStart = std::max(0, static_cast<int>(std::ceil(sA)));
        const int kEnd = std::min(kSubRows, static_cast<int>(std::ceil(sB)));
        if (kStart >= kEnd) {
            continue;
        }
        const double slope = (static_cast<double>(bx) - ax) / (static_cast<double>(by) - ay);
        for (int k = kStart; k < kEnd; ++k) {
            const double ys = static_cast<double>(Y0) + (static_cast<double>(k) + 0.5) / fs;
            const double x = ax + (ys - ay) * slope;
            crossings.push_back(Crossing{k, static_cast<float>(x), dir});
        }
    }
    std::sort(crossings.begin(), crossings.end(), [](const Crossing& a, const Crossing& b) {
        return a.sub != b.sub ? a.sub < b.sub : a.x < b.x;
    });

    std::fill(acc.begin(), acc.end(), 0.0f);
    std::size_t i = 0;
    while (i < crossings.size()) {
        const std::int32_t sub = crossings[i].sub;
        std::size_t end = i;
        while (end < crossings.size() && crossings[end].sub == sub) {
            ++end;
        }
        float* row = acc.data() + static_cast<std::size_t>(sub / kSelectionSubsamples) *
                                      static_cast<std::size_t>(kSelectionTileSize);
        int winding = 0;
        for (std::size_t c = i; c + 1u < end; ++c) {
            winding += crossings[c].dir;
            if (winding == 0) {
                continue;
            }
            const float xa = std::clamp(crossings[c].x - X0, 0.0f, static_cast<float>(kSelectionTileSize));
            const float xb = std::clamp(crossings[c + 1u].x - X0, 0.0f, static_cast<float>(kSelectionTileSize));
            if (xb <= xa) {
                continue;
            }
            const int ia = static_cast<int>(std::floor(xa));
            const int ib = std::min(kSelectionTileSize - 1, static_cast<int>(std::ceil(xb)) - 1);
            for (int px = ia; px <= ib; ++px) {
                const float lo = std::max(xa, static_cast<float>(px));
                const float hi = std::min(xb, static_cast<float>(px + 1));
                if (hi > lo) {
                    row[px] += (hi - lo) * kInvSub;
                }
            }
        }
        i = end;
    }
    for (std::size_t p = 0; p < kSelectionTilePixels; ++p) {
        const float v = acc[p] * 255.0f + 0.5f;
        out[p] = static_cast<std::uint8_t>(v >= 255.0f ? 255 : (v <= 0.0f ? 0 : static_cast<int>(v)));
    }
}

void edt1d(const float* f, float* d, int n, std::vector<int>& v, std::vector<float>& z) {
    int k = 0;
    v[0] = 0;
    z[0] = -1e20f;
    z[1] = 1e20f;
    for (int q = 1; q < n; ++q) {
        float s = 0.0f;
        while (true) {
            const int r = v[k];
            s = ((f[q] + static_cast<float>(q * q)) - (f[r] + static_cast<float>(r * r))) /
                static_cast<float>(2 * q - 2 * r);
            if (s <= z[k] && k > 0) {
                --k;
            } else {
                break;
            }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e20f;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < static_cast<float>(q)) {
            ++k;
        }
        const float dx = static_cast<float>(q - v[k]);
        d[q] = dx * dx + f[v[k]];
    }
}

} // namespace

void SelectionDesc::expand(float deltaPx) noexcept {
    expandPx = std::clamp(deltaPx, -20.0f, 20.0f);
}

namespace SelectionMask {

void expand(std::uint8_t* mask, int w, int h, int stride, float deltaPx) {
    const float delta = std::clamp(deltaPx, -20.0f, 20.0f);
    if (!mask || w <= 0 || h <= 0 || std::abs(delta) < 0.01f) {
        return;
    }
    const int effStride = (stride > 0) ? stride : w;
    const bool dilate = (delta > 0.0f);
    const float radius = std::abs(delta);
    constexpr float kInf = 1e12f;

    bool anyFeat = false;
    bool anyNonFeat = false;
    std::vector<float> grid(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (int y = 0; y < h; ++y) {
        const std::uint8_t* row = mask + static_cast<std::size_t>(y) * effStride;
        for (int x = 0; x < w; ++x) {
            const bool isFeat = dilate ? (row[x] >= 128u) : (row[x] < 128u);
            anyFeat = anyFeat || isFeat;
            anyNonFeat = anyNonFeat || !isFeat;
            grid[static_cast<std::size_t>(y) * w + x] = isFeat ? 0.0f : kInf;
        }
    }
    if (!anyFeat || !anyNonFeat) {
        return;
    }

    const int maxDim = std::max(w, h);
    std::vector<float> f(static_cast<std::size_t>(maxDim));
    std::vector<float> d(static_cast<std::size_t>(maxDim));
    std::vector<int> v(static_cast<std::size_t>(maxDim));
    std::vector<float> z(static_cast<std::size_t>(maxDim) + 1u);

    // Passe colonnes
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            f[y] = grid[static_cast<std::size_t>(y) * w + x];
        }
        edt1d(f.data(), d.data(), h, v, z);
        for (int y = 0; y < h; ++y) {
            grid[static_cast<std::size_t>(y) * w + x] = d[y];
        }
    }
    // Passe lignes
    for (int y = 0; y < h; ++y) {
        float* row = grid.data() + static_cast<std::size_t>(y) * w;
        edt1d(row, d.data(), w, v, z);
        std::memcpy(row, d.data(), static_cast<std::size_t>(w) * sizeof(float));
    }

    for (int y = 0; y < h; ++y) {
        std::uint8_t* row = mask + static_cast<std::size_t>(y) * effStride;
        for (int x = 0; x < w; ++x) {
            const float dist = std::sqrt(grid[static_cast<std::size_t>(y) * w + x]);
            if (dist <= 0.0f) {
                continue;
            }
            if (dilate) {
                const float cov = std::clamp(0.5f + (radius - dist), 0.0f, 1.0f) * 255.0f;
                const auto c8 = static_cast<std::uint8_t>(cov + 0.5f);
                if (c8 > row[x]) {
                    row[x] = c8;
                }
            } else {
                const float cov = std::clamp(0.5f + (dist - radius), 0.0f, 1.0f) * 255.0f;
                const auto c8 = static_cast<std::uint8_t>(cov + 0.5f);
                if (c8 < row[x]) {
                    row[x] = c8;
                }
            }
        }
    }
}

} // namespace SelectionMask

std::size_t SelectionDesc::pointCount() const noexcept {
    std::size_t n = 0;
    for (const auto& p : polys) {
        n += p.xy.size() / 2u;
    }
    return n;
}

CanvasRect selectionBounds(const SelectionDesc& desc, int canvasW, int canvasH) {
    const CanvasRect full{0, 0, canvasW, canvasH};
    if (desc.whole || desc.invert) {
        return full;
    }
    bool any = false;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    for (const auto& p : desc.polys) {
        PolyBox b{};
        if (p.mode != kSelectionModeAdd || !polyBox(p, b)) {
            continue;
        }
        if (!any) {
            x0 = b.x0; y0 = b.y0; x1 = b.x1; y1 = b.y1;
            any = true;
        } else {
            x0 = std::min(x0, b.x0); y0 = std::min(y0, b.y0);
            x1 = std::max(x1, b.x1); y1 = std::max(y1, b.y1);
        }
    }
    if (!any) {
        return CanvasRect{};
    }
    // Rognage en flottant avant conversion (évite tout dépassement d'entier sur des coordonnées extrêmes).
    const float fw = static_cast<float>(canvasW);
    const float fh = static_cast<float>(canvasH);
    CanvasRect r{
        static_cast<int>(std::floor(std::clamp(x0, 0.0f, fw))),
        static_cast<int>(std::floor(std::clamp(y0, 0.0f, fh))),
        static_cast<int>(std::ceil(std::clamp(x1, 0.0f, fw))),
        static_cast<int>(std::ceil(std::clamp(y1, 0.0f, fh))),
    };
    return r.empty() ? CanvasRect{} : r;
}

CanvasRect selectionCoverageBounds(const SelectionDesc& desc, int canvasW, int canvasH) {
    const CanvasRect b = selectionBounds(desc, canvasW, canvasH);
    // SelectionMask::expand borne à 20 px ; le contour progressif est un flou boîte de ±ceil(rayon) px.
    const int expandPad = (desc.expandPx > 0.0f) ? std::clamp(static_cast<int>(std::ceil(desc.expandPx)), 0, 20) : 0;
    const int featherPad = (desc.featherPx >= 0.5f) ? std::clamp(static_cast<int>(std::ceil(desc.featherPx)), 1, 32) : 0;
    const int pad = expandPad + featherPad;
    if (desc.whole || desc.invert || b.empty() || pad == 0) {
        return b;
    }
    return CanvasRect{std::max(0, b.x0 - pad), std::max(0, b.y0 - pad),
                      std::min(canvasW, b.x1 + pad), std::min(canvasH, b.y1 + pad)};
}

SelectionTileKind computeSelectionMaskTile(const SelectionDesc& desc, int tx, int ty, std::uint8_t* out) {
    if (desc.whole) {
        std::memset(out, 255, kSelectionTilePixels);
        return SelectionTileKind::Full;
    }

    std::vector<PolyBox> boxes(desc.polys.size());
    std::vector<bool> valid(desc.polys.size(), false);
    bool anyHit = false;
    for (std::size_t i = 0; i < desc.polys.size(); ++i) {
        valid[i] = polyBox(desc.polys[i], boxes[i]);
        if (valid[i] && boxHitsTile(boxes[i], tx, ty)) {
            anyHit = true;
        }
    }
    const bool hasExpand = (std::abs(desc.expandPx) >= 0.01f);
    const bool hasFeather = (desc.featherPx >= 0.5f);
    if (!anyHit && !hasFeather && !hasExpand) {
        const bool full = desc.invert;
        std::memset(out, full ? 255 : 0, kSelectionTilePixels);
        return full ? SelectionTileKind::Full : SelectionTileKind::Empty;
    }

    auto evalRawTile = [&](int ttx, int tty, std::uint8_t* dst,
                           std::vector<Crossing>& crossings,
                           std::vector<float>& acc,
                           std::vector<std::uint8_t>& poly) {
        bool hit = false;
        for (std::size_t i = 0; i < desc.polys.size(); ++i) {
            if (valid[i] && boxHitsTile(boxes[i], ttx, tty)) {
                hit = true;
                break;
            }
        }
        if (!hit) {
            std::memset(dst, desc.invert ? 255 : 0, kSelectionTilePixels);
            return;
        }
        std::memset(dst, 0, kSelectionTilePixels);
        for (std::size_t i = 0; i < desc.polys.size(); ++i) {
            if (!valid[i] || !boxHitsTile(boxes[i], ttx, tty)) {
                continue;
            }
            rasterizePolygonTile(desc.polys[i], ttx, tty, crossings, acc, poly.data());
            if (desc.polys[i].mode == kSelectionModeSubtract) {
                for (std::size_t p = 0; p < kSelectionTilePixels; ++p) {
                    dst[p] = static_cast<std::uint8_t>(dst[p] > poly[p] ? dst[p] - poly[p] : 0);
                }
            } else {
                for (std::size_t p = 0; p < kSelectionTilePixels; ++p) {
                    const unsigned s = static_cast<unsigned>(dst[p]) + poly[p];
                    dst[p] = static_cast<std::uint8_t>(s > 255u ? 255u : s);
                }
            }
        }
        if (desc.invert) {
            for (std::size_t p = 0; p < kSelectionTilePixels; ++p) {
                dst[p] = static_cast<std::uint8_t>(255 - dst[p]);
            }
        }
    };

    std::vector<Crossing> crossings;
    std::vector<float> acc(kSelectionTilePixels);
    std::vector<std::uint8_t> poly(kSelectionTilePixels);

    if (!hasFeather && !hasExpand) {
        evalRawTile(tx, ty, out, crossings, acc, poly);
    } else {
        const int expandPad = hasExpand
            ? std::clamp(static_cast<int>(std::ceil(std::abs(desc.expandPx))), 1, 20)
            : 0;
        const int featherPad = hasFeather
            ? std::clamp(static_cast<int>(std::ceil(desc.featherPx)), 1, 32)
            : 0;
        const int pad = expandPad + featherPad;
        const int winW = kSelectionTileSize + 2 * pad;
        std::vector<std::uint8_t> win(static_cast<std::size_t>(winW) * winW, 0);
        std::vector<std::uint8_t> rawTile(kSelectionTilePixels);
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int ntx = tx + dx;
                const int nty = ty + dy;
                evalRawTile(ntx, nty, rawTile.data(), crossings, acc, poly);
                const int ox = dx * kSelectionTileSize + pad;
                const int oy = dy * kSelectionTileSize + pad;
                const int xStart = std::max(0, ox);
                const int xEnd = std::min(winW, ox + kSelectionTileSize);
                const int yStart = std::max(0, oy);
                const int yEnd = std::min(winW, oy + kSelectionTileSize);
                for (int wy = yStart; wy < yEnd; ++wy) {
                    const int sy = wy - oy;
                    std::memcpy(
                        win.data() + static_cast<std::size_t>(wy) * winW + xStart,
                        rawTile.data() + static_cast<std::size_t>(sy) * kSelectionTileSize + (xStart - ox),
                        static_cast<std::size_t>(xEnd - xStart));
                }
            }
        }
        if (hasExpand) {
            SelectionMask::expand(win.data(), winW, winW, winW, desc.expandPx);
        }
        if (hasFeather) {
            // Flou boîte séparable (2 passes H + V) pour un adoucissement doux et déterministe.
            std::vector<float> tmp(static_cast<std::size_t>(winW) * winW, 0.0f);
            const float invSpan = 1.0f / static_cast<float>(2 * featherPad + 1);
            for (int y = 0; y < winW; ++y) {
                float sum = 0.0f;
                const std::uint8_t* row = win.data() + static_cast<std::size_t>(y) * winW;
                for (int k = -featherPad; k <= featherPad; ++k) {
                    sum += static_cast<float>(row[std::clamp(k, 0, winW - 1)]);
                }
                for (int x = 0; x < winW; ++x) {
                    tmp[static_cast<std::size_t>(y) * winW + x] = sum * invSpan;
                    const int rem = std::clamp(x - featherPad, 0, winW - 1);
                    const int add = std::clamp(x + featherPad + 1, 0, winW - 1);
                    sum += static_cast<float>(row[add]) - static_cast<float>(row[rem]);
                }
            }
            for (int x = pad; x < pad + kSelectionTileSize; ++x) {
                float sum = 0.0f;
                for (int k = -featherPad; k <= featherPad; ++k) {
                    sum += tmp[static_cast<std::size_t>(std::clamp(pad + k, 0, winW - 1)) * winW + x];
                }
                for (int y = 0; y < kSelectionTileSize; ++y) {
                    const int wy = pad + y;
                    const float v = std::clamp(sum * invSpan, 0.0f, 255.0f);
                    out[static_cast<std::size_t>(y) * kSelectionTileSize + (x - pad)] =
                        static_cast<std::uint8_t>(v + 0.5f);
                    const int rem = std::clamp(wy - featherPad, 0, winW - 1);
                    const int add = std::clamp(wy + featherPad + 1, 0, winW - 1);
                    sum += tmp[static_cast<std::size_t>(add) * winW + x] -
                           tmp[static_cast<std::size_t>(rem) * winW + x];
                }
            }
        } else {
            for (int y = 0; y < kSelectionTileSize; ++y) {
                std::memcpy(out + static_cast<std::size_t>(y) * kSelectionTileSize,
                            win.data() + static_cast<std::size_t>(pad + y) * winW + pad,
                            kSelectionTileSize);
            }
        }
    }

    bool allZero = true;
    bool allFull = true;
    for (std::size_t p = 0; p < kSelectionTilePixels && (allZero || allFull); ++p) {
        allZero = allZero && out[p] == 0;
        allFull = allFull && out[p] == 255;
    }
    return allZero ? SelectionTileKind::Empty : (allFull ? SelectionTileKind::Full : SelectionTileKind::Partial);
}

SelectionMaskCache::SelectionMaskCache(const SelectionDesc& desc, std::size_t capacity)
    : desc_(desc), capacity_(std::max<std::size_t>(1, capacity)) {
    slots_.reserve(capacity_);
}

SelectionTileKind SelectionMaskCache::get(int tx, int ty, const std::uint8_t*& mask) {
    ++clock_;
    for (Slot& s : slots_) {
        if (s.tx == tx && s.ty == ty) {
            s.lastUse = clock_;
            mask = (s.kind == SelectionTileKind::Partial) ? s.data.data() : nullptr;
            return s.kind;
        }
    }
    Slot* slot = nullptr;
    if (slots_.size() < capacity_) {
        slots_.emplace_back();
        slot = &slots_.back();
    } else {
        slot = &slots_.front();
        for (Slot& s : slots_) {
            if (s.lastUse < slot->lastUse) {
                slot = &s;
            }
        }
    }
    if (slot->data.size() != kSelectionTilePixels) {
        slot->data.assign(kSelectionTilePixels, 0);
    }
    slot->kind = computeSelectionMaskTile(desc_, tx, ty, slot->data.data());
    ++computeCount_;
    slot->tx = tx;
    slot->ty = ty;
    slot->lastUse = clock_;
    mask = (slot->kind == SelectionTileKind::Partial) ? slot->data.data() : nullptr;
    return slot->kind;
}

} // namespace esquisse
