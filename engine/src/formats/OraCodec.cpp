#include "formats/OraCodec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

#include "formats/NodeTree.hpp"
#include "formats/PerceptualHash.hpp"
#include "formats/PngCodec.hpp"
#include "formats/Premul.hpp"
#include "formats/ZipCodec.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats {
namespace {

constexpr std::uint64_t kMaxXmlBytes = 4u * 1024u * 1024u;
constexpr std::uint64_t kMaxProofBytes = 16u * 1024u * 1024u;
constexpr std::uint64_t kMaxTotalOraUncompressedBytes = 1024ull * 1024ull * 1024ull;
constexpr std::uint64_t kMaxInspectionPixelBytes = 256ull * 1024ull * 1024ull;
constexpr int kMaxXmlDepth = 64;
constexpr std::size_t kMaxOraLayers = 2048;
constexpr std::size_t kMaxPaperGrainIdBytes = 256;
constexpr std::string_view kOraProofEntryPath = "META-INF/esquisse-proof.json";

class HashingByteSink final : public ByteSink {
public:
    explicit HashingByteSink(ByteSink& inner) : inner_(inner) {}
    bool write(const void* data, std::size_t size) override {
        if (size > 0 && data) {
            hasher_.update(data, size);
        }
        return inner_.write(data, size);
    }
    Digest256 finalize() noexcept { return hasher_.finalize(); }

private:
    ByteSink& inner_;
    Sha256 hasher_;
};

class HashingSequentialSource final : public SequentialSource {
public:
    explicit HashingSequentialSource(SequentialSource& inner) : inner_(inner) {}
    std::size_t read(void* dst, std::size_t size) override {
        const std::size_t n = inner_.read(dst, size);
        if (n > 0 && dst) {
            hasher_.update(dst, n);
        }
        return n;
    }
    bool hasError() const override { return inner_.hasError(); }
    Digest256 finalize() noexcept { return hasher_.finalize(); }

private:
    SequentialSource& inner_;
    Sha256 hasher_;
};

Digest256 computeOraEntriesSha256(std::vector<std::pair<std::string, std::string>>& entries) {
    std::sort(entries.begin(), entries.end(),
              [](const auto& a, const auto& b) {
                  return std::lexicographical_compare(
                      reinterpret_cast<const unsigned char*>(a.first.data()),
                      reinterpret_cast<const unsigned char*>(a.first.data() + a.first.size()),
                      reinterpret_cast<const unsigned char*>(b.first.data()),
                      reinterpret_cast<const unsigned char*>(b.first.data() + b.first.size()));
              });
    Sha256 hasher;
    for (const auto& [path, hex] : entries) {
        hasher.update(path.data(), path.size());
        hasher.updateU8(0u);
        hasher.update(hex.data(), hex.size());
        hasher.updateU8('\n');
    }
    return hasher.finalize();
}

bool isSafeOraEntryPath(std::string_view name) noexcept {
    if (name.empty() || name.find('\0') != std::string_view::npos) {
        return false;
    }
    if (name.front() == '/' || name.front() == '\\' || name.find('\\') != std::string_view::npos) {
        return false;
    }
    if (name.size() >= 2 && std::isalpha(static_cast<unsigned char>(name[0])) && name[1] == ':') {
        return false;
    }
    std::size_t pos = 0;
    while (pos < name.size()) {
        const std::size_t slash = name.find('/', pos);
        const std::size_t end = (slash == std::string_view::npos) ? name.size() : slash;
        const std::string_view seg = name.substr(pos, end - pos);
        if (seg == "." || seg == "..") {
            return false;
        }
        if (slash == std::string_view::npos) {
            break;
        }
        pos = slash + 1u;
    }
    return true;
}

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

std::string formatHexArgb(std::uint32_t argb) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = "#00000000";
    for (int i = 0; i < 8; ++i) {
        out[static_cast<std::size_t>(8 - i)] = kHex[(argb >> (i * 4)) & 0xFu];
    }
    return out;
}

bool parseHexArgbAttr(std::string_view s, std::uint32_t& out) {
    if (s.empty()) return false;
    if (s[0] == '#') {
        s.remove_prefix(1);
    } else if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
    }
    if (s.size() != 6 && s.size() != 8) return false;
    std::uint32_t val = 0;
    for (char c : s) {
        val <<= 4;
        if (c >= '0' && c <= '9') {
            val |= static_cast<std::uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            val |= static_cast<std::uint32_t>(10 + (c - 'a'));
        } else if (c >= 'A' && c <= 'F') {
            val |= static_cast<std::uint32_t>(10 + (c - 'A'));
        } else {
            return false;
        }
    }
    if (s.size() == 6) {
        val |= 0xFF000000u;
    }
    out = val;
    return true;
}

struct XmlAttr {
    std::string name;
    std::string value;
};

/// Calque ou groupe lu dans stack.xml, avec ses valeurs propres (non reportées).
struct ParsedOraNode {
    bool isGroup = false;
    OraLayerImport meta;        // calque : tout ; groupe : nom, décalage, opacité, visibilité
    std::string src;
    FileBlendMode groupMode = FileBlendMode::PassThrough;
    std::string groupOp;        // composite-op brut d'un groupe (avertissement d'aplatissement)
    std::vector<int> children;  // ordre du XML : du haut vers le bas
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
                if (tag == "stack" && !groupStack_.empty()) {
                    groupStack_.pop_back();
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
    const OraPaper& paper() const { return paper_; }
    const std::vector<ParsedOraNode>& nodes() const { return nodes_; }
    const std::vector<int>& roots() const { return roots_; }  // du haut vers le bas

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
            if (groupStack_.empty()) {
                // Pile racine : ce n'est pas un groupe.
                readPaperAttributes(attrs);
                if (!selfClosing) groupStack_.push_back(-1);
                return true;
            }
            ParsedOraNode group;
            group.isGroup = true;
            readCommonAttributes(attrs, group.meta);
            group.groupOp = std::string(findAttr(attrs, "composite-op"));
            if (findAttr(attrs, "isolation") == "auto") {
                group.groupMode = FileBlendMode::PassThrough;
            } else if (!fileBlendModeFromOra(group.groupOp, group.groupMode)) {
                status_.addWarning("Mode de fusion OpenRaster inconnu '" + group.groupOp +
                                   "' sur un groupe, repli sur Normal");
            }
            const int index = static_cast<int>(nodes_.size());
            if (!addNode(std::move(group))) return false;
            if (!selfClosing) groupStack_.push_back(index);
            return true;
        }

        if (tag == "layer") {
            ParsedOraNode layer;
            readCommonAttributes(attrs, layer.meta);
            layer.src = std::string(findAttr(attrs, "src"));
            const auto acop = findAttr(attrs, "composite-op");
            if (!fileBlendModeFromOra(acop, layer.meta.blendMode)) {
                status_.addWarning("Mode de fusion OpenRaster inconnu '" + std::string(acop) +
                                   "', repli sur Normal");
            }
            return addNode(std::move(layer));
        }

        if (tag == "text") {
            status_.addWarning("Élément OpenRaster <text> non pris en charge, ignoré");
        }
        // Tout autre élément inconnu est ignoré sans erreur.
        return true;
    }

    static void readCommonAttributes(const std::vector<XmlAttr>& attrs, OraLayerImport& meta) {
        meta.name = std::string(findAttr(attrs, "name"));
        int v = 0;
        if (const auto ax = findAttr(attrs, "x"); !ax.empty() && parseIntAttr(ax, v)) {
            meta.x = v;
        }
        if (const auto ay = findAttr(attrs, "y"); !ay.empty() && parseIntAttr(ay, v)) {
            meta.y = v;
        }
        float op = 1.0f;
        if (const auto aop = findAttr(attrs, "opacity"); !aop.empty() && parseFloatAttr(aop, op)) {
            meta.opacity = op;
        }
        meta.visible = findAttr(attrs, "visibility") != "hidden";
    }

    bool addNode(ParsedOraNode node) {
        if (nodes_.size() >= kMaxOraLayers) {
            status_ = FormatStatus::fail(FormatError::LimitExceeded, "Trop de calques dans le fichier OpenRaster");
            return false;
        }
        const int parent = groupStack_.empty() ? -1 : groupStack_.back();
        (parent < 0 ? roots_ : nodes_[static_cast<std::size_t>(parent)].children)
            .push_back(static_cast<int>(nodes_.size()));
        nodes_.push_back(std::move(node));
        return true;
    }

    void readPaperAttributes(const std::vector<XmlAttr>& attrs) {
        const auto colorAttr = findAttr(attrs, "esquisse:paper-color");
        if (!colorAttr.empty()) {
            std::uint32_t argb = 0;
            if (parseHexArgbAttr(colorAttr, argb)) {
                paper_.colorArgb = argb;
                paper_.present = true;
            } else {
                status_.addWarning("Couleur de papier OpenRaster invalide '" +
                                   std::string(colorAttr) + "', ignorée");
            }
        }
        const auto grainAttr = findAttr(attrs, "esquisse:paper-grain");
        if (grainAttr.size() > kMaxPaperGrainIdBytes) {
            status_.addWarning("Identifiant de grain de papier OpenRaster trop long, ignoré");
        } else if (!grainAttr.empty()) {
            paper_.grainId = std::string(grainAttr);
            paper_.present = true;
        }
        const auto strengthAttr = findAttr(attrs, "esquisse:paper-strength");
        if (!strengthAttr.empty()) {
            float strength = 0.0f;
            if (parseFloatAttr(strengthAttr, strength)) {
                paper_.grainStrength = strength;
                paper_.present = true;
            } else {
                status_.addWarning("Intensité de grain de papier OpenRaster invalide '" +
                                   std::string(strengthAttr) + "', ignorée");
            }
        }
    }

    std::string_view xml_;
    FormatStatus& status_;
    std::size_t pos_ = 0;
    bool hasImage_ = false;
    int width_ = 0;
    int height_ = 0;
    OraPaper paper_;
    std::vector<std::string> openTags_;
    std::vector<int> groupStack_;  // -1 = pile racine
    std::vector<ParsedOraNode> nodes_;
    std::vector<int> roots_;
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

/// Multiplie l'alpha (et les couleurs prémultipliées) d'une source par des masques de toile.
class MaskedTileSource final : public TileSource {
public:
    MaskedTileSource(TileSource& base, int x, int y, std::vector<const MaskExport*> masks)
        : base_(base), x_(x), y_(y), masks_(std::move(masks)) {}

    int width() const override { return base_.width(); }
    int height() const override { return base_.height(); }

    bool readTile(int tx, int ty, std::uint8_t* rgba) override {
        if (!base_.readTile(tx, ty, rgba)) return false;
        constexpr int kSide = static_cast<int>(kTileWidth);
        values_.resize(kTilePixels);
        for (const MaskExport* mask : masks_) {
            if (!readMaskRegion(*mask, x_ + tx * kSide, y_ + ty * kSide, kSide, kSide,
                                values_.data(), scratch_)) {
                return false;
            }
            for (std::size_t p = 0; p < kTilePixels; ++p) {
                for (std::size_t c = 0; c < 4u; ++c) {
                    rgba[p * 4u + c] = pixel_math::mul255(rgba[p * 4u + c], values_[p]);
                }
            }
        }
        return true;
    }

private:
    TileSource& base_;
    int x_;
    int y_;
    std::vector<const MaskExport*> masks_;
    std::vector<std::uint8_t> values_;
    std::vector<std::uint8_t> scratch_;
};

bool activeMask(const OraLayerExport& node) noexcept {
    return node.mask.present && node.mask.enabled;
}

/// Compose une rangée de tuiles de mergedimage.png, comme l'affichage (évolution 19 §3.2) :
/// un tampon de rangée par niveau de groupe, alloué à la première utilisation.
class StripComposer {
public:
    StripComposer(int canvasWidth, const std::vector<OraLayerExport>& layers, const NodeTree& tree,
                  const std::vector<TileSource*>& sources)
        : canvasWidth_(canvasWidth),
          tilesX_((canvasWidth + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth)),
          layers_(layers),
          tree_(tree),
          sources_(sources),
          levels_(static_cast<std::size_t>(tree.depth)),
          layerTile_(kTileBytes) {}

    bool compose(int cy0, int rows, std::uint8_t* acc) {
        cy0_ = cy0;
        rows_ = rows;
        return composeNodes(tree_.roots, acc, 0);
    }

    std::size_t stripBytes() const { return static_cast<std::size_t>(tilesX_) * kTileBytes; }

private:
    bool composeNodes(const std::vector<int>& nodes, std::uint8_t* acc, std::size_t level) {
        for (const int index : nodes) {
            const OraLayerExport& node = layers_[static_cast<std::size_t>(index)];
            if (!node.visible || node.opacity <= 0.0f) {
                continue;
            }
            if (!node.isGroup) {
                if (!composeLayer(node, *sources_[static_cast<std::size_t>(index)], acc)) return false;
            } else if (!composeGroup(node, tree_.children[static_cast<std::size_t>(index)], acc, level)) {
                return false;
            }
        }
        return true;
    }

    bool composeGroup(const OraLayerExport& group, const std::vector<int>& children,
                      std::uint8_t* acc, std::size_t level) {
        const std::uint8_t opacity = pixel_math::floatToByte(std::clamp(group.opacity, 0.0f, 1.0f));
        if (opacity == 0u || children.empty()) {
            return true;
        }
        const bool passThrough = group.blendMode == FileBlendMode::PassThrough;
        const bool masked = activeMask(group);
        if (passThrough && opacity == 255u && !masked) {
            return composeNodes(children, acc, level + 1u);
        }
        std::vector<std::uint8_t>& buffer = levels_[level];
        buffer.resize(stripBytes());
        if (passThrough) {
            std::memcpy(buffer.data(), acc, buffer.size());  // tampon de reprise S
            if (!composeNodes(children, acc, level + 1u)) return false;
        } else {
            std::fill(buffer.begin(), buffer.end(), std::uint8_t{0});
            if (!composeNodes(children, buffer.data(), level + 1u)) return false;
        }

        maskValues_.resize(static_cast<std::size_t>(rows_) * kTileWidth);
        for (int tx = 0; tx < tilesX_; ++tx) {
            if (masked && !readMaskRegion(group.mask, tx * static_cast<int>(kTileWidth), cy0_,
                                          static_cast<int>(kTileWidth), rows_, maskValues_.data(),
                                          maskScratch_)) {
                return false;
            }
            const std::size_t base = static_cast<std::size_t>(tx) * kTileBytes;
            for (std::size_t p = 0; p < maskValues_.size(); ++p) {
                const std::uint8_t mask = masked ? maskValues_[p] : std::uint8_t{255};
                std::uint8_t* dst = acc + base + p * 4u;
                std::uint8_t* tmp = buffer.data() + base + p * 4u;
                if (passThrough) {
                    // S + (acc − S) × k
                    const std::uint8_t k = pixel_math::mul255(opacity, mask);
                    const auto inv = static_cast<std::uint8_t>(255u - k);
                    for (std::size_t c = 0; c < 4u; ++c) {
                        const unsigned v = static_cast<unsigned>(pixel_math::mul255(dst[c], k)) +
                                           pixel_math::mul255(tmp[c], inv);
                        dst[c] = static_cast<std::uint8_t>(std::min(v, 255u));
                    }
                } else {
                    for (std::size_t c = 0; c < 4u; ++c) {
                        tmp[c] = pixel_math::mul255(tmp[c], mask);
                    }
                    blendPremulPixel(dst, tmp, group.opacity, group.blendMode);
                }
            }
        }
        return true;
    }

    bool composeLayer(const OraLayerExport& layer, TileSource& source, std::uint8_t* acc) {
        const int lw = source.width();
        const int lh = source.height();
        const int ix0 = std::max(0, layer.x);
        const int ix1 = std::min(canvasWidth_, layer.x + lw);
        const int iy0 = std::max(cy0_, layer.y);
        const int iy1 = std::min(cy0_ + rows_, layer.y + lh);
        if (ix0 >= ix1 || iy0 >= iy1) {
            return true;
        }

        const int ltxStart = (ix0 - layer.x) / static_cast<int>(kTileWidth);
        const int ltxEnd = (ix1 - 1 - layer.x) / static_cast<int>(kTileWidth);
        const int ltyStart = (iy0 - layer.y) / static_cast<int>(kTileHeight);
        const int ltyEnd = (iy1 - 1 - layer.y) / static_cast<int>(kTileHeight);

        for (int lty = ltyStart; lty <= ltyEnd; ++lty) {
            const int tileCanvasY0 = std::max(iy0, layer.y + lty * static_cast<int>(kTileHeight));
            const int tileCanvasY1 = std::min(iy1, layer.y + (lty + 1) * static_cast<int>(kTileHeight));
            for (int ltx = ltxStart; ltx <= ltxEnd; ++ltx) {
                if (!source.readTile(ltx, lty, layerTile_.data())) {
                    return false;
                }
                const int tileCanvasX0 = std::max(ix0, layer.x + ltx * static_cast<int>(kTileWidth));
                const int tileCanvasX1 = std::min(ix1, layer.x + (ltx + 1) * static_cast<int>(kTileWidth));

                for (int cy = tileCanvasY0; cy < tileCanvasY1; ++cy) {
                    const int srcY = (cy - layer.y) % static_cast<int>(kTileHeight);
                    const int dstY = cy - cy0_;
                    for (int cx = tileCanvasX0; cx < tileCanvasX1; ++cx) {
                        const int srcX = (cx - layer.x) % static_cast<int>(kTileWidth);
                        const int tx = cx / static_cast<int>(kTileWidth);
                        const int dstX = cx % static_cast<int>(kTileWidth);
                        const std::uint8_t* srcPx = layerTile_.data() +
                            (static_cast<std::size_t>(srcY) * kTileWidth + static_cast<std::size_t>(srcX)) * 4u;
                        std::uint8_t* dstPx = acc + static_cast<std::size_t>(tx) * kTileBytes +
                            (static_cast<std::size_t>(dstY) * kTileWidth + static_cast<std::size_t>(dstX)) * 4u;
                        blendPremulPixel(dstPx, srcPx, layer.opacity, layer.blendMode);
                    }
                }
            }
        }
        return true;
    }

    int canvasWidth_;
    int tilesX_;
    const std::vector<OraLayerExport>& layers_;
    const NodeTree& tree_;
    const std::vector<TileSource*>& sources_;
    std::vector<std::vector<std::uint8_t>> levels_;
    std::vector<std::uint8_t> layerTile_;
    std::vector<std::uint8_t> maskValues_;
    std::vector<std::uint8_t> maskScratch_;
    int cy0_ = 0;
    int rows_ = 0;
};

/// Tuile de papier opaque : même motif et même teinte que l'affichage et l'export PNG avec papier.
std::vector<std::uint8_t> buildPaperTile(std::uint32_t argb, float grainStrength) {
    const auto pattern = pixel_math::buildPaperGrainTexture();
    std::vector<std::uint8_t> tile(kTileBytes);
    for (std::size_t p = 0; p < kTilePixels; ++p) {
        const float delta = (static_cast<float>(pattern[p]) / 255.0f - 0.5f) * grainStrength;
        for (std::size_t c = 0; c < 3u; ++c) {
            const auto base = static_cast<std::uint8_t>((argb >> (16u - 8u * c)) & 0xFFu);
            tile[p * 4u + c] = pixel_math::floatToByte(base / 255.0f + delta);
        }
        tile[p * 4u + 3u] = 255u;
    }
    return tile;
}

/// Écrit les éléments <layer> et <stack> d'une fratrie, du haut vers le bas.
void writeStackNodes(std::ostringstream& xml, const std::vector<OraLayerExport>& layers,
                     const NodeTree& tree, const std::vector<int>& nodes, std::size_t indent) {
    const std::string pad(indent, ' ');
    for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) {
        const auto idx = static_cast<std::size_t>(*it);
        const auto& l = layers[idx];
        const float op = std::clamp(l.opacity, 0.0f, 1.0f);
        const char* visibility = l.visible ? "visible" : "hidden";
        if (l.isGroup) {
            xml << pad << "<stack name=\"" << xmlEscape(l.name) << "\""
                << " x=\"0\" y=\"0\""
                << " opacity=\"" << op << "\""
                << " visibility=\"" << visibility << "\""
                << " composite-op=\"" << oraCompositeOpName(l.blendMode) << "\""
                << " isolation=\"" << (l.blendMode == FileBlendMode::PassThrough ? "auto" : "isolate")
                << "\">\n";
            writeStackNodes(xml, layers, tree, tree.children[idx], indent + 2u);
            xml << pad << "</stack>\n";
        } else {
            xml << pad << "<layer name=\"" << xmlEscape(l.name)
                << "\" src=\"data/layer" << idx << ".png\""
                << " x=\"" << l.x << "\" y=\"" << l.y << "\""
                << " opacity=\"" << op << "\""
                << " visibility=\"" << visibility << "\""
                << " composite-op=\"" << oraCompositeOpName(l.blendMode) << "\"/>\n";
        }
    }
}

} // namespace

FormatStatus exportOra(int canvasWidth, int canvasHeight,
                       const std::vector<OraLayerExport>& layersBottomToTop,
                       ByteSink& sink,
                       const OraPaper& paper,
                       const OraExportOptions& options) {
    if (canvasWidth <= 0 || canvasHeight <= 0 ||
        static_cast<std::uint32_t>(canvasWidth) > kMaxImageDimension ||
        static_cast<std::uint32_t>(canvasHeight) > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Dimensions OpenRaster invalides");
    }
    if (layersBottomToTop.size() > kMaxOraLayers) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Nombre de calques OpenRaster excessif");
    }
    NodeTree tree;
    FormatStatus st = buildNodeTree(layersBottomToTop, tree);
    if (!st.ok) return st;
    for (const auto& l : layersBottomToTop) {
        if (!l.isGroup && (!l.source || l.source->width() <= 0 || l.source->height() <= 0)) {
            return FormatStatus::fail(FormatError::InvalidArgument, "Source de calque OpenRaster invalide");
        }
        if (!l.mask.valid()) {
            return FormatStatus::fail(FormatError::InvalidArgument, "Masque OpenRaster sans lecteur de tuiles");
        }
    }

    // Masques : les PNG reçoivent le masque du calque et ceux de ses groupes ; mergedimage applique
    // le masque d'un groupe à son tampon, donc seulement celui du calque aux sources.
    FormatStatus result = FormatStatus::success();
    std::vector<std::unique_ptr<MaskedTileSource>> maskedSources;
    std::vector<TileSource*> pngSources(layersBottomToTop.size(), nullptr);
    std::vector<TileSource*> mergeSources(layersBottomToTop.size(), nullptr);
    for (std::size_t i = 0; i < layersBottomToTop.size(); ++i) {
        const OraLayerExport& l = layersBottomToTop[i];
        if (l.mask.present && !l.mask.enabled) {
            result.addWarning("Masque désactivé de '" + l.name + "' non conservé dans l'OpenRaster");
        } else if (l.mask.present && l.isGroup) {
            result.addWarning("Masque du groupe '" + l.name +
                              "' appliqué à chacun de ses calques : OpenRaster n'a pas de masques");
        } else if (l.mask.present) {
            result.addWarning("Masque cuit dans l'image du calque '" + l.name +
                              "' : OpenRaster n'a pas de masques");
        }
        if (l.isGroup) {
            if (l.blendMode == FileBlendMode::PassThrough && l.opacity < 1.0f) {
                result.addWarning("Groupe Transmettre '" + l.name +
                                  "' à opacité partielle : un autre logiciel peut l'afficher autrement");
            }
            continue;
        }
        std::vector<const MaskExport*> chain;
        if (activeMask(l)) chain.push_back(&l.mask);
        mergeSources[i] = l.source;
        pngSources[i] = l.source;
        if (!chain.empty()) {
            maskedSources.push_back(std::make_unique<MaskedTileSource>(*l.source, l.x, l.y, chain));
            mergeSources[i] = pngSources[i] = maskedSources.back().get();
        }
        const std::size_t ownCount = chain.size();
        for (int p = l.parentIndex; p >= 0; p = layersBottomToTop[static_cast<std::size_t>(p)].parentIndex) {
            const OraLayerExport& group = layersBottomToTop[static_cast<std::size_t>(p)];
            if (activeMask(group)) chain.push_back(&group.mask);
        }
        if (chain.size() != ownCount) {
            maskedSources.push_back(std::make_unique<MaskedTileSource>(*l.source, l.x, l.y, chain));
            pngSources[i] = maskedSources.back().get();
        }
    }

    ZipWriter zip;
    st = zip.begin(sink);
    if (!st.ok) return st;

    const bool trackProvenance = static_cast<bool>(options.provenanceCallback);
    std::vector<std::pair<std::string, std::string>> entryDigests;

    // 1. mimetype en premier, non compressé
    static constexpr char kMime[] = "image/openraster";
    st = zip.writeEntry("mimetype", kMime, sizeof(kMime) - 1, false);
    if (!st.ok) return st;
    if (trackProvenance) {
        entryDigests.emplace_back("mimetype", Sha256::toHex(Sha256::hash(kMime, sizeof(kMime) - 1)));
    }

    // 2. stack.xml (les calques sont listés du haut vers le bas)
    std::ostringstream xml;
    xml << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml << "<image version=\"0.0.5\" w=\"" << canvasWidth << "\" h=\"" << canvasHeight << "\"";
    if (paper.present) {
        xml << " xmlns:esquisse=\"https://pilmil.org/ns/esquisse\"";
    }
    xml << ">\n";
    xml << "  <stack";
    const float strength = std::isfinite(paper.grainStrength)
        ? std::clamp(paper.grainStrength, 0.0f, 1.0f)
        : 0.0f;
    if (paper.present) {
        xml << " esquisse:paper-color=\"" << formatHexArgb(paper.colorArgb) << "\"";
        if (paper.grainId.size() > kMaxPaperGrainIdBytes) {
            result.addWarning("Identifiant de grain de papier trop long, non exporté");
        } else if (!paper.grainId.empty()) {
            xml << " esquisse:paper-grain=\"" << xmlEscape(paper.grainId) << "\"";
        }
        xml << " esquisse:paper-strength=\"" << strength << "\"";
    }
    xml << ">\n";
    writeStackNodes(xml, layersBottomToTop, tree, tree.roots, 4u);
    xml << "  </stack>\n";
    xml << "</image>\n";
    const std::string xmlStr = xml.str();
    st = zip.writeEntry("stack.xml", xmlStr.data(), xmlStr.size(), true);
    if (!st.ok) return st;
    if (trackProvenance) {
        entryDigests.emplace_back("stack.xml", Sha256::toHex(Sha256::hash(xmlStr.data(), xmlStr.size())));
    }

    // 3. data/layerN.png en flux
    for (std::size_t i = 0; i < layersBottomToTop.size(); ++i) {
        if (layersBottomToTop[i].isGroup) continue;
        const std::string entryName = "data/layer" + std::to_string(i) + ".png";
        st = zip.beginEntry(entryName, false);
        if (!st.ok) return st;
        if (trackProvenance) {
            HashingByteSink layerSink(zip.entrySink());
            st = exportPng(*pngSources[i], layerSink, true);
            if (!st.ok) return st;
            entryDigests.emplace_back(entryName, Sha256::toHex(layerSink.finalize()));
        } else {
            st = exportPng(*pngSources[i], zip.entrySink(), true);
            if (!st.ok) return st;
        }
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

    Sha256 mergedPixelsHasher;
    PerceptualHashAccumulator phashAcc;
    if (trackProvenance) {
        mergedPixelsHasher.update(kDomainPixels, sizeof(kDomainPixels));
        mergedPixelsHasher.updateU32Le(static_cast<std::uint32_t>(canvasWidth));
        mergedPixelsHasher.updateU32Le(static_cast<std::uint32_t>(canvasHeight));
        mergedPixelsHasher.updateU8(4u);
        if (!phashAcc.begin(canvasWidth, canvasHeight, 4)) {
            return FormatStatus::fail(FormatError::InvalidArgument, "Initialisation PerceptualHash impossible");
        }
    }

    HashingByteSink mergedFileSink(zip.entrySink());
    PngStreamWriter mergedPng;
    st = mergedPng.begin(canvasWidth, canvasHeight,
                         trackProvenance ? static_cast<ByteSink&>(mergedFileSink) : zip.entrySink(),
                         true);
    if (!st.ok) return st;

    const int tilesX = (canvasWidth + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);
    const int tilesY = (canvasHeight + static_cast<int>(kTileHeight) - 1) / static_cast<int>(kTileHeight);

    StripComposer composer(canvasWidth, layersBottomToTop, tree, mergeSources);
    std::vector<std::uint8_t> mergedRowBuf(composer.stripBytes(), 0);
    std::vector<std::uint8_t> straightRow(static_cast<std::size_t>(canvasWidth) * 4u);

    const std::vector<std::uint8_t> paperTile = options.paperInMergedImage && paper.present
        ? buildPaperTile(paper.colorArgb, strength)
        : std::vector<std::uint8_t>(kTileBytes, 0);

    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            std::memcpy(mergedRowBuf.data() + static_cast<std::size_t>(tx) * kTileBytes, paperTile.data(), kTileBytes);
        }
        const int cy0 = ty * static_cast<int>(kTileHeight);
        const int rowsInStrip = std::min(static_cast<int>(kTileHeight), canvasHeight - cy0);

        if (!composer.compose(cy0, rowsInStrip, mergedRowBuf.data())) {
            return FormatStatus::fail(FormatError::IoError, "Échec de lecture tuile OpenRaster");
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
            if (trackProvenance) {
                mergedPixelsHasher.update(straightRow.data(), straightRow.size());
                if (!phashAcc.addRow(straightRow.data())) {
                    return FormatStatus::fail(FormatError::IoError, "Échec d'accumulation PerceptualHash");
                }
            }
            st = mergedPng.writeRow(straightRow.data());
            if (!st.ok) return st;
        }
    }

    st = mergedPng.finish();
    if (!st.ok) return st;
    if (trackProvenance) {
        entryDigests.emplace_back("mergedimage.png", Sha256::toHex(mergedFileSink.finalize()));
    }
    st = zip.endEntry();
    if (!st.ok) return st;

    // 5. Thumbnails/thumbnail.png depuis les accumulateurs déjà calculés
    st = zip.beginEntry("Thumbnails/thumbnail.png", false);
    if (!st.ok) return st;

    HashingByteSink thumbFileSink(zip.entrySink());
    PngStreamWriter thumbPng;
    st = thumbPng.begin(thumbW, thumbH,
                        trackProvenance ? static_cast<ByteSink&>(thumbFileSink) : zip.entrySink(),
                        true);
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
    if (trackProvenance) {
        entryDigests.emplace_back("Thumbnails/thumbnail.png", Sha256::toHex(thumbFileSink.finalize()));
    }
    st = zip.endEntry();
    if (!st.ok) return st;

    // 6. META-INF/esquisse-proof.json optionnel
    if (trackProvenance) {
        PerceptualHashes ph{};
        if (!phashAcc.finalize(ph)) {
            return FormatStatus::fail(FormatError::IoError, "Finalisation PerceptualHash impossible");
        }
        OraProvenanceDigest digest;
        digest.width = canvasWidth;
        digest.height = canvasHeight;
        digest.canonicalPixelsSha256 = mergedPixelsHasher.finalize();
        digest.phash64 = ph.phash64;
        digest.dhash64 = ph.dhash64;
        digest.isccStyleVisualId = isccStyleVisualId(ph.phash64, ph.dhash64);
        digest.oraEntriesSha256 = computeOraEntriesSha256(entryDigests);

        const std::string proofJson = options.provenanceCallback(digest);
        if (!proofJson.empty()) {
            if (proofJson.size() > kMaxProofBytes) {
                return FormatStatus::fail(FormatError::LimitExceeded, "Preuve OpenRaster trop volumineuse");
            }
            st = zip.writeEntry(kOraProofEntryPath, proofJson.data(), proofJson.size(), true);
            if (!st.ok) return st;
        }
    }

    st = zip.finish();
    if (!st.ok) return st;
    return result;
}

namespace {

/// Valeurs reportées par les groupes aplatis et décalage cumulé des piles.
struct OraInherited {
    int x = 0;
    int y = 0;
    float opacity = 1.0f;
    bool visible = true;
};

/// Transmet l'arbre au récepteur, de bas en haut. La récursion est bornée par kMaxXmlDepth.
struct OraEmitter {
    ZipReader& zip;
    OraLayerReceiver& receiver;
    FormatStatus& result;
    const std::vector<ParsedOraNode>& nodes;
    int canvasW;
    int canvasH;
    int maxDepth;
    bool depthWarned = false;

    FormatStatus emit(const std::vector<int>& siblings, const OraInherited& inherited, int depth) {
        // stack.xml va de haut en bas : parcours à rebours.
        for (auto it = siblings.rbegin(); it != siblings.rend(); ++it) {
            const ParsedOraNode& node = nodes[static_cast<std::size_t>(*it)];
            const FormatStatus st = node.isGroup ? emitGroup(node, inherited, depth)
                                                 : emitLayer(node, inherited);
            if (!st.ok) return st;
        }
        return FormatStatus::success();
    }

    FormatStatus emitGroup(const ParsedOraNode& group, OraInherited inherited, int depth) {
        inherited.x += group.meta.x;
        inherited.y += group.meta.y;
        if (depth < maxDepth) {
            OraGroupImport meta;
            meta.name = group.meta.name;
            meta.opacity = group.meta.opacity;
            meta.visible = group.meta.visible;
            meta.blendMode = group.groupMode;
            receiver.beginGroup(meta);
            const FormatStatus st = emit(group.children, inherited, depth + 1);
            if (!st.ok) return st;
            receiver.endGroup();
            return st;
        }
        if (maxDepth > 0 && !depthWarned) {
            result.addWarning("Groupes aplatis au-delà de " + std::to_string(maxDepth) + " niveaux");
            depthWarned = true;
        }
        if (!group.groupOp.empty() && group.groupOp != "svg:src-over") {
            result.addWarning("Pile imbriquée aplatie : mode de fusion de groupe '" + group.groupOp +
                              "' ignoré");
        }
        inherited.opacity *= group.meta.opacity;
        inherited.visible = inherited.visible && group.meta.visible;
        return emit(group.children, inherited, depth);
    }

    FormatStatus emitLayer(const ParsedOraNode& layer, const OraInherited& inherited) {
        OraLayerImport meta = layer.meta;
        meta.x += inherited.x;
        meta.y += inherited.y;
        meta.opacity *= inherited.opacity;
        meta.visible = meta.visible && inherited.visible;

        if (layer.src.empty()) {
            result.addWarning("Calque '" + meta.name + "' sans attribut src ignoré");
            return FormatStatus::success();
        }
        const int entryIdx = zip.findEntry(layer.src);
        if (entryIdx < 0) {
            return FormatStatus::fail(FormatError::Corrupted,
                                      "Image de calque introuvable dans le .ora : " + layer.src);
        }

        TileSink* sink = receiver.beginLayer(meta);
        if (!sink) {
            return FormatStatus::success();
        }

        ZipEntryStream pngStream;
        FormatStatus st = zip.openEntry(static_cast<std::size_t>(entryIdx), pngStream);
        if (!st.ok) return st;

        st = streamPngToCanvasTiles(pngStream, canvasW, canvasH, meta.x, meta.y, *sink);
        if (!st.ok) return st;
        if (pngStream.hasError()) {
            return pngStream.status();
        }
        receiver.endLayer(meta, sink);
        return FormatStatus::success();
    }
};

} // namespace

FormatStatus importOra(ByteSource& source, OraLayerReceiver& receiver, OraDocument* outDoc) {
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
    if (parser.paper().present) {
        receiver.onPaper(parser.paper());
    }
    if (outDoc != nullptr) {
        outDoc->canvasWidth = canvasW;
        outDoc->canvasHeight = canvasH;
        outDoc->paper = parser.paper();
    }

    OraEmitter emitter{zip, receiver, result, parser.nodes(), canvasW, canvasH,
                       std::clamp(receiver.maxGroupDepth(), 0, kMaxFileGroupDepth)};
    st = emitter.emit(parser.roots(), OraInherited{}, 0);
    if (!st.ok) return st;

    return result;
}

OraProvenanceInspection inspectOraProvenance(ByteSource& source) {
    OraProvenanceInspection out;
    ZipReader zip;
    FormatStatus st = zip.open(source);
    if (!st.ok) {
        out.status = std::move(st);
        return out;
    }

    const auto& entries = zip.entries();
    if (entries.size() > kMaxOraLayers + 64u) {
        out.status = FormatStatus::fail(FormatError::LimitExceeded, "Trop d'entrées dans l'archive OpenRaster");
        return out;
    }

    std::uint64_t totalDeclaredBytes = 0;
    std::set<std::string> seenNames;
    bool hasStackXml = false;
    bool hasMergedPng = false;
    for (const auto& entry : entries) {
        if (!isSafeOraEntryPath(entry.name)) {
            out.status = FormatStatus::fail(FormatError::Corrupted,
                                            "Chemin d'entrée ZIP invalide ou traversant : " + entry.name);
            return out;
        }
        if (!seenNames.insert(entry.name).second) {
            out.status = FormatStatus::fail(FormatError::Corrupted,
                                            "Entrée ZIP en double : " + entry.name);
            return out;
        }
        if (entry.uncompressedSize > kDefaultMaxZipEntryBytes) {
            out.status = FormatStatus::fail(FormatError::LimitExceeded,
                                            "Entrée ZIP dépasse le plafond individuel : " + entry.name);
            return out;
        }
        totalDeclaredBytes += entry.uncompressedSize;
        if (totalDeclaredBytes > kMaxTotalOraUncompressedBytes) {
            out.status = FormatStatus::fail(FormatError::LimitExceeded,
                                            "Taille décompressée totale ORA excessive");
            return out;
        }
        if (entry.name == "stack.xml") hasStackXml = true;
        if (entry.name == "mergedimage.png") hasMergedPng = true;
    }

    if (!hasStackXml) {
        out.status = FormatStatus::fail(FormatError::Corrupted, "stack.xml manquant dans l'archive OpenRaster");
        return out;
    }
    if (!hasMergedPng) {
        out.status = FormatStatus::fail(FormatError::Corrupted, "mergedimage.png manquant dans l'archive OpenRaster");
        return out;
    }

    std::vector<std::pair<std::string, std::string>> entryDigests;
    entryDigests.reserve(entries.size());
    std::array<std::uint8_t, 8192> chunkBuf{};

    for (std::size_t idx = 0; idx < entries.size(); ++idx) {
        const auto& entry = entries[idx];
        if (entry.name == kOraProofEntryPath) {
            std::vector<std::uint8_t> proofBytes;
            st = zip.readEntryToMemory(idx, proofBytes, kMaxProofBytes);
            if (!st.ok) {
                out.status = std::move(st);
                return out;
            }
            out.hasProof = true;
            out.proofJson.assign(reinterpret_cast<const char*>(proofBytes.data()), proofBytes.size());
            continue;
        }

        if (entry.name == "mergedimage.png") {
            ZipEntryStream pngZipStream;
            st = zip.openEntry(idx, pngZipStream, kDefaultMaxZipEntryBytes);
            if (!st.ok) {
                out.status = std::move(st);
                return out;
            }
            HashingSequentialSource hashingSrc(pngZipStream);
            PngStreamReader reader;
            st = reader.begin(hashingSrc);
            if (!st.ok) {
                out.status = std::move(st);
                return out;
            }

            const int w = reader.width();
            const int h = reader.height();
            if (static_cast<std::uint64_t>(w) * static_cast<std::uint64_t>(h) * 4ull > kMaxInspectionPixelBytes) {
                out.status = FormatStatus::fail(FormatError::LimitExceeded,
                                                "mergedimage.png trop grande (plafond 256 Mio)");
                return out;
            }
            out.width = w;
            out.height = h;

            Sha256 pixelsHasher;
            pixelsHasher.update(kDomainPixels, sizeof(kDomainPixels));
            pixelsHasher.updateU32Le(static_cast<std::uint32_t>(w));
            pixelsHasher.updateU32Le(static_cast<std::uint32_t>(h));
            pixelsHasher.updateU8(4u);

            PerceptualHashAccumulator phashAcc;
            if (!phashAcc.begin(w, h, 4)) {
                out.status = FormatStatus::fail(FormatError::InvalidArgument, "Dimensions mergedimage.png invalides");
                return out;
            }

            std::vector<std::uint8_t> rgbaRow(static_cast<std::size_t>(w) * 4u);
            for (int y = 0; y < h; ++y) {
                st = reader.readRow(rgbaRow.data());
                if (!st.ok) {
                    out.status = std::move(st);
                    return out;
                }
                pixelsHasher.update(rgbaRow.data(), rgbaRow.size());
                if (!phashAcc.addRow(rgbaRow.data())) {
                    out.status = FormatStatus::fail(FormatError::Corrupted, "Erreur PerceptualHash mergedimage.png");
                    return out;
                }
            }

            st = reader.finish();
            if (!st.ok) {
                out.status = std::move(st);
                return out;
            }

            // Draine jusqu'à EOF pour vérifier l'absence d'octets après IEND et valider le CRC32 ZIP.
            std::uint8_t extra = 0;
            if (hashingSrc.read(&extra, 1u) != 0u) {
                out.status = FormatStatus::fail(FormatError::Corrupted, "Données excédentaires dans mergedimage.png");
                return out;
            }
            if (pngZipStream.hasError()) {
                out.status = pngZipStream.status();
                return out;
            }

            PerceptualHashes ph{};
            if (!phashAcc.finalize(ph)) {
                out.status = FormatStatus::fail(FormatError::Corrupted, "Finalisation PerceptualHash impossible");
                return out;
            }
            out.canonicalPixelsSha256 = pixelsHasher.finalize();
            out.phash64 = ph.phash64;
            out.dhash64 = ph.dhash64;
            out.isccStyleVisualId = isccStyleVisualId(ph.phash64, ph.dhash64);
            entryDigests.emplace_back(entry.name, Sha256::toHex(hashingSrc.finalize()));
            continue;
        }

        ZipEntryStream stream;
        st = zip.openEntry(idx, stream, kDefaultMaxZipEntryBytes);
        if (!st.ok) {
            out.status = std::move(st);
            return out;
        }
        Sha256 entryHasher;
        while (!stream.isEof()) {
            const std::size_t n = stream.read(chunkBuf.data(), chunkBuf.size());
            if (stream.hasError()) {
                out.status = stream.status();
                return out;
            }
            if (n == 0u) {
                break;
            }
            entryHasher.update(chunkBuf.data(), n);
        }
        if (stream.hasError()) {
            out.status = stream.status();
            return out;
        }
        entryDigests.emplace_back(entry.name, Sha256::toHex(entryHasher.finalize()));
    }

    out.oraEntriesSha256 = computeOraEntriesSha256(entryDigests);
    out.status = FormatStatus::success();
    return out;
}

OraProvenanceInspection inspectOraProvenance(const std::string& path) {
    FileByteSource src(path);
    if (!src.isOpen()) {
        OraProvenanceInspection out;
        out.status = FormatStatus::fail(FormatError::IoError, "Impossible d'ouvrir le fichier OpenRaster");
        return out;
    }
    return inspectOraProvenance(src);
}

} // namespace esquisse::formats
