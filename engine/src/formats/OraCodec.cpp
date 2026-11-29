#include "formats/OraCodec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string_view>

#include "formats/PngCodec.hpp"
#include "formats/Premul.hpp"
#include "formats/ZipCodec.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats {
namespace {

constexpr std::uint64_t kMaxXmlBytes = 4u * 1024u * 1024u;
constexpr int kMaxXmlDepth = 64;
constexpr std::size_t kMaxOraLayers = 2048;

std::string xmlEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFFu) {
        return;
    }
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

std::string xmlUnescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out.push_back(s[i]);
            continue;
        }
        const std::size_t semi = s.find(';', i + 1);
        if (semi == std::string_view::npos || semi - i > 16) {
            out.push_back(s[i]);
            continue;
        }
        const std::string_view ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out.push_back('&');
        else if (ent == "lt") out.push_back('<');
        else if (ent == "gt") out.push_back('>');
        else if (ent == "quot") out.push_back('"');
        else if (ent == "apos") out.push_back('\'');
        else if (!ent.empty() && ent[0] == '#') {
            std::uint32_t cp = 0;
            bool ok = false;
            if (ent.size() >= 2 && (ent[1] == 'x' || ent[1] == 'X')) {
                char* endp = nullptr;
                std::string tmp(ent.substr(2));
                const unsigned long v = std::strtoul(tmp.c_str(), &endp, 16);
                ok = (endp != tmp.c_str() && *endp == '\0');
                cp = static_cast<std::uint32_t>(v);
            } else {
                char* endp = nullptr;
                std::string tmp(ent.substr(1));
                const unsigned long v = std::strtoul(tmp.c_str(), &endp, 10);
                ok = (endp != tmp.c_str() && *endp == '\0');
                cp = static_cast<std::uint32_t>(v);
            }
            if (ok) {
                appendUtf8(out, cp);
            } else {
                out.push_back('&');
                continue;
            }
        } else {
            out.push_back('&');
            continue;
        }
        i = semi;
    }
    return out;
}

bool parseIntAttr(std::string_view s, int& out) {
    if (s.empty()) return false;
    std::string tmp(s);
    char* endp = nullptr;
    const long v = std::strtol(tmp.c_str(), &endp, 10);
    if (endp == tmp.c_str() || *endp != '\0') return false;
    if (v < -1000000 || v > 1000000) return false;
    out = static_cast<int>(v);
    return true;
}

bool parseFloatAttr(std::string_view s, float& out) {
    if (s.empty()) return false;
    std::string tmp(s);
    char* endp = nullptr;
    const float v = std::strtof(tmp.c_str(), &endp);
    if (endp == tmp.c_str() || *endp != '\0' || !std::isfinite(v)) return false;
    out = std::clamp(v, 0.0f, 1.0f);
    return true;
}

struct XmlAttr {
    std::string name;
    std::string value;
};

struct ParsedOraLayer {
    OraLayerImport meta;
    std::string src;
};

struct StackContext {
    int x = 0;
    int y = 0;
    float opacity = 1.0f;
    bool visible = true;
};

class OraStackXmlParser {
public:
    explicit OraStackXmlParser(std::string_view xml, FormatStatus& status)
        : xml_(xml), status_(status) {}

    bool parse() {
        while (pos_ < xml_.size()) {
            skipSpace();
            if (pos_ >= xml_.size()) break;
            if (xml_[pos_] != '<') {
                // Texte libre ignoré
                const std::size_t next = xml_.find('<', pos_);
                pos_ = (next == std::string_view::npos) ? xml_.size() : next;
                continue;
            }
            if (startsWith("<?")) {
                const std::size_t end = xml_.find("?>", pos_ + 2);
                if (end == std::string_view::npos) return fail("Déclaration XML non fermée");
                pos_ = end + 2;
                continue;
            }
            if (startsWith("<!--")) {
                const std::size_t end = xml_.find("-->", pos_ + 4);
                if (end == std::string_view::npos) return fail("Commentaire XML non fermé");
                pos_ = end + 3;
                continue;
            }
            if (startsWith("<![CDATA[")) {
                const std::size_t end = xml_.find("]]>", pos_ + 9);
                if (end == std::string_view::npos) return fail("Section CDATA non fermée");
                pos_ = end + 3;
                continue;
            }
            if (startsWith("</")) {
                pos_ += 2;
                const std::string_view tag = readName();
                if (tag.empty()) return fail("Balise fermante XML invalide");
                skipSpace();
                if (pos_ >= xml_.size() || xml_[pos_] != '>') {
                    return fail("Balise fermante XML mal formée");
                }
                ++pos_;
                if (openTags_.empty() || openTags_.back() != tag) {
                    return fail("Balises XML non appariées");
                }
                openTags_.pop_back();
                if (tag == "stack" && stackDepth_ > 0) {
                    --stackDepth_;
                    if (!groupStack_.empty()) {
                        groupStack_.pop_back();
                    }
                }
                continue;
            }

            // Balise ouvrante ou auto-fermante
            ++pos_;
            const std::string_view tag = readName();
            if (tag.empty()) return fail("Nom de balise XML vide");

            std::vector<XmlAttr> attrs;
            bool selfClosing = false;
            if (!readAttributes(attrs, selfClosing)) {
                return false;
            }

            if (!handleStartTag(tag, attrs, selfClosing)) {
                return false;
            }

            if (!selfClosing) {
                if (static_cast<int>(openTags_.size()) >= kMaxXmlDepth) {
                    return fail("Profondeur XML maximale dépassée");
                }
                openTags_.emplace_back(tag);
            }
        }

        if (!openTags_.empty()) {
            return fail("Balise XML non fermée en fin de document");
        }
        if (!hasImage_ || width_ <= 0 || height_ <= 0) {
            return fail("Élément <image> absent ou dimensions invalides dans stack.xml");
        }
        return true;
    }

    int width() const { return width_; }
    int height() const { return height_; }
    std::vector<ParsedOraLayer>& layersTopToBottom() { return layers_; }

private:
    bool fail(std::string msg) {
        status_ = FormatStatus::fail(FormatError::Corrupted, std::move(msg));
        return false;
    }

    bool startsWith(std::string_view prefix) const {
        return xml_.substr(pos_, prefix.size()) == prefix;
    }

    void skipSpace() {
        while (pos_ < xml_.size() &&
               (xml_[pos_] == ' ' || xml_[pos_] == '\t' || xml_[pos_] == '\n' || xml_[pos_] == '\r')) {
            ++pos_;
        }
    }

    std::string_view readName() {
        const std::size_t start = pos_;
        while (pos_ < xml_.size()) {
            const char c = xml_[pos_];
            if (std::isalnum(static_cast<unsigned char>(c)) ||
                c == '_' || c == '-' || c == ':' || c == '.') {
                ++pos_;
            } else {
                break;
            }
        }
        return xml_.substr(start, pos_ - start);
    }

    bool readAttributes(std::vector<XmlAttr>& attrs, bool& selfClosing) {
        selfClosing = false;
        while (pos_ < xml_.size()) {
            skipSpace();
            if (pos_ >= xml_.size()) return fail("Balise XML tronquée");
            if (xml_[pos_] == '/') {
                ++pos_;
                if (pos_ >= xml_.size() || xml_[pos_] != '>') {
                    return fail("Fin de balise auto-fermante invalide");
                }
                ++pos_;
                selfClosing = true;
                return true;
            }
            if (xml_[pos_] == '>') {
                ++pos_;
                return true;
            }
            const std::string_view name = readName();
            if (name.empty()) return fail("Attribut XML invalide");
            skipSpace();
            if (pos_ >= xml_.size() || xml_[pos_] != '=') {
                return fail("Signe '=' manquant dans attribut XML");
            }
            ++pos_;
            skipSpace();
            if (pos_ >= xml_.size() || (xml_[pos_] != '"' && xml_[pos_] != '\'')) {
                return fail("Guillemet manquant sur valeur d'attribut XML");
            }
            const char quote = xml_[pos_++];
            const std::size_t valStart = pos_;
            const std::size_t valEnd = xml_.find(quote, pos_);
            if (valEnd == std::string_view::npos) {
                return fail("Valeur d'attribut XML non fermée");
            }
            pos_ = valEnd + 1;
            if (attrs.size() < 64) {
                attrs.push_back({std::string(name), xmlUnescape(xml_.substr(valStart, valEnd - valStart))});
            }
        }
        return fail("Fin de balise XML manquante");
    }

    static std::string_view findAttr(const std::vector<XmlAttr>& attrs, std::string_view name) {
        for (const auto& a : attrs) {
            if (a.name == name) return a.value;
        }
        return {};
    }

    bool handleStartTag(std::string_view tag, const std::vector<XmlAttr>& attrs, bool selfClosing) {
        if (tag == "image") {
            if (hasImage_) return fail("Plusieurs balises <image> dans stack.xml");
            int w = 0, h = 0;
            if (!parseIntAttr(findAttr(attrs, "w"), w) || !parseIntAttr(findAttr(attrs, "h"), h)) {
                return fail("Attributs w/h manquants ou invalides dans <image>");
            }
            if (w <= 0 || h <= 0 ||
                static_cast<std::uint32_t>(w) > kMaxImageDimension ||
                static_cast<std::uint32_t>(h) > kMaxImageDimension) {
                status_ = FormatStatus::fail(FormatError::LimitExceeded, "Dimensions OpenRaster hors limites");
                return false;
            }
            width_ = w;
            height_ = h;
            hasImage_ = true;
            return true;
        }

        if (tag == "stack") {
            StackContext ctx = groupStack_.empty() ? StackContext{} : groupStack_.back();
            if (stackDepth_ > 0) {
                int sx = 0, sy = 0;
                if (const auto ax = findAttr(attrs, "x"); !ax.empty() && parseIntAttr(ax, sx)) {
                    ctx.x += sx;
                }
                if (const auto ay = findAttr(attrs, "y"); !ay.empty() && parseIntAttr(ay, sy)) {
                    ctx.y += sy;
                }
                float sop = 1.0f;
                if (const auto aop = findAttr(attrs, "opacity"); !aop.empty() && parseFloatAttr(aop, sop)) {
                    ctx.opacity *= sop;
                }
                const auto avis = findAttr(attrs, "visibility");
                if (avis == "hidden") {
                    ctx.visible = false;
                }
                const auto acop = findAttr(attrs, "composite-op");
                if (!acop.empty() && acop != "svg:src-over") {
                    status_.addWarning("Pile imbriquée aplatie : mode de fusion de groupe '" +
                                       std::string(acop) + "' ignoré");
                }
            }
            if (!selfClosing) {
                ++stackDepth_;
                groupStack_.push_back(ctx);
            }
            return true;
        }

        if (tag == "layer") {
            if (layers_.size() >= kMaxOraLayers) {
                status_ = FormatStatus::fail(FormatError::LimitExceeded, "Trop de calques dans le fichier OpenRaster");
                return false;
            }
            const StackContext ctx = groupStack_.empty() ? StackContext{} : groupStack_.back();
            ParsedOraLayer layer;
            layer.meta.name = std::string(findAttr(attrs, "name"));
            layer.src = std::string(findAttr(attrs, "src"));
            int lx = 0, ly = 0;
            if (const auto ax = findAttr(attrs, "x"); !ax.empty() && parseIntAttr(ax, lx)) {
                layer.meta.x = lx;
            }
            if (const auto ay = findAttr(attrs, "y"); !ay.empty() && parseIntAttr(ay, ly)) {
                layer.meta.y = ly;
            }
            layer.meta.x += ctx.x;
            layer.meta.y += ctx.y;

            float op = 1.0f;
            if (const auto aop = findAttr(attrs, "opacity"); !aop.empty() && parseFloatAttr(aop, op)) {
                layer.meta.opacity = op;
            }
            layer.meta.opacity *= ctx.opacity;

            const auto avis = findAttr(attrs, "visibility");
            const bool layerVis = (avis != "hidden");
            layer.meta.visible = layerVis && ctx.visible;

            const auto acop = findAttr(attrs, "composite-op");
            if (!fileBlendModeFromOra(acop, layer.meta.blendMode)) {
                status_.addWarning("Mode de fusion OpenRaster inconnu '" + std::string(acop) +
                                   "', repli sur Normal");
            }
            layers_.push_back(std::move(layer));
            return true;
        }

        if (tag == "text") {
            status_.addWarning("Élément OpenRaster <text> non pris en charge, ignoré");
        }
        // Tout autre élément inconnu est ignoré sans erreur.
        return true;
    }

    std::string_view xml_;
    FormatStatus& status_;
    std::size_t pos_ = 0;
    bool hasImage_ = false;
    int width_ = 0;
    int height_ = 0;
    int stackDepth_ = 0;
    std::vector<std::string> openTags_;
    std::vector<StackContext> groupStack_;
    std::vector<ParsedOraLayer> layers_;
};

/// Écrit une couche PNG vers un TileSink en tenant compte d'un décalage (offsetX, offsetY).
FormatStatus streamPngToCanvasTiles(SequentialSource& pngStream, int canvasW, int canvasH,
                                    int offsetX, int offsetY, TileSink& sink) {
    PngStreamReader reader;
    FormatStatus st = reader.begin(pngStream);
    if (!st.ok) return st;

    const int lw = reader.width();
    const int lh = reader.height();
    const int tilesX = (canvasW + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);

    std::vector<std::uint8_t> scanline(static_cast<std::size_t>(lw) * 4u);
    std::vector<std::uint8_t> tileRowBuf(static_cast<std::size_t>(tilesX) * kTileBytes, 0);
    std::vector<bool> tileTouched(static_cast<std::size_t>(tilesX), false);
    int currentTy = -1;

    auto flushCurrentTy = [&]() {
        if (currentTy < 0) return;
        for (int tx = 0; tx < tilesX; ++tx) {
            if (tileTouched[static_cast<std::size_t>(tx)]) {
                sink.writeTile(tx, currentTy, tileRowBuf.data() + static_cast<std::size_t>(tx) * kTileBytes);
            }
        }
        std::fill(tileRowBuf.begin(), tileRowBuf.end(), std::uint8_t{0});
        std::fill(tileTouched.begin(), tileTouched.end(), false);
    };

    for (int py = 0; py < lh; ++py) {
        st = reader.readRow(scanline.data());
        if (!st.ok) return st;

        const int cy = offsetY + py;
        if (cy < 0 || cy >= canvasH) {
            continue;
        }
        const int ty = cy / static_cast<int>(kTileHeight);
        const int inTileY = cy % static_cast<int>(kTileHeight);

        if (ty != currentTy) {
            flushCurrentTy();
            currentTy = ty;
        }

        const int pxStart = std::max(0, -offsetX);
        const int pxEnd = std::min(lw, canvasW - offsetX);
        for (int px = pxStart; px < pxEnd; ++px) {
            const int cx = offsetX + px;
            const int tx = cx / static_cast<int>(kTileWidth);
            const int inTileX = cx % static_cast<int>(kTileWidth);
            std::uint8_t* dst = tileRowBuf.data() +
                static_cast<std::size_t>(tx) * kTileBytes +
                (static_cast<std::size_t>(inTileY) * kTileWidth + static_cast<std::size_t>(inTileX)) * 4u;
            straightToPremul(scanline.data() + static_cast<std::size_t>(px) * 4u, dst);
            tileTouched[static_cast<std::size_t>(tx)] = true;
        }
    }

    flushCurrentTy();
    return reader.finish();
}

} // namespace

FormatStatus exportOra(int canvasWidth, int canvasHeight,
                       const std::vector<OraLayerExport>& layersBottomToTop,
                       ByteSink& sink) {
    if (canvasWidth <= 0 || canvasHeight <= 0 ||
        static_cast<std::uint32_t>(canvasWidth) > kMaxImageDimension ||
        static_cast<std::uint32_t>(canvasHeight) > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Dimensions OpenRaster invalides");
    }
    if (layersBottomToTop.size() > kMaxOraLayers) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Nombre de calques OpenRaster excessif");
    }
    for (const auto& l : layersBottomToTop) {
        if (!l.source || l.source->width() <= 0 || l.source->height() <= 0) {
            return FormatStatus::fail(FormatError::InvalidArgument, "Source de calque OpenRaster invalide");
        }
    }

    ZipWriter zip;
    FormatStatus st = zip.begin(sink);
    if (!st.ok) return st;

    // 1. mimetype en premier, non compressé
    static constexpr char kMime[] = "image/openraster";
    st = zip.writeEntry("mimetype", kMime, sizeof(kMime) - 1, false);
    if (!st.ok) return st;

    // 2. stack.xml (les calques sont listés du haut vers le bas)
    std::ostringstream xml;
    xml << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml << "<image version=\"0.0.5\" w=\"" << canvasWidth << "\" h=\"" << canvasHeight << "\">\n";
    xml << "  <stack>\n";
    for (std::size_t rev = layersBottomToTop.size(); rev > 0; --rev) {
        const std::size_t idx = rev - 1;
        const auto& l = layersBottomToTop[idx];
        const float op = std::clamp(l.opacity, 0.0f, 1.0f);
        xml << "    <layer name=\"" << xmlEscape(l.name)
            << "\" src=\"data/layer" << idx << ".png\""
            << " x=\"" << l.x << "\" y=\"" << l.y << "\""
            << " opacity=\"" << op << "\""
            << " visibility=\"" << (l.visible ? "visible" : "hidden") << "\""
            << " composite-op=\"" << oraCompositeOpName(l.blendMode) << "\"/>\n";
    }
    xml << "  </stack>\n";
    xml << "</image>\n";
    const std::string xmlStr = xml.str();
    st = zip.writeEntry("stack.xml", xmlStr.data(), xmlStr.size(), true);
    if (!st.ok) return st;

    // 3. data/layerN.png en flux
    for (std::size_t i = 0; i < layersBottomToTop.size(); ++i) {
        const std::string entryName = "data/layer" + std::to_string(i) + ".png";
        st = zip.beginEntry(entryName, false);
        if (!st.ok) return st;
        st = exportPng(*layersBottomToTop[i].source, zip.entrySink(), true);
        if (!st.ok) return st;
        st = zip.endEntry();
        if (!st.ok) return st;
    }

    // 4. mergedimage.png et réduction de Thumbnails/thumbnail.png dans le même passage
    int thumbW = canvasWidth;
    int thumbH = canvasHeight;
    if (std::max(canvasWidth, canvasHeight) > 256) {
        if (canvasWidth >= canvasHeight) {
            thumbW = 256;
            thumbH = std::max(1, static_cast<int>(std::lround(
                static_cast<double>(canvasHeight) * 256.0 / static_cast<double>(canvasWidth))));
        } else {
            thumbH = 256;
            thumbW = std::max(1, static_cast<int>(std::lround(
                static_cast<double>(canvasWidth) * 256.0 / static_cast<double>(canvasHeight))));
        }
    }
    std::vector<std::uint64_t> thumbAcc(static_cast<std::size_t>(thumbW) * static_cast<std::size_t>(thumbH) * 5u, 0);

    st = zip.beginEntry("mergedimage.png", false);
    if (!st.ok) return st;

    PngStreamWriter mergedPng;
    st = mergedPng.begin(canvasWidth, canvasHeight, zip.entrySink(), true);
    if (!st.ok) return st;

    const int tilesX = (canvasWidth + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);
    const int tilesY = (canvasHeight + static_cast<int>(kTileHeight) - 1) / static_cast<int>(kTileHeight);

    std::vector<std::uint8_t> mergedRowBuf(static_cast<std::size_t>(tilesX) * kTileBytes, 0);
    std::vector<std::uint8_t> layerTileBuf(kTileBytes, 0);
    std::vector<std::uint8_t> straightRow(static_cast<std::size_t>(canvasWidth) * 4u);

    for (int ty = 0; ty < tilesY; ++ty) {
        std::fill(mergedRowBuf.begin(), mergedRowBuf.end(), std::uint8_t{0});
        const int cy0 = ty * static_cast<int>(kTileHeight);
        const int rowsInStrip = std::min(static_cast<int>(kTileHeight), canvasHeight - cy0);
        const int cy1 = cy0 + rowsInStrip;

        for (const auto& layer : layersBottomToTop) {
            if (!layer.visible || layer.opacity <= 0.0f) {
                continue;
            }
            const int lw = layer.source->width();
            const int lh = layer.source->height();
            const int ix0 = std::max(0, layer.x);
            const int ix1 = std::min(canvasWidth, layer.x + lw);
            const int iy0 = std::max(cy0, layer.y);
            const int iy1 = std::min(cy1, layer.y + lh);
            if (ix0 >= ix1 || iy0 >= iy1) {
                continue;
            }

            const int ltxStart = (ix0 - layer.x) / static_cast<int>(kTileWidth);
            const int ltxEnd = (ix1 - 1 - layer.x) / static_cast<int>(kTileWidth);
            const int ltyStart = (iy0 - layer.y) / static_cast<int>(kTileHeight);
            const int ltyEnd = (iy1 - 1 - layer.y) / static_cast<int>(kTileHeight);

            for (int lty = ltyStart; lty <= ltyEnd; ++lty) {
                const int tileCanvasY0 = std::max(iy0, layer.y + lty * static_cast<int>(kTileHeight));
                const int tileCanvasY1 = std::min(iy1, layer.y + (lty + 1) * static_cast<int>(kTileHeight));
                for (int ltx = ltxStart; ltx <= ltxEnd; ++ltx) {
                    if (!layer.source->readTile(ltx, lty, layerTileBuf.data())) {
                        return FormatStatus::fail(FormatError::IoError, "Échec de lecture tuile OpenRaster");
                    }
                    const int tileCanvasX0 = std::max(ix0, layer.x + ltx * static_cast<int>(kTileWidth));
                    const int tileCanvasX1 = std::min(ix1, layer.x + (ltx + 1) * static_cast<int>(kTileWidth));

                    for (int cy = tileCanvasY0; cy < tileCanvasY1; ++cy) {
                        const int srcY = (cy - layer.y) % static_cast<int>(kTileHeight);
                        const int dstY = cy - cy0;
                        for (int cx = tileCanvasX0; cx < tileCanvasX1; ++cx) {
                            const int srcX = (cx - layer.x) % static_cast<int>(kTileWidth);
                            const int tx = cx / static_cast<int>(kTileWidth);
                            const int dstX = cx % static_cast<int>(kTileWidth);
                            const std::uint8_t* srcPx = layerTileBuf.data() +
                                (static_cast<std::size_t>(srcY) * kTileWidth + static_cast<std::size_t>(srcX)) * 4u;
                            std::uint8_t* dstPx = mergedRowBuf.data() +
                                static_cast<std::size_t>(tx) * kTileBytes +
                                (static_cast<std::size_t>(dstY) * kTileWidth + static_cast<std::size_t>(dstX)) * 4u;
                            blendPremulPixel(dstPx, srcPx, layer.opacity, layer.blendMode);
                        }
                    }
                }
            }
        }

        // Écrit les lignes du composite et alimente la miniature dans le même passage
        for (int ly = 0; ly < rowsInStrip; ++ly) {
            const int cy = cy0 + ly;
            const int thumbY = static_cast<int>(
                (static_cast<std::uint64_t>(cy) * static_cast<std::uint64_t>(thumbH)) /
                static_cast<std::uint64_t>(canvasHeight));

            for (int tx = 0; tx < tilesX; ++tx) {
                const std::uint8_t* tileRow = mergedRowBuf.data() +
                    static_cast<std::size_t>(tx) * kTileBytes +
                    static_cast<std::size_t>(ly) * kTileWidth * kTileChannels;
                const int xStart = tx * static_cast<int>(kTileWidth);
                const int cols = std::min(static_cast<int>(kTileWidth), canvasWidth - xStart);
                for (int lx = 0; lx < cols; ++lx) {
                    const int cx = xStart + lx;
                    const std::uint8_t* p = tileRow + static_cast<std::size_t>(lx) * 4u;
                    premulToStraight(p, straightRow.data() + static_cast<std::size_t>(cx) * 4u);

                    const int thumbX = static_cast<int>(
                        (static_cast<std::uint64_t>(cx) * static_cast<std::uint64_t>(thumbW)) /
                        static_cast<std::uint64_t>(canvasWidth));
                    const std::size_t accIdx =
                        (static_cast<std::size_t>(thumbY) * static_cast<std::size_t>(thumbW) +
                         static_cast<std::size_t>(thumbX)) * 5u;
                    thumbAcc[accIdx + 0] += p[0];
                    thumbAcc[accIdx + 1] += p[1];
                    thumbAcc[accIdx + 2] += p[2];
                    thumbAcc[accIdx + 3] += p[3];
                    thumbAcc[accIdx + 4] += 1u;
                }
            }
            st = mergedPng.writeRow(straightRow.data());
            if (!st.ok) return st;
        }
    }

    st = mergedPng.finish();
    if (!st.ok) return st;
    st = zip.endEntry();
    if (!st.ok) return st;

    // 5. Thumbnails/thumbnail.png depuis les accumulateurs déjà calculés
    st = zip.beginEntry("Thumbnails/thumbnail.png", false);
    if (!st.ok) return st;

    PngStreamWriter thumbPng;
    st = thumbPng.begin(thumbW, thumbH, zip.entrySink(), true);
    if (!st.ok) return st;

    std::vector<std::uint8_t> thumbRow(static_cast<std::size_t>(thumbW) * 4u);
    for (int y = 0; y < thumbH; ++y) {
        for (int x = 0; x < thumbW; ++x) {
            const std::size_t accIdx =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(thumbW) +
                 static_cast<std::size_t>(x)) * 5u;
            const std::uint64_t cnt = thumbAcc[accIdx + 4];
            if (cnt == 0) {
                std::memset(thumbRow.data() + static_cast<std::size_t>(x) * 4u, 0, 4);
            } else {
                const std::uint8_t premul[4] = {
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (thumbAcc[accIdx + 0] + cnt / 2) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (thumbAcc[accIdx + 1] + cnt / 2) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (thumbAcc[accIdx + 2] + cnt / 2) / cnt)),
                    static_cast<std::uint8_t>(std::min<std::uint64_t>(255u, (thumbAcc[accIdx + 3] + cnt / 2) / cnt))
                };
                premulToStraight(premul, thumbRow.data() + static_cast<std::size_t>(x) * 4u);
            }
        }
        st = thumbPng.writeRow(thumbRow.data());
        if (!st.ok) return st;
    }

    st = thumbPng.finish();
    if (!st.ok) return st;
    st = zip.endEntry();
    if (!st.ok) return st;

    return zip.finish();
}

FormatStatus importOra(ByteSource& source, OraLayerReceiver& receiver) {
    ZipReader zip;
    FormatStatus st = zip.open(source);
    if (!st.ok) return st;

    FormatStatus result = FormatStatus::success();

    const int mimeIdx = zip.findEntry("mimetype");
    if (mimeIdx < 0) {
        result.addWarning("Entrée 'mimetype' absente de l'archive OpenRaster");
    } else {
        std::vector<std::uint8_t> mimeData;
        st = zip.readEntryToMemory(static_cast<std::size_t>(mimeIdx), mimeData, 256u);
        if (!st.ok) return st;
        std::string_view mimeView(reinterpret_cast<const char*>(mimeData.data()), mimeData.size());
        while (!mimeView.empty() && (mimeView.back() == '\n' || mimeView.back() == '\r' || mimeView.back() == ' ')) {
            mimeView.remove_suffix(1);
        }
        if (mimeView != "image/openraster") {
            result.addWarning("Type MIME inattendu dans OpenRaster : '" + std::string(mimeView) + "'");
        }
    }

    const int stackIdx = zip.findEntry("stack.xml");
    if (stackIdx < 0) {
        return FormatStatus::fail(FormatError::Corrupted, "Fichier stack.xml manquant dans l'archive OpenRaster");
    }
    std::vector<std::uint8_t> xmlBytes;
    st = zip.readEntryToMemory(static_cast<std::size_t>(stackIdx), xmlBytes, kMaxXmlBytes);
    if (!st.ok) return st;

    std::string_view xmlView(reinterpret_cast<const char*>(xmlBytes.data()), xmlBytes.size());
    OraStackXmlParser parser(xmlView, result);
    if (!parser.parse()) {
        return result;
    }

    const int canvasW = parser.width();
    const int canvasH = parser.height();
    receiver.onCanvasSize(canvasW, canvasH);

    auto& parsedLayers = parser.layersTopToBottom();
    // Restitue de bas en haut (l'ordre OpenRaster dans stack.xml est de haut en bas)
    for (std::size_t rev = parsedLayers.size(); rev > 0; --rev) {
        const auto& layer = parsedLayers[rev - 1];
        if (layer.src.empty()) {
            result.addWarning("Calque '" + layer.meta.name + "' sans attribut src ignoré");
            continue;
        }
        const int entryIdx = zip.findEntry(layer.src);
        if (entryIdx < 0) {
            return FormatStatus::fail(FormatError::Corrupted,
                                      "Image de calque introuvable dans le .ora : " + layer.src);
        }

        TileSink* sink = receiver.beginLayer(layer.meta);
        if (!sink) {
            continue;
        }

        ZipEntryStream pngStream;
        st = zip.openEntry(static_cast<std::size_t>(entryIdx), pngStream);
        if (!st.ok) return st;

        st = streamPngToCanvasTiles(pngStream, canvasW, canvasH,
                                    layer.meta.x, layer.meta.y, *sink);
        if (!st.ok) return st;
        if (pngStream.hasError()) {
            return pngStream.status();
        }
        receiver.endLayer(layer.meta, sink);
    }

    return result;
}

} // namespace esquisse::formats
