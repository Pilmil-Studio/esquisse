// Jalon 4/5 : opérations sur la toile (recadrer, redimensionner, miroir, rotation) et calques de texte rééditables.
// Voir specs/evolutions/10-format-toile.md.
#include "core/Engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_set>
#include <vector>

#include "core/HistoryPreview.hpp"
#include "core/TextRasterizer.hpp"
#include "doc/posix_io.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTile = static_cast<int>(kTileWidth);
constexpr int kMaxCanvasSide = 4096;
constexpr int kMaxCoord = 1 << 20;
// Identifiant de calque jamais attribué : tuiles temporaires d'une opération de toile.
constexpr std::uint16_t kScratchLayer = 0;
constexpr std::size_t kMaxFontBytes = 16u * 1024u * 1024u;

// mask : plan à un octet par pixel ; height : parmi eux, la hauteur d'empâtement.
TileKey planeKey(std::uint16_t lid, int tx, int ty, bool mask, bool height = false) noexcept {
    return makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty)) |
           (height ? kLayerHeightPlane : mask ? kLayerMask8Plane : TileKey{0});
}

// --- Géométrie des opérations de toile ------------------------------------------------------------------

enum class GeomKind : std::uint8_t { Translate, Scale, FlipH, FlipV, RotCw, RotCcw };

struct CanvasGeom {
    GeomKind kind = GeomKind::Translate;
    int srcW = 0;
    int srcH = 0;
    int dstW = 0;
    int dstH = 0;
    int offX = 0;   // Translate : source = destination + off
    int offY = 0;
};

// Valide l'opération et décrit la transformation. ES_ERR_ARGUMENT : paramètres invalides ; ES_ERR_MEMORY : la toile
// d'arrivée dépasserait la moitié du budget (une toile qui ne grandit pas n'est jamais refusée).
int planGeometry(const CanvasOpRecord& rec, std::uint32_t cw, std::uint32_t ch, std::uint32_t budgetBytes,
                 CanvasGeom& g, bool& identity) {
    g = CanvasGeom{};
    g.srcW = static_cast<int>(cw);
    g.srcH = static_cast<int>(ch);
    switch (rec.op) {
    case 1:
        if (rec.width < 1 || rec.height < 1 || rec.width > kMaxCanvasSide || rec.height > kMaxCanvasSide ||
            rec.x < -kMaxCoord || rec.x > kMaxCoord || rec.y < -kMaxCoord || rec.y > kMaxCoord) {
            return ES_ERR_ARGUMENT;
        }
        g.dstW = rec.width;
        g.dstH = rec.height;
        g.offX = rec.x;
        g.offY = rec.y;
        break;
    case 2:
        if (rec.width < 1 || rec.height < 1 || rec.width > kMaxCanvasSide || rec.height > kMaxCanvasSide ||
            rec.anchor < 0 || rec.anchor > 8 || rec.resample < 0 || rec.resample > 1) {
            return ES_ERR_ARGUMENT;
        }
        g.dstW = rec.width;
        g.dstH = rec.height;
        if (rec.resample != 0) {
            g.kind = GeomKind::Scale;
        } else {
            // Contenu conservé à l'échelle 1:1, ancré sur une grille 3 x 3 (4 = centre).
            g.offX = -(((g.dstW - g.srcW) * (rec.anchor % 3)) / 2);
            g.offY = -(((g.dstH - g.srcH) * (rec.anchor / 3)) / 2);
        }
        break;
    case 3:
        g.dstW = g.srcW;
        g.dstH = g.srcH;
        switch (rec.transformOp) {
        case 0: g.kind = GeomKind::FlipH; break;
        case 1: g.kind = GeomKind::FlipV; break;
        case 2:
            g.kind = GeomKind::RotCw;
            g.dstW = g.srcH;
            g.dstH = g.srcW;
            break;
        case 3:
            g.kind = GeomKind::RotCcw;
            g.dstW = g.srcH;
            g.dstH = g.srcW;
            break;
        default: return ES_ERR_ARGUMENT;
        }
        if (g.dstW > kMaxCanvasSide || g.dstH > kMaxCanvasSide) {
            return ES_ERR_ARGUMENT;
        }
        break;
    default:
        return ES_ERR_ARGUMENT;
    }
    identity = g.dstW == g.srcW && g.dstH == g.srcH &&
               (g.kind == GeomKind::Scale || (g.kind == GeomKind::Translate && g.offX == 0 && g.offY == 0));
    const std::uint64_t dstBytes = static_cast<std::uint64_t>(g.dstW) * static_cast<std::uint64_t>(g.dstH) * 4u;
    const std::uint64_t srcBytes = static_cast<std::uint64_t>(cw) * static_cast<std::uint64_t>(ch) * 4u;
    if (dstBytes > srcBytes && dstBytes > budgetBytes / 2u) {
        return ES_ERR_MEMORY;
    }
    return ES_OK;
}

// Pixel source d'un pixel d'arrivée (transformations entières, hors Scale). Peut sortir de la toile source.
void sourceOf(const CanvasGeom& g, int dx, int dy, int& sx, int& sy) noexcept {
    switch (g.kind) {
    case GeomKind::FlipH: sx = g.srcW - 1 - dx; sy = dy; break;
    case GeomKind::FlipV: sx = dx; sy = g.srcH - 1 - dy; break;
    case GeomKind::RotCw: sx = dy; sy = g.srcH - 1 - dx; break;
    case GeomKind::RotCcw: sx = g.srcW - 1 - dy; sy = dx; break;
    default: sx = dx + g.offX; sy = dy + g.offY; break;
    }
}

// Même transformation pour un point en coordonnées continues (centre de symétrie).
void mapPoint(const CanvasGeom& g, float x, float y, float& ox, float& oy) noexcept {
    const float sw = static_cast<float>(g.srcW);
    const float sh = static_cast<float>(g.srcH);
    switch (g.kind) {
    case GeomKind::Scale:
        ox = x * static_cast<float>(g.dstW) / sw;
        oy = y * static_cast<float>(g.dstH) / sh;
        break;
    case GeomKind::FlipH: ox = sw - x; oy = y; break;
    case GeomKind::FlipV: ox = x; oy = sh - y; break;
    case GeomKind::RotCw: ox = sh - y; oy = x; break;
    case GeomKind::RotCcw: ox = y; oy = sw - x; break;
    default:
        ox = x - static_cast<float>(g.offX);
        oy = y - static_cast<float>(g.offY);
        break;
    }
}

bool isAllFill(const std::uint8_t* p, std::size_t n, std::uint8_t fill) noexcept {
    return std::all_of(p, p + n, [fill](std::uint8_t b) { return b == fill; });
}

// Tuile d'arrivée (dtx, dty) d'un plan, par copie de pixels. out : tileBytes ; renvoie faux si elle ne vaut que `fill`.
bool computeIntegerTile(TileStore& store, const CanvasGeom& g, std::uint16_t lid, bool mask, std::uint8_t fill,
                        int dtx, int dty, std::uint8_t* out, std::uint8_t* srcBuf, bool height = false) {
    const int bpp = mask ? 1 : 4;
    const std::size_t bytes = mask ? kMaskTileBytes : kTileBytes;
    std::memset(out, fill, bytes);
    const int dx0 = dtx * kTile;
    const int dy0 = dty * kTile;
    const int dx1 = std::min(dx0 + kTile, g.dstW);
    const int dy1 = std::min(dy0 + kTile, g.dstH);

    int ax = 0, ay = 0, bx = 0, by = 0;
    sourceOf(g, dx0, dy0, ax, ay);
    sourceOf(g, dx1 - 1, dy1 - 1, bx, by);
    const int sxMin = std::max(0, std::min(ax, bx));
    const int sxMax = std::min(g.srcW - 1, std::max(ax, bx));
    const int syMin = std::max(0, std::min(ay, by));
    const int syMax = std::min(g.srcH - 1, std::max(ay, by));
    if (sxMin > sxMax || syMin > syMax) {
        return false;
    }
    for (int sty = syMin / kTile; sty <= syMax / kTile; ++sty) {
        for (int stx = sxMin / kTile; stx <= sxMax / kTile; ++stx) {
            const TileKey key = planeKey(lid, stx, sty, mask, height);
            if (store.state(key) == TileState::Empty) {
                continue;   // vaut `fill` partout : déjà dans out
            }
            store.read(key, srcBuf);
            for (int dy = dy0; dy < dy1; ++dy) {
                for (int dx = dx0; dx < dx1; ++dx) {
                    int sx = 0, sy = 0;
                    sourceOf(g, dx, dy, sx, sy);
                    const int lx = sx - stx * kTile;
                    const int ly = sy - sty * kTile;
                    if (lx < 0 || lx >= kTile || ly < 0 || ly >= kTile || sx >= g.srcW || sy >= g.srcH) {
                        continue;
                    }
                    const std::uint8_t* from = srcBuf + (static_cast<std::size_t>(ly) * kTile + lx) * bpp;
                    std::uint8_t* to = out + (static_cast<std::size_t>(dy - dy0) * kTile + (dx - dx0)) * bpp;
                    std::memcpy(to, from, static_cast<std::size_t>(bpp));
                }
            }
        }
    }
    return !isAllFill(out, bytes, fill);
}

// Filtre triangulaire séparable : rayon 1 en agrandissement, 1 / échelle en réduction (pré-filtre).
struct AxisSpan {
    int lo = 0;
    int hi = -1;
    float c = 0.0f;
    float invR = 1.0f;
    float sum = 1.0f;
};

void buildAxis(int srcN, int dstN, int first, int count, std::vector<AxisSpan>& out) {
    const double ratio = static_cast<double>(srcN) / static_cast<double>(dstN);
    const double r = std::max(1.0, ratio);
    out.assign(static_cast<std::size_t>(count), AxisSpan{});
    for (int k = 0; k < count; ++k) {
        const double c = (static_cast<double>(first + k) + 0.5) * ratio - 0.5;
        AxisSpan& a = out[static_cast<std::size_t>(k)];
        a.lo = std::max(0, static_cast<int>(std::ceil(c - r)));
        a.hi = std::min(srcN - 1, static_cast<int>(std::floor(c + r)));
        a.c = static_cast<float>(c);
        a.invR = static_cast<float>(1.0 / r);
        float sum = 0.0f;
        for (int i = a.lo; i <= a.hi; ++i) {
            const float w = 1.0f - std::fabs(static_cast<float>(i) - a.c) * a.invR;
            if (w > 0.0f) {
                sum += w;
            }
        }
        a.sum = sum > 0.0f ? sum : 1.0f;
    }
}

bool computeScaledTile(TileStore& store, const CanvasGeom& g, std::uint16_t lid, bool mask, std::uint8_t fill,
                       int dtx, int dty, std::uint8_t* out, std::uint8_t* srcBuf, std::vector<float>& acc,
                       std::vector<AxisSpan>& axX, std::vector<AxisSpan>& axY, bool height = false) {
    const int bpp = mask ? 1 : 4;
    const std::size_t bytes = mask ? kMaskTileBytes : kTileBytes;
    std::memset(out, fill, bytes);
    const int nx = std::min(kTile, g.dstW - dtx * kTile);
    const int ny = std::min(kTile, g.dstH - dty * kTile);
    buildAxis(g.srcW, g.dstW, dtx * kTile, nx, axX);
    buildAxis(g.srcH, g.dstH, dty * kTile, ny, axY);
    acc.assign(static_cast<std::size_t>(kTile) * kTile * static_cast<std::size_t>(bpp), 0.0f);

    bool any = false;
    for (int sty = axY.front().lo / kTile; sty <= axY.back().hi / kTile; ++sty) {
        for (int stx = axX.front().lo / kTile; stx <= axX.back().hi / kTile; ++stx) {
            const TileKey key = planeKey(lid, stx, sty, mask, height);
            if (store.state(key) == TileState::Empty) {
                if (!mask) {
                    continue;
                }
                std::memset(srcBuf, fill, bytes);
            } else {
                store.read(key, srcBuf);
            }
            any = true;
            const int sx0 = stx * kTile;
            const int sy0 = sty * kTile;
            for (int ly = 0; ly < ny; ++ly) {
                const AxisSpan& yy = axY[static_cast<std::size_t>(ly)];
                const int ya = std::max(yy.lo, sy0);
                const int yb = std::min(yy.hi, sy0 + kTile - 1);
                if (ya > yb) {
                    continue;
                }
                for (int lx = 0; lx < nx; ++lx) {
                    const AxisSpan& xx = axX[static_cast<std::size_t>(lx)];
                    const int xa = std::max(xx.lo, sx0);
                    const int xb = std::min(xx.hi, sx0 + kTile - 1);
                    if (xa > xb) {
                        continue;
                    }
                    float* sum = acc.data() + (static_cast<std::size_t>(ly) * kTile + lx) * bpp;
                    for (int sy = ya; sy <= yb; ++sy) {
                        const float wy = 1.0f - std::fabs(static_cast<float>(sy) - yy.c) * yy.invR;
                        if (wy <= 0.0f) {
                            continue;
                        }
                        const std::uint8_t* row = srcBuf + static_cast<std::size_t>(sy - sy0) * kTile * bpp;
                        for (int sx = xa; sx <= xb; ++sx) {
                            const float wx = 1.0f - std::fabs(static_cast<float>(sx) - xx.c) * xx.invR;
                            if (wx <= 0.0f) {
                                continue;
                            }
                            const float w = wx * wy;
                            const std::uint8_t* px = row + static_cast<std::size_t>(sx - sx0) * bpp;
                            for (int c = 0; c < bpp; ++c) {
                                sum[c] += w * static_cast<float>(px[c]);
                            }
                        }
                    }
                }
            }
        }
    }
    if (!any) {
        return false;
    }
    for (int ly = 0; ly < ny; ++ly) {
        for (int lx = 0; lx < nx; ++lx) {
            const float norm = 1.0f / (axY[static_cast<std::size_t>(ly)].sum * axX[static_cast<std::size_t>(lx)].sum);
            const std::size_t at = (static_cast<std::size_t>(ly) * kTile + lx) * static_cast<std::size_t>(bpp);
            for (int c = 0; c < bpp; ++c) {
                const int v = static_cast<int>(acc[at + static_cast<std::size_t>(c)] * norm + 0.5f);
                out[at + static_cast<std::size_t>(c)] = static_cast<std::uint8_t>(std::clamp(v, 0, 255));
            }
            if (!mask) {
                for (std::size_t c = 0; c < 3u; ++c) {
                    out[at + c] = std::min(out[at + c], out[at + 3u]);   // prémultiplié : rgb <= a
                }
            }
        }
    }
    return !isAllFill(out, bytes, fill);
}

// --- Texte ----------------------------------------------------------------------------------------------

// Les polices sont des fichiers `fonts/<identifiant>` sous le dossier du document (ou des ressources du rejeu).
bool readFontFile(const std::string& baseDir, const std::string& fontId, std::vector<std::uint8_t>& out) {
    if (fontId.empty() || fontId.size() > 63u || fontId.find("..") != std::string::npos) {
        return false;
    }
    for (const char c : fontId) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    std::ifstream f(detail::joinPath(detail::joinPath(baseDir, "fonts"), fontId), std::ios::binary | std::ios::ate);
    if (!f) {
        return false;
    }
    const std::streamoff size = f.tellg();
    if (size < 12 || static_cast<std::size_t>(size) > kMaxFontBytes) {
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), size);
    return static_cast<bool>(f);
}

int fillTextRecord(const es_text_layer_info* info, TextLayerRecord& rec) {
    if (info == nullptr || info->struct_size < sizeof(es_text_layer_info)) {
        return ES_ERR_ARGUMENT;
    }
    if (!std::isfinite(info->x) || !std::isfinite(info->y) || !std::isfinite(info->angle_deg) ||
        !std::isfinite(info->font_px) || info->font_px <= 0.5f || info->font_px > 4096.0f ||
        info->align < 0 || info->align > 2) {
        return ES_ERR_ARGUMENT;
    }
    const std::size_t fontLen = ::strnlen(info->font_id, sizeof(info->font_id));
    const std::size_t textLen = ::strnlen(info->utf8_text, sizeof(info->utf8_text));
    if (fontLen == sizeof(info->font_id) || textLen == sizeof(info->utf8_text)) {
        return ES_ERR_ARGUMENT;
    }
    rec.x = info->x;
    rec.y = info->y;
    rec.fontPx = info->font_px;
    rec.angleDeg = info->angle_deg;
    rec.argb = info->argb;
    rec.align = info->align;
    rec.fontId.assign(info->font_id, fontLen);
    rec.utf8Text.assign(info->utf8_text, textLen);
    return ES_OK;
}

// Copie tronquée à une frontière de caractère, terminée par 0.
void copyUtf8(char* dst, std::size_t cap, const std::string& s) {
    std::size_t n = std::min(s.size(), cap - 1u);
    if (n < s.size()) {
        while (n > 0 && (static_cast<std::uint8_t>(s[n]) & 0xC0u) == 0x80u) {
            --n;
        }
    }
    std::memcpy(dst, s.data(), n);
    dst[n] = '\0';
}

std::string layerNameFromText(const std::string& text) {
    std::size_t n = std::min(text.find('\n'), std::min<std::size_t>(text.size(), 24u));
    if (n < text.size()) {
        while (n > 0 && (static_cast<std::uint8_t>(text[n]) & 0xC0u) == 0x80u) {
            --n;
        }
    }
    return text.substr(0, n);
}

TextLayerMeta metaFromRecord(const TextLayerRecord& rec) {
    TextLayerMeta m;
    m.x = rec.x;
    m.y = rec.y;
    m.font_px = rec.fontPx;
    m.angle_deg = rec.angleDeg;
    m.argb = rec.argb;
    m.align = rec.align;
    m.font_id = rec.fontId;
    m.utf8_text = rec.utf8Text;
    return m;
}

} // namespace

// --- Opérations sur la toile ------------------------------------------------------------------------------

int Engine::canvasSize(int* outWidth, int* outHeight) const noexcept {
    if (outWidth == nullptr || outHeight == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    if (!docOpen_) {
        return ES_ERR_STATE;
    }
    *outWidth = static_cast<int>(cfg_.canvas_w);
    *outHeight = static_cast<int>(cfg_.canvas_h);
    return ES_OK;
}

// Une opération de toile déplace les tuiles locales : ni la matrice d'un calque transformé ni les pixels lus dans un
// autre feuillet ne suivraient.
bool Engine::hasUnmovableLayer() const noexcept {
    return std::any_of(layers_.begin(), layers_.end(), [](const LayerState& layer) {
        return layer.has_raster_affine || layer.linked_sheet_layer != 0;
    });
}

int Engine::canvasCrop(int x, int y, int width, int height) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    CanvasOpRecord rec{};
    rec.op = 1;
    rec.x = x;
    rec.y = y;
    rec.width = width;
    rec.height = height;
    CanvasGeom g;
    bool identity = false;
    if (const int rc = planGeometry(rec, cfg_.canvas_w, cfg_.canvas_h, cfg_.budget_bytes, g, identity); rc != ES_OK) {
        return rc;
    }
    if (!reliefAllowsCanvas(g.dstW, g.dstH)) {
        return ES_ERR_MEMORY;   // avant le journal : le rejeu n'a rien à refuser
    }
    if (identity) {
        return ES_OK;
    }
    if (hasUnmovableLayer()) {
        return ES_ERR_UNSUPPORTED;
    }
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::CANVAS_OP, encodeCanvasOp(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeCanvasOp(rec, true, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

// resample = 0 : la toile change de taille, le contenu garde son échelle et s'ancre (0..8, grille 3 x 3, 4 = centre) ;
// resample = 1 : le contenu est rééchantillonné (bilinéaire, pré-filtre en réduction), `anchor` est ignoré.
int Engine::canvasResize(int newWidth, int newHeight, int anchor, int resample) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    CanvasOpRecord rec{};
    rec.op = 2;
    rec.width = newWidth;
    rec.height = newHeight;
    rec.anchor = anchor;
    rec.resample = resample;
    CanvasGeom g;
    bool identity = false;
    if (const int rc = planGeometry(rec, cfg_.canvas_w, cfg_.canvas_h, cfg_.budget_bytes, g, identity); rc != ES_OK) {
        return rc;
    }
    if (!reliefAllowsCanvas(g.dstW, g.dstH)) {
        return ES_ERR_MEMORY;   // avant le journal : le rejeu n'a rien à refuser
    }
    if (identity) {
        return ES_OK;
    }
    if (hasUnmovableLayer()) {
        return ES_ERR_UNSUPPORTED;
    }
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::CANVAS_OP, encodeCanvasOp(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeCanvasOp(rec, true, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::canvasTransform(int op) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    CanvasOpRecord rec{};
    rec.op = 3;
    rec.transformOp = op;
    CanvasGeom g;
    bool identity = false;
    if (const int rc = planGeometry(rec, cfg_.canvas_w, cfg_.canvas_h, cfg_.budget_bytes, g, identity); rc != ES_OK) {
        return rc;
    }
    if (hasUnmovableLayer()) {
        return ES_ERR_UNSUPPORTED;
    }
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::CANVAS_OP, encodeCanvasOp(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeCanvasOp(rec, true, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

// Une tuile d'arrivée à la fois, calculée dans une tuile temporaire du magasin (calque 0) : la mémoire reste bornée
// quelle que soit la taille de la toile, et les tuiles source restent intactes jusqu'à la fin du plan.
// Les calques de texte perdent leur méta-données : leurs pixels ne correspondent plus au texte d'origine.
int Engine::executeCanvasOp(const CanvasOpRecord& rec, bool recordUndo, bool updateBackend) {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    CanvasGeom g;
    bool identity = false;
    int prc = planGeometry(rec, cfg_.canvas_w, cfg_.canvas_h, cfg_.budget_bytes, g, identity);
    if (prc == ES_ERR_ARGUMENT) {
        prc = ES_ERR_CORRUPTED;
    }
    if (prc != ES_OK) {
        return prc;
    }
    if (identity) {
        return ES_OK;
    }
    if (backendReady()) {
        (void)materializeAllGpuHistory();   // l'atlas d'historique est indexé par tuile de l'ancienne taille
    }

    struct PlaneRef {
        std::uint32_t id;
        bool mask;
        std::uint8_t fill;
        bool height;
    };
    std::vector<PlaneRef> planes;
    for (const LayerState& node : layers_) {
        if (!node.isGroup()) {
            planes.push_back(PlaneRef{node.id, false, 0u, false});
            if (node.kind == kNodeLayer) planes.push_back(PlaneRef{node.id, true, 0u, true});
        }
        if (hasMask(node)) {
            planes.push_back(PlaneRef{node.id, true, node.mask_default, false});
        }
    }

    const int oldTx = (g.srcW + kTile - 1) / kTile;
    const int oldTy = (g.srcH + kTile - 1) / kTile;
    const int newTx = (g.dstW + kTile - 1) / kTile;
    const int newTy = (g.dstH + kTile - 1) / kTile;

    UndoEntry entry;
    entry.hasCanvasResize = true;
    entry.prevCanvasW = cfg_.canvas_w;
    entry.prevCanvasH = cfg_.canvas_h;
    entry.nextCanvasW = static_cast<std::uint32_t>(g.dstW);
    entry.nextCanvasH = static_cast<std::uint32_t>(g.dstH);

    std::vector<std::uint8_t> tileBuf(kTileBytes);
    std::vector<std::uint8_t> srcBuf(kTileBytes);
    std::vector<float> acc;
    std::vector<AxisSpan> axX;
    std::vector<AxisSpan> axY;

    for (const PlaneRef& plane : planes) {
        const std::uint16_t lid = static_cast<std::uint16_t>(plane.id);
        std::vector<TileKey> oldKeys;
        for (int ty = 0; ty < oldTy; ++ty) {
            for (int tx = 0; tx < oldTx; ++tx) {
                const TileKey key = planeKey(lid, tx, ty, plane.mask, plane.height);
                if (tileStore_->state(key) != TileState::Empty) {
                    oldKeys.push_back(key);
                }
            }
        }
        if (oldKeys.empty()) {
            continue;
        }
        if (recordUndo) {
            for (const TileKey key : oldKeys) {
                captureInto(entry, key);
                spillGrowingEntry(entry);
            }
        }

        std::vector<std::uint32_t> made;   // (ty << 16) | tx des tuiles d'arrivée non vides
        for (int dty = 0; dty < newTy; ++dty) {
            for (int dtx = 0; dtx < newTx; ++dtx) {
                const bool filled =
                    g.kind == GeomKind::Scale
                        ? computeScaledTile(*tileStore_, g, lid, plane.mask, plane.fill, dtx, dty, tileBuf.data(),
                                            srcBuf.data(), acc, axX, axY, plane.height)
                        : computeIntegerTile(*tileStore_, g, lid, plane.mask, plane.fill, dtx, dty, tileBuf.data(),
                                             srcBuf.data(), plane.height);
                if (!filled) {
                    continue;
                }
                tileStore_->write(planeKey(kScratchLayer, dtx, dty, plane.mask, plane.height), tileBuf.data());
                made.push_back((static_cast<std::uint32_t>(dty) << 16) | static_cast<std::uint32_t>(dtx));
            }
        }

        for (const TileKey key : oldKeys) {
            storeTile(key, nullptr);
            dirtyKeys_.insert(key);
        }
        const std::unordered_set<TileKey> had(oldKeys.begin(), oldKeys.end());
        for (const std::uint32_t packed : made) {
            const int dtx = static_cast<int>(packed & 0xFFFFu);
            const int dty = static_cast<int>(packed >> 16);
            const TileKey scratch = planeKey(kScratchLayer, dtx, dty, plane.mask, plane.height);
            const TileKey dst = planeKey(lid, dtx, dty, plane.mask, plane.height);
            if (recordUndo && had.count(dst) == 0u) {
                captureInto(entry, dst);   // tuile vide avant : l'annulation la retire
                spillGrowingEntry(entry);
            }
            tileStore_->read(scratch, tileBuf.data());
            tileStore_->erase(scratch);
            storeTile(dst, tileBuf.data());
            dirtyKeys_.insert(dst);
        }
    }

    const bool sizeChanged = g.dstW != g.srcW || g.dstH != g.srcH;
    if (symmetry_.mode != ES_SYM_NONE) {
        float cx = symmetry_.cx;
        float cy = symmetry_.cy;
        mapPoint(g, symmetry_.cx, symmetry_.cy, cx, cy);
        symmetry_.cx = std::clamp(cx, 0.0f, static_cast<float>(g.dstW));
        symmetry_.cy = std::clamp(cy, 0.0f, static_cast<float>(g.dstH));
    }
    for (LayerState& node : layers_) {
        if (node.has_text) {
            if (recordUndo) {
                entry.canvasTextMetas.emplace_back(node.id, node.text);
            }
            node.has_text = false;
            node.text = TextLayerMeta{};
        }
        if (node.isVector() && node.has_vector) {
            if (recordUndo) {
                UndoEntry::VectorLayerBackup vb;
                vb.id = node.id;
                vb.kind = node.kind;
                vb.hasVector = node.has_vector;
                vb.data = node.vector_data;
                entry.canvasVectorMetas.push_back(std::move(vb));
            }
            const float widthScale = (g.kind == GeomKind::Scale)
                ? (0.5f * (static_cast<float>(g.dstW) / static_cast<float>(g.srcW) +
                           static_cast<float>(g.dstH) / static_cast<float>(g.srcH)))
                : 1.0f;
            for (VectorPath& p : node.vector_data.paths) {
                p.stroke_width = std::clamp(p.stroke_width * widthScale, 0.25f, 4096.0f);
                for (VectorNode& vn : p.nodes) {
                    mapPoint(g, vn.x, vn.y, vn.x, vn.y);
                    mapPoint(g, vn.in_x, vn.in_y, vn.in_x, vn.in_y);
                    mapPoint(g, vn.out_x, vn.out_y, vn.out_x, vn.out_y);
                    vn.width = std::clamp(vn.width * widthScale, 0.25f, 4096.0f);
                }
            }
        }
    }
    cfg_.canvas_w = static_cast<std::uint32_t>(g.dstW);
    cfg_.canvas_h = static_cast<std::uint32_t>(g.dstH);
    tilesX_ = static_cast<std::uint16_t>(newTx);
    tilesY_ = static_cast<std::uint16_t>(newTy);
    for (const LayerState& node : layers_) {
        if (node.isVector() && node.has_vector) {
            rasterizeVectorLayerTiles(node.id, nullptr, nullptr, false);
        }
    }

    // Ce qui dépend des coordonnées de l'ancienne toile est remis à zéro (sélection, guides, humidité, source du clone).
    selection_ = SelectionDesc{};
    input_.setPerspectiveGuides(InputStage::PerspectiveGuides{});
    input_.setShapeGuide(InputStage::ShapeGuide{});
    syncGridSnapToInput();
    clearWetTiles();
    clearLiquifySession();
    cloneSource_ = CloneSourceRecord{};
    cloneOffsetSet_ = false;
    cloneOffsetX_ = 0.0f;
    cloneOffsetY_ = 0.0f;
    gpuDirtyKeys_.clear();
    historyPreview_.reset();

    if (updateBackend && backendReady()) {
        if (sizeChanged) {
            backend_->init(g.dstW, g.dstH);
        }
        backend_->clearWetTiles();
        backend_->clearCloneSource();
        backend_->clearCloneSourceTiles();
        uploadActiveLayerToBackend(true);
        syncBackendLayersAndComposites();
    }
    refreshSelectionVeil(true);

    if (recordUndo) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    return ES_OK;
}

// --- Calques de texte rééditables -----------------------------------------------------------------------

int Engine::textLayerAdd(int parentId, int indexInParent, const es_text_layer_info* info) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    if (parentId < 0 || (parentId > 0 && !isGroupNode(parentId))) {
        return ES_ERR_ARGUMENT;
    }
    const auto parent = static_cast<std::uint32_t>(parentId);
    if (indexInParent < -1 || indexInParent > static_cast<int>(childIndices(parent).size())) {
        return ES_ERR_ARGUMENT;
    }
    TextLayerRecord rec{};
    if (const int rc = fillTextRecord(info, rec); rc != ES_OK) {
        return rc;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) {
        return ES_ERR_LIMIT;
    }
    if (nextLayerId_ > 0xFFFEu) {
        return ES_ERR_MEMORY;
    }
    std::vector<std::uint8_t> font;
    if (!readFontFile(assetSourceDir_.empty() ? docDir_ : assetSourceDir_, rec.fontId, font)) {
        return ES_ERR_IO;
    }
    rec.op = 1;
    rec.layerId = nextLayerId_;
    rec.parentId = parent;
    rec.indexInParent = indexInParent;

    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::TEXT_LAYER, encodeTextLayer(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeTextLayer(rec, true, backendReady());
    if (rc != ES_OK) {
        return rc;
    }
    lastCompletedSeq_ = seq;
    return static_cast<int>(rec.layerId);
}

int Engine::textLayerUpdate(int id, const es_text_layer_info* info) {
    if (const int state = checkGroupOpState(); state != ES_OK) {
        return state;
    }
    const int idx = id > 0 ? findLayerIndex(static_cast<std::uint32_t>(id)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].has_text) {
        return ES_ERR_ARGUMENT;
    }
    TextLayerRecord rec{};
    if (const int rc = fillTextRecord(info, rec); rc != ES_OK) {
        return rc;
    }
    if (metaFromRecord(rec) == layers_[static_cast<std::size_t>(idx)].text) {
        return ES_OK;
    }
    std::vector<std::uint8_t> font;
    if (!readFontFile(assetSourceDir_.empty() ? docDir_ : assetSourceDir_, rec.fontId, font)) {
        return ES_ERR_IO;
    }
    rec.op = 2;
    rec.layerId = static_cast<std::uint32_t>(id);

    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::TEXT_LAYER, encodeTextLayer(rec), &seq);
    if (jrc != ES_OK) {
        return jrc;
    }
    const int rc = executeTextLayer(rec, true, backendReady());
    if (rc == ES_OK) {
        lastCompletedSeq_ = seq;
    }
    return rc;
}

int Engine::textLayerGet(int id, es_text_layer_info* out) const {
    if (!docOpen_ || !tileStore_) {
        return ES_ERR_STATE;
    }
    if (out == nullptr || out->struct_size < sizeof(es_text_layer_info)) {
        return ES_ERR_ARGUMENT;
    }
    const LayerState* node = id > 0 ? findNode(static_cast<std::uint32_t>(id)) : nullptr;
    if (node == nullptr || !node->has_text) {
        return ES_ERR_ARGUMENT;
    }
    const TextLayerMeta& m = node->text;
    out->x = m.x;
    out->y = m.y;
    out->font_px = m.font_px;
    out->angle_deg = m.angle_deg;
    out->argb = m.argb;
    out->align = m.align;
    copyUtf8(out->font_id, sizeof(out->font_id), m.font_id);
    copyUtf8(out->utf8_text, sizeof(out->utf8_text), m.utf8_text);
    return ES_OK;
}

// Add : insère le calque (étape de structure, l'annulation le retire) puis le rastérise.
// Update : remplace les méta-données et re-rastérise ; l'étape garde les tuiles d'avant et, dans layerState, l'état
// du calque d'avant (layerChange reste None).
int Engine::executeTextLayer(const TextLayerRecord& rec, bool recordUndo, bool updateBackend) {
    const TextLayerMeta meta = metaFromRecord(rec);
    UndoEntry entry;

    if (rec.op == 1u) {
        if (rec.layerId == 0 || rec.layerId > 0xFFFFu || findLayerIndex(rec.layerId) >= 0 ||
            (rec.parentId != 0 && !isGroupNode(static_cast<int>(rec.parentId)))) {
            return ES_ERR_ARGUMENT;
        }
        LayerState node;
        node.id = rec.layerId;
        node.kind = kNodeLayer;
        node.parent_id = rec.parentId;
        node.opacity = 1.0f;
        node.blend_mode = ES_BLEND_NORMAL;
        node.visible = true;
        node.name = layerNameFromText(rec.utf8Text);
        node.has_text = true;
        node.text = meta;
        layers_.insert(layers_.begin() + flatPositionForChild(rec.parentId, rec.indexInParent), node);
        renumberLayers();
        nextLayerId_ = std::max(nextLayerId_, rec.layerId + 1u);
        entry.layerChange = LayerChange::Structure;
        entry.tree.takeOut.push_back(rec.layerId);
        entry.tree.activeLayerId = activeLayerId_;
        entry.tree.activeAfterId = activeLayerId_;
        rasterizeTextLayerToTiles(rec.layerId, meta, recordUndo ? &entry : nullptr);
    } else if (rec.op == 2u) {
        const int idx = findLayerIndex(rec.layerId);
        if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].has_text) {
            return ES_ERR_CORRUPTED;
        }
        entry.layerState = layers_[static_cast<std::size_t>(idx)];
        rasterizeTextLayerToTiles(rec.layerId, meta, recordUndo ? &entry : nullptr);
        layers_[static_cast<std::size_t>(idx)].text = meta;
    } else {
        return ES_ERR_CORRUPTED;
    }

    if (updateBackend && backendReady()) {
        if (rec.layerId == activeLayerId_) {
            uploadActiveLayerToBackend(true);
        }
        syncBackendLayersAndComposites();
    }
    if (recordUndo) {
        entry.spilled = false;
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    return ES_OK;
}

void Engine::clearLayerPixelTiles(std::uint32_t layerId, UndoEntry* undoEntry) {
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const TileKey key = planeKey(lid, tx, ty, false);
            if (tileStore_->state(key) == TileState::Empty) {
                continue;
            }
            if (undoEntry != nullptr) {
                captureInto(*undoEntry, key);
                spillGrowingEntry(*undoEntry);
            }
            storeTile(key, nullptr);
            dirtyKeys_.insert(key);
        }
    }
}

// Sans police lisible (rejeu sur un autre appareil), le calque reste vide : le document s'ouvre quand même.
void Engine::rasterizeTextLayerToTiles(std::uint32_t layerId, const TextLayerMeta& meta, UndoEntry* undoEntry) {
    clearLayerPixelTiles(layerId, undoEntry);
    std::vector<std::uint8_t> font;
    if (!readFontFile(assetSourceDir_.empty() ? docDir_ : assetSourceDir_, meta.font_id, font)) {
        return;
    }
    const int cw = static_cast<int>(cfg_.canvas_w);
    const int ch = static_cast<int>(cfg_.canvas_h);
    RasterizedText rast;
    if (!rasterizeUtf8Text(font.data(), font.size(), meta.utf8_text.c_str(), meta.x, meta.y, meta.font_px, meta.align,
                           meta.angle_deg, cw, ch, rast) ||
        rast.w == 0 || rast.h == 0 || rast.alpha.empty()) {
        return;
    }
    const int bx0 = std::max(0, static_cast<int>(rast.x0));
    const int by0 = std::max(0, static_cast<int>(rast.y0));
    const int bx1 = std::min(cw, static_cast<int>(rast.x0) + static_cast<int>(rast.w));
    const int by1 = std::min(ch, static_cast<int>(rast.y0) + static_cast<int>(rast.h));
    if (bx1 <= bx0 || by1 <= by0) {
        return;
    }

    std::unordered_set<TileKey> captured;
    if (undoEntry != nullptr) {
        for (const UndoTileSnapshot& snap : undoEntry->tiles) {
            captured.insert(snap.key);
        }
    }
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);
    const std::uint8_t baseA = static_cast<std::uint8_t>((meta.argb >> 24u) & 0xFFu);
    const std::uint8_t baseR = static_cast<std::uint8_t>((meta.argb >> 16u) & 0xFFu);
    const std::uint8_t baseG = static_cast<std::uint8_t>((meta.argb >> 8u) & 0xFFu);
    const std::uint8_t baseB = static_cast<std::uint8_t>(meta.argb & 0xFFu);
    std::vector<std::uint8_t> tile(kTileBytes);
    for (int ty = by0 / kTile; ty <= (by1 - 1) / kTile; ++ty) {
        for (int tx = bx0 / kTile; tx <= (bx1 - 1) / kTile; ++tx) {
            std::fill(tile.begin(), tile.end(), std::uint8_t{0});
            bool any = false;
            const int y0 = std::max(by0, ty * kTile);
            const int y1 = std::min(by1, (ty + 1) * kTile);
            const int x0 = std::max(bx0, tx * kTile);
            const int x1 = std::min(bx1, (tx + 1) * kTile);
            for (int cy = y0; cy < y1; ++cy) {
                for (int cx = x0; cx < x1; ++cx) {
                    const std::uint8_t ga = rast.alpha[static_cast<std::size_t>(cy - rast.y0) * rast.w +
                                                       static_cast<std::size_t>(cx - rast.x0)];
                    if (ga == 0u) {
                        continue;
                    }
                    const std::uint8_t a = pixel_math::mul255(baseA, ga);
                    if (a == 0u) {
                        continue;
                    }
                    const std::size_t pi = (static_cast<std::size_t>(cy - ty * kTile) * kTile +
                                            static_cast<std::size_t>(cx - tx * kTile)) * 4u;
                    tile[pi] = pixel_math::mul255(baseR, a);
                    tile[pi + 1u] = pixel_math::mul255(baseG, a);
                    tile[pi + 2u] = pixel_math::mul255(baseB, a);
                    tile[pi + 3u] = a;
                    any = true;
                }
            }
            if (!any) {
                continue;
            }
            const TileKey key = planeKey(lid, tx, ty, false);
            if (undoEntry != nullptr && captured.count(key) == 0u) {
                captureInto(*undoEntry, key);   // tuile vide avant : l'annulation la retire
                spillGrowingEntry(*undoEntry);
                captured.insert(key);
            }
            storeTile(key, tile.data());
            dirtyKeys_.insert(key);
        }
    }
}

} // namespace esquisse
