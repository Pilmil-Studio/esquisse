#include "formats/SvgCodec.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_map>

#include "esquisse_engine.h"
#include "vector/VectorRasterizer.hpp"

namespace esquisse::formats {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kKappa = 0.5522847498f; // 4/3 * (sqrt(2) - 1)

std::string xmlEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (const char ch : in) {
        switch (ch) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out.push_back(ch); break;
        }
    }
    return out;
}

std::string xmlDecodeEntities(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '&') {
            out.push_back(in[i]);
            continue;
        }
        // Recherche bornée : sur une suite de « & », chercher jusqu'au bout serait quadratique.
        std::size_t semi = i + 1u;
        while (semi < in.size() && semi - i <= 12u && in[semi] != ';') ++semi;
        if (semi >= in.size() || semi - i > 12u) {
            out.push_back('&');
            continue;
        }
        const std::string ent = in.substr(i + 1u, semi - i - 1u);
        if (ent == "amp") out.push_back('&');
        else if (ent == "lt") out.push_back('<');
        else if (ent == "gt") out.push_back('>');
        else if (ent == "quot") out.push_back('"');
        else if (ent == "apos") out.push_back('\'');
        else if (ent.size() >= 2u && ent[0] == '#') {
            unsigned long cp = 0;
            char* endp = nullptr;
            if (ent[1] == 'x' || ent[1] == 'X') {
                cp = std::strtoul(ent.c_str() + 2, &endp, 16);
            } else {
                cp = std::strtoul(ent.c_str() + 1, &endp, 10);
            }
            if (endp != nullptr && *endp == '\0' && cp > 0ul && cp < 128ul) {
                out.push_back(static_cast<char>(cp));
            }
        }
        i = semi;
    }
    return out;
}

std::string base64Encode(const std::vector<std::uint8_t>& data) {
    static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2u) / 3u) * 4u);
    std::size_t i = 0;
    while (i + 2u < data.size()) {
        const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16) |
                                (static_cast<std::uint32_t>(data[i + 1u]) << 8) |
                                static_cast<std::uint32_t>(data[i + 2u]);
        out.push_back(kTable[(v >> 18) & 0x3Fu]);
        out.push_back(kTable[(v >> 12) & 0x3Fu]);
        out.push_back(kTable[(v >> 6) & 0x3Fu]);
        out.push_back(kTable[v & 0x3Fu]);
        i += 3u;
    }
    if (i < data.size()) {
        const std::uint32_t v0 = static_cast<std::uint32_t>(data[i]) << 16;
        const std::uint32_t v1 = (i + 1u < data.size()) ? (static_cast<std::uint32_t>(data[i + 1u]) << 8) : 0u;
        const std::uint32_t v = v0 | v1;
        out.push_back(kTable[(v >> 18) & 0x3Fu]);
        out.push_back(kTable[(v >> 12) & 0x3Fu]);
        out.push_back((i + 1u < data.size()) ? kTable[(v >> 6) & 0x3Fu] : '=');
        out.push_back('=');
    }
    return out;
}

std::string formatHexColor(std::uint32_t argb) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x",
                  static_cast<unsigned>((argb >> 16) & 0xFFu),
                  static_cast<unsigned>((argb >> 8) & 0xFFu),
                  static_cast<unsigned>(argb & 0xFFu));
    return std::string(buf);
}

std::string fmtNum(float v) {
    if (!std::isfinite(v)) return "0";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(v));
    std::string s(buf);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") return "0";
    return s;
}

const char* cssBlendMode(int mode) noexcept {
    switch (mode) {
    case ES_BLEND_MULTIPLY: return "multiply";
    case ES_BLEND_SCREEN: return "screen";
    case ES_BLEND_OVERLAY: return "overlay";
    case ES_BLEND_DARKEN: return "darken";
    case ES_BLEND_LIGHTEN: return "lighten";
    case ES_BLEND_COLOR_DODGE: return "color-dodge";
    case ES_BLEND_COLOR_BURN: return "color-burn";
    case ES_BLEND_HARD_LIGHT: return "hard-light";
    case ES_BLEND_SOFT_LIGHT: return "soft-light";
    case ES_BLEND_DIFFERENCE: return "difference";
    case ES_BLEND_EXCLUSION: return "exclusion";
    case ES_BLEND_HUE: return "hue";
    case ES_BLEND_SATURATION: return "saturation";
    case ES_BLEND_COLOR: return "color";
    case ES_BLEND_LUMINOSITY: return "luminosity";
    default: return nullptr;
    }
}

bool writeStr(ByteSink& sink, const std::string& s) {
    return s.empty() || sink.write(s.data(), s.size());
}

void writeSvgPathElement(std::ostringstream& os, const VectorPath& path) {
    if (path.nodes.empty()) return;
    if (path.variable_width && path.hasStroke()) {
        if (path.hasFill()) {
            os << "  <path d=\"";
            const std::size_t n = path.nodes.size();
            os << 'M' << fmtNum(path.nodes[0].x) << ' ' << fmtNum(path.nodes[0].y);
            const std::size_t segs = path.closed ? n : n - 1u;
            for (std::size_t i = 0; i < segs; ++i) {
                const VectorNode& a = path.nodes[i];
                const VectorNode& b = path.nodes[(i + 1u) % n];
                os << 'C' << fmtNum(a.out_x) << ' ' << fmtNum(a.out_y) << ' '
                   << fmtNum(b.in_x) << ' ' << fmtNum(b.in_y) << ' '
                   << fmtNum(b.x) << ' ' << fmtNum(b.y);
            }
            os << "Z\" fill=\"" << formatHexColor(path.fill_argb) << "\" stroke=\"none\"";
            const float fa = static_cast<float>((path.fill_argb >> 24) & 0xFFu) / 255.0f * path.opacity;
            if (fa < 0.999f) os << " fill-opacity=\"" << fmtNum(fa) << '"';
            os << "/>\n";
        }
        std::vector<std::pair<float, float>> poly;
        computeVariableWidthOutline(path, poly);
        if (poly.size() >= 3u) {
            os << "  <path d=\"M" << fmtNum(poly[0].first) << ' ' << fmtNum(poly[0].second);
            for (std::size_t i = 1; i < poly.size(); ++i) {
                os << 'L' << fmtNum(poly[i].first) << ' ' << fmtNum(poly[i].second);
            }
            os << "Z\" fill=\"" << formatHexColor(path.stroke_argb) << "\" stroke=\"none\"";
            const float sa = static_cast<float>((path.stroke_argb >> 24) & 0xFFu) / 255.0f * path.opacity;
            if (sa < 0.999f) os << " fill-opacity=\"" << fmtNum(sa) << '"';
            os << "/>\n";
        }
        return;
    }

    os << "  <path d=\"M" << fmtNum(path.nodes[0].x) << ' ' << fmtNum(path.nodes[0].y);
    const std::size_t n = path.nodes.size();
    if (n == 1u) {
        os << 'L' << fmtNum(path.nodes[0].x) << ' ' << fmtNum(path.nodes[0].y);
    } else {
        const std::size_t segs = path.closed ? n : n - 1u;
        for (std::size_t i = 0; i < segs; ++i) {
            const VectorNode& a = path.nodes[i];
            const VectorNode& b = path.nodes[(i + 1u) % n];
            const bool straight = std::fabs(a.out_x - a.x) < 1e-3f && std::fabs(a.out_y - a.y) < 1e-3f &&
                                  std::fabs(b.in_x - b.x) < 1e-3f && std::fabs(b.in_y - b.y) < 1e-3f;
            if (straight) {
                os << 'L' << fmtNum(b.x) << ' ' << fmtNum(b.y);
            } else {
                os << 'C' << fmtNum(a.out_x) << ' ' << fmtNum(a.out_y) << ' '
                   << fmtNum(b.in_x) << ' ' << fmtNum(b.in_y) << ' '
                   << fmtNum(b.x) << ' ' << fmtNum(b.y);
            }
        }
        if (path.closed) os << 'Z';
    }
    os << '"';
    if (path.hasFill()) {
        os << " fill=\"" << formatHexColor(path.fill_argb) << '"';
        const float fa = static_cast<float>((path.fill_argb >> 24) & 0xFFu) / 255.0f;
        if (fa < 0.999f) os << " fill-opacity=\"" << fmtNum(fa) << '"';
    } else {
        os << " fill=\"none\"";
    }
    if (path.hasStroke()) {
        os << " stroke=\"" << formatHexColor(path.stroke_argb) << "\" stroke-width=\"" << fmtNum(path.stroke_width) << '"';
        const float sa = static_cast<float>((path.stroke_argb >> 24) & 0xFFu) / 255.0f;
        if (sa < 0.999f) os << " stroke-opacity=\"" << fmtNum(sa) << '"';
        os << " stroke-linecap=\"" << (path.cap == 1u ? "butt" : (path.cap == 2u ? "square" : "round")) << '"';
        os << " stroke-linejoin=\"" << (path.join == 1u ? "miter" : (path.join == 2u ? "bevel" : "round")) << '"';
    } else {
        os << " stroke=\"none\"";
    }
    if (path.opacity < 0.999f) os << " opacity=\"" << fmtNum(path.opacity) << '"';
    os << "/>\n";
}

bool writeExportNode(ByteSink& sink,
                     const SvgExportOptions& options,
                     const std::vector<SvgExportNode>& nodes,
                     const std::unordered_map<int, std::vector<std::size_t>>& children,
                     std::size_t idx,
                     int depth) {
    if (depth > kMaxSvgNestingDepth) return true;
    const SvgExportNode& node = nodes[idx];
    if (!node.visible || node.opacity <= 0.0f) return true;

    std::ostringstream open;
    open.imbue(std::locale::classic());
    open << "<g id=\"layer-" << node.id << '"';
    if (!node.name.empty()) {
        open << " data-name=\"" << xmlEscape(node.name) << '"';
    }
    if (node.kind == ES_NODE_VECTOR) open << " data-esquisse-kind=\"vector\"";
    if (node.opacity < 0.999f) open << " opacity=\"" << fmtNum(node.opacity) << '"';
    if (const char* bm = cssBlendMode(node.blendMode)) {
        open << " style=\"mix-blend-mode:" << bm << '"';
    }
    open << ">\n";
    if (!writeStr(sink, open.str())) return false;

    if (node.kind == ES_NODE_GROUP) {
        const auto it = children.find(node.id);
        if (it != children.end()) {
            for (const std::size_t childIdx : it->second) {
                if (!writeExportNode(sink, options, nodes, children, childIdx, depth + 1)) return false;
            }
        }
    } else if (node.hasVector) {
        std::ostringstream body;
        body.imbue(std::locale::classic());
        for (const VectorPath& p : node.vectorData.paths) {
            writeSvgPathElement(body, p);
        }
        if (!writeStr(sink, body.str())) return false;
    } else if (node.hasText) {
        std::ostringstream body;
        body.imbue(std::locale::classic());
        const SvgTextElement& t = node.text;
        const char* anchor = (t.align == 1) ? "middle" : (t.align == 2 ? "end" : "start");
        body << "  <text x=\"" << fmtNum(t.x) << "\" y=\"" << fmtNum(t.y)
             << "\" font-size=\"" << fmtNum(t.fontPx)
             << "\" fill=\"" << formatHexColor(t.argb)
             << "\" text-anchor=\"" << anchor << '"';
        if (std::fabs(t.angleDeg) > 0.01f) {
            body << " transform=\"rotate(" << fmtNum(t.angleDeg) << ' ' << fmtNum(t.x) << ' ' << fmtNum(t.y) << ")\"";
        }
        body << '>' << xmlEscape(t.text) << "</text>\n";
        if (!writeStr(sink, body.str())) return false;
    } else if (node.hasJournalPaths) {
        std::ostringstream body;
        body.imbue(std::locale::classic());
        for (const VectorPath& p : node.journalPaths) {
            writeSvgPathElement(body, p);
        }
        if (!writeStr(sink, body.str())) return false;
    } else if (options.embedRaster && node.fetchRasterPng) {
        SvgRasterImage img;
        if (node.fetchRasterPng(img) && img.width > 0 && img.height > 0 && !img.pngBytes.empty()) {
            std::ostringstream body;
            body.imbue(std::locale::classic());
            body << "  <image x=\"" << img.x << "\" y=\"" << img.y
                 << "\" width=\"" << img.width << "\" height=\"" << img.height
                 << "\" href=\"data:image/png;base64,";
            if (!writeStr(sink, body.str())) return false;
            const std::string b64 = base64Encode(img.pngBytes);
            if (!writeStr(sink, b64)) return false;
            if (!writeStr(sink, "\"/>\n")) return false;
        }
    }

    return writeStr(sink, "</g>\n");
}

// --- Analyseur SVG (importation sécurisée) ------------------------------------------------------

struct Affine2D {
    float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, e = 0.0f, f = 0.0f;

    Affine2D mul(const Affine2D& o) const noexcept {
        return Affine2D{
            a * o.a + c * o.b,
            b * o.a + d * o.b,
            a * o.c + c * o.d,
            b * o.c + d * o.d,
            a * o.e + c * o.f + e,
            b * o.e + d * o.f + f,
        };
    }

    std::pair<float, float> apply(float x, float y) const noexcept {
        return {a * x + c * y + e, b * x + d * y + f};
    }

    float approxScale() const noexcept {
        const float sx = std::sqrt(a * a + b * b);
        const float sy = std::sqrt(c * c + d * d);
        return std::max(0.01f, 0.5f * (sx + sy));
    }
};

struct SvgStyle {
    bool hasFill = true;
    std::uint32_t fillRgb = 0x000000u;
    bool hasStroke = false;
    std::uint32_t strokeRgb = 0x000000u;
    float strokeWidth = 1.0f;
    float opacity = 1.0f;
    float fillOpacity = 1.0f;
    float strokeOpacity = 1.0f;
    bool hidden = false;   // contenu de <defs>, <clipPath>... : jamais dessiné
    std::uint8_t cap = 0;
    std::uint8_t join = 0;
    Affine2D xform{};
};

std::string trimLower(const std::string& s) {
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1u]))) --e;
    std::string out;
    out.reserve(e - b);
    for (std::size_t i = b; i < e; ++i) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[i]))));
    }
    return out;
}

bool parseColor(const std::string& raw, bool& isNone, std::uint32_t& outRgb) {
    const std::string s = trimLower(raw);
    if (s.empty()) return false;
    if (s == "none" || s == "transparent") {
        isNone = true;
        outRgb = 0;
        return true;
    }
    isNone = false;
    if (s[0] == '#') {
        if (s.size() == 4u) {
            char hex[7] = {s[1], s[1], s[2], s[2], s[3], s[3], '\0'};
            char* endp = nullptr;
            const unsigned long v = std::strtoul(hex, &endp, 16);
            if (endp != nullptr && *endp == '\0') { outRgb = static_cast<std::uint32_t>(v); return true; }
        } else if (s.size() == 7u || s.size() == 9u) {
            char* endp = nullptr;
            const unsigned long v = std::strtoul(s.c_str() + 1, &endp, 16);
            if (endp != nullptr && *endp == '\0') {
                outRgb = static_cast<std::uint32_t>(s.size() == 9u ? (v >> 8) : v) & 0xFFFFFFu;
                return true;
            }
        }
        return false;
    }
    if (s.rfind("rgb(", 0) == 0 || s.rfind("rgba(", 0) == 0) {
        const std::size_t openP = s.find('(');
        const std::size_t closeP = s.find(')');
        if (openP != std::string::npos && closeP != std::string::npos && closeP > openP) {
            const std::string inner = s.substr(openP + 1u, closeP - openP - 1u);
            float comps[4] = {0, 0, 0, 1};
            int n = 0;
            std::size_t pos = 0;
            while (pos < inner.size() && n < 4) {
                while (pos < inner.size() && (std::isspace(static_cast<unsigned char>(inner[pos])) || inner[pos] == ',')) ++pos;
                if (pos >= inner.size()) break;
                char* endp = nullptr;
                float val = std::strtof(inner.c_str() + pos, &endp);
                if (endp == inner.c_str() + pos || !std::isfinite(val)) break;   // strtof accepte « nan »
                pos = static_cast<std::size_t>(endp - inner.c_str());
                if (pos < inner.size() && inner[pos] == '%') { val = val * 2.55f; ++pos; }
                comps[n++] = val;
            }
            if (n >= 3) {
                const auto r = static_cast<std::uint32_t>(std::clamp(comps[0], 0.0f, 255.0f));
                const auto g = static_cast<std::uint32_t>(std::clamp(comps[1], 0.0f, 255.0f));
                const auto b = static_cast<std::uint32_t>(std::clamp(comps[2], 0.0f, 255.0f));
                outRgb = (r << 16) | (g << 8) | b;
                return true;
            }
        }
        return false;
    }
    static const std::unordered_map<std::string, std::uint32_t> kNames = {
        {"black", 0x000000u}, {"white", 0xFFFFFFu}, {"red", 0xFF0000u}, {"green", 0x008000u},
        {"blue", 0x0000FFu}, {"yellow", 0xFFFF00u}, {"cyan", 0x00FFFFu}, {"aqua", 0x00FFFFu},
        {"magenta", 0xFF00FFu}, {"fuchsia", 0xFF00FFu}, {"gray", 0x808080u}, {"grey", 0x808080u},
        {"silver", 0xC0C0C0u}, {"maroon", 0x800000u}, {"purple", 0x800080u}, {"teal", 0x008080u},
        {"navy", 0x000080u}, {"olive", 0x808000u}, {"lime", 0x00FF00u}, {"orange", 0xFFA500u},
        {"brown", 0xA52A2Au}, {"pink", 0xFFC0CBu}, {"gold", 0xFFD700u}, {"indigo", 0x4B0082u},
        {"violet", 0xEE82EEu}, {"crimson", 0xDC143Cu}, {"coral", 0xFF7F50u}, {"salmon", 0xFA8072u},
        {"beige", 0xF5F5DCu}, {"ivory", 0xFFFFF0u}, {"tan", 0xD2B48Cu}, {"darkred", 0x8B0000u},
        {"darkblue", 0x00008Bu}, {"darkgreen", 0x006400u}, {"lightgray", 0xD3D3D3u}, {"darkgray", 0xA9A9A9u},
    };
    const auto it = kNames.find(s);
    if (it != kNames.end()) {
        outRgb = it->second;
        return true;
    }
    return false;
}

bool parseFloatToken(const char* data, std::size_t len, std::size_t& pos, float& out) {
    while (pos < len && (std::isspace(static_cast<unsigned char>(data[pos])) || data[pos] == ',')) ++pos;
    if (pos >= len) return false;
    char* endp = nullptr;
    const float v = std::strtof(data + pos, &endp);
    if (endp == data + pos || !std::isfinite(v)) return false;
    pos = static_cast<std::size_t>(endp - data);
    out = v;
    return true;
}

bool parseFlagToken(const char* data, std::size_t len, std::size_t& pos, bool& out) {
    while (pos < len && (std::isspace(static_cast<unsigned char>(data[pos])) || data[pos] == ',')) ++pos;
    if (pos >= len || (data[pos] != '0' && data[pos] != '1')) return false;
    out = (data[pos] == '1');
    ++pos;
    return true;
}

Affine2D parseTransform(const std::string& raw) {
    Affine2D result{};
    std::size_t pos = 0;
    while (pos < raw.size()) {
        while (pos < raw.size() && (std::isspace(static_cast<unsigned char>(raw[pos])) || raw[pos] == ',')) ++pos;
        const std::size_t openP = raw.find('(', pos);
        if (openP == std::string::npos) break;
        const std::size_t closeP = raw.find(')', openP);
        if (closeP == std::string::npos) break;
        const std::string fn = trimLower(raw.substr(pos, openP - pos));
        const std::string args = raw.substr(openP + 1u, closeP - openP - 1u);
        std::vector<float> nums;
        std::size_t ap = 0;
        float v = 0;
        while (nums.size() < 6u && parseFloatToken(args.c_str(), args.size(), ap, v)) nums.push_back(v);
        Affine2D m{};
        if (fn == "translate" && !nums.empty()) {
            m.e = nums[0];
            m.f = nums.size() > 1u ? nums[1] : 0.0f;
        } else if (fn == "scale" && !nums.empty()) {
            m.a = nums[0];
            m.d = nums.size() > 1u ? nums[1] : nums[0];
        } else if (fn == "rotate" && !nums.empty()) {
            const float rad = nums[0] * (kPi / 180.0f);
            const float cs = std::cos(rad);
            const float sn = std::sin(rad);
            Affine2D r{cs, sn, -sn, cs, 0, 0};
            if (nums.size() >= 3u) {
                Affine2D t1{1, 0, 0, 1, nums[1], nums[2]};
                Affine2D t2{1, 0, 0, 1, -nums[1], -nums[2]};
                m = t1.mul(r).mul(t2);
            } else {
                m = r;
            }
        } else if (fn == "matrix" && nums.size() >= 6u) {
            m = Affine2D{nums[0], nums[1], nums[2], nums[3], nums[4], nums[5]};
        } else if (fn == "skewx" && !nums.empty()) {
            m.c = std::tan(nums[0] * (kPi / 180.0f));
        } else if (fn == "skewy" && !nums.empty()) {
            m.b = std::tan(nums[0] * (kPi / 180.0f));
        }
        result = result.mul(m);
        pos = closeP + 1u;
    }
    return result;
}

float parseLength(const std::string& raw, float fallback = 0.0f) {
    if (raw.empty()) return fallback;
    char* endp = nullptr;
    const float v = std::strtof(raw.c_str(), &endp);
    if (endp == raw.c_str() || !std::isfinite(v)) return fallback;
    return v;
}

void applyStylePair(SvgStyle& st, const std::string& key, const std::string& val) {
    const std::string k = trimLower(key);
    if (k == "fill") {
        bool none = false;
        std::uint32_t rgb = 0;
        if (parseColor(val, none, rgb)) {
            st.hasFill = !none;
            st.fillRgb = rgb;
        }
    } else if (k == "stroke") {
        bool none = false;
        std::uint32_t rgb = 0;
        if (parseColor(val, none, rgb)) {
            st.hasStroke = !none;
            st.strokeRgb = rgb;
        }
    } else if (k == "stroke-width") {
        st.strokeWidth = std::clamp(parseLength(val, st.strokeWidth), 0.0f, 4096.0f);
    } else if (k == "opacity") {
        st.opacity = std::clamp(parseLength(val, st.opacity), 0.0f, 1.0f);
    } else if (k == "fill-opacity") {
        st.fillOpacity = std::clamp(parseLength(val, st.fillOpacity), 0.0f, 1.0f);
    } else if (k == "stroke-opacity") {
        st.strokeOpacity = std::clamp(parseLength(val, st.strokeOpacity), 0.0f, 1.0f);
    } else if (k == "stroke-linecap") {
        const std::string v = trimLower(val);
        st.cap = (v == "butt") ? 1u : (v == "square" ? 2u : 0u);
    } else if (k == "stroke-linejoin") {
        const std::string v = trimLower(val);
        st.join = (v == "miter") ? 1u : (v == "bevel" ? 2u : 0u);
    }
}

void applyStyleAttrs(SvgStyle& st, const std::unordered_map<std::string, std::string>& attrs) {
    for (const char* k : {"fill", "stroke", "stroke-width", "opacity", "fill-opacity", "stroke-opacity",
                          "stroke-linecap", "stroke-linejoin"}) {
        const auto it = attrs.find(k);
        if (it != attrs.end()) applyStylePair(st, k, it->second);
    }
    const auto styleIt = attrs.find("style");
    if (styleIt != attrs.end()) {
        const std::string& css = styleIt->second;
        std::size_t pos = 0;
        while (pos < css.size()) {
            const std::size_t semi = css.find(';', pos);
            const std::string decl = css.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
            const std::size_t colon = decl.find(':');
            if (colon != std::string::npos) {
                applyStylePair(st, decl.substr(0, colon), decl.substr(colon + 1u));
            }
            if (semi == std::string::npos) break;
            pos = semi + 1u;
        }
    }
    const auto trIt = attrs.find("transform");
    if (trIt != attrs.end()) {
        st.xform = st.xform.mul(parseTransform(trIt->second));
    }
}

VectorPath makePathFromStyle(const SvgStyle& st, std::uint32_t id) {
    VectorPath p;
    p.id = id;
    const auto fa = static_cast<std::uint32_t>(std::clamp(st.fillOpacity, 0.0f, 1.0f) * 255.0f + 0.5f);
    const auto sa = static_cast<std::uint32_t>(std::clamp(st.strokeOpacity, 0.0f, 1.0f) * 255.0f + 0.5f);
    p.fill_argb = (st.hasFill && fa > 0u) ? ((fa << 24) | (st.fillRgb & 0xFFFFFFu)) : 0u;
    p.stroke_argb = (st.hasStroke && sa > 0u && st.strokeWidth > 0.0f) ? ((sa << 24) | (st.strokeRgb & 0xFFFFFFu)) : 0u;
    p.stroke_width = std::clamp(st.strokeWidth * st.xform.approxScale(), 0.25f, 4096.0f);
    p.opacity = std::clamp(st.opacity, 0.0f, 1.0f);
    p.cap = st.cap;
    p.join = st.join;
    return p;
}

void pushCubic(VectorPath& p, float x1, float y1, float x2, float y2, float x3, float y3, float w) {
    if (p.nodes.empty() || p.nodes.size() >= kMaxVectorNodesPerPath) return;
    p.nodes.back().out_x = x1;
    p.nodes.back().out_y = y1;
    p.nodes.push_back(VectorNode{x3, y3, x2, y2, x3, y3, w});
}

// Conversion d'arc elliptique SVG en 1..4 segments Bézier cubiques.
void appendSvgArc(VectorPath& p, float x1, float y1, float rxIn, float ryIn, float xAxisRotDeg,
                  bool largeArc, bool sweep, float x2, float y2, float w) {
    if (std::fabs(x2 - x1) < 1e-4f && std::fabs(y2 - y1) < 1e-4f) return;
    float rx = std::fabs(rxIn);
    float ry = std::fabs(ryIn);
    if (rx < 1e-4f || ry < 1e-4f) {
        if (p.nodes.size() < kMaxVectorNodesPerPath) {
            p.nodes.push_back(VectorNode{x2, y2, x2, y2, x2, y2, w});
        }
        return;
    }
    const float phi = xAxisRotDeg * (kPi / 180.0f);
    const float cosPhi = std::cos(phi);
    const float sinPhi = std::sin(phi);
    const float dx2 = 0.5f * (x1 - x2);
    const float dy2 = 0.5f * (y1 - y2);
    const float x1p = cosPhi * dx2 + sinPhi * dy2;
    const float y1p = -sinPhi * dx2 + cosPhi * dy2;
    const float lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lam > 1.0f) {
        const float s = std::sqrt(lam);
        rx *= s;
        ry *= s;
    }
    const float rx2 = rx * rx;
    const float ry2 = ry * ry;
    const float x1p2 = x1p * x1p;
    const float y1p2 = y1p * y1p;
    const float num = std::max(0.0f, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2);
    const float den = std::max(1e-8f, rx2 * y1p2 + ry2 * x1p2);
    const float coef = ((largeArc == sweep) ? -1.0f : 1.0f) * std::sqrt(num / den);
    const float cxp = coef * (rx * y1p / ry);
    const float cyp = coef * (-ry * x1p / rx);
    const float cx = cosPhi * cxp - sinPhi * cyp + 0.5f * (x1 + x2);
    const float cy = sinPhi * cxp + cosPhi * cyp + 0.5f * (y1 + y2);

    const auto angle = [](float ux, float uy, float vx, float vy) {
        const float dot = ux * vx + uy * vy;
        const float det = ux * vy - uy * vx;
        return std::atan2(det, dot);
    };
    const float vx = (x1p - cxp) / rx;
    const float vy = (y1p - cyp) / ry;
    const float wx = (-x1p - cxp) / rx;
    const float wy = (-y1p - cyp) / ry;
    const float theta1 = angle(1.0f, 0.0f, vx, vy);
    float dTheta = angle(vx, vy, wx, wy);
    if (!sweep && dTheta > 0.0f) dTheta -= 2.0f * kPi;
    else if (sweep && dTheta < 0.0f) dTheta += 2.0f * kPi;

    // Des valeurs démesurées débordent en NaN : l'arc devient un segment (écarté ensuite s'il est hors bornes).
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(theta1) || !std::isfinite(dTheta)) {
        if (p.nodes.size() < kMaxVectorNodesPerPath) p.nodes.push_back(VectorNode{x2, y2, x2, y2, x2, y2, w});
        return;
    }

    const int segs = std::clamp(static_cast<int>(std::ceil(std::fabs(dTheta) / (0.5f * kPi))), 1, 4);
    const float step = dTheta / static_cast<float>(segs);
    const float alpha = std::sin(step) * (std::sqrt(4.0f + 3.0f * std::pow(std::tan(step * 0.5f), 2.0f)) - 1.0f) / 3.0f;
    float t0 = theta1;
    for (int i = 0; i < segs; ++i) {
        const float t1 = t0 + step;
        const float ct0 = std::cos(t0), st0 = std::sin(t0);
        const float ct1 = std::cos(t1), st1 = std::sin(t1);
        const auto pt = [&](float ex, float ey) {
            return std::pair<float, float>{cosPhi * rx * ex - sinPhi * ry * ey + cx,
                                           sinPhi * rx * ex + cosPhi * ry * ey + cy};
        };
        const auto p0 = pt(ct0, st0);
        const auto p3 = pt(ct1, st1);
        const auto p1 = pt(ct0 - alpha * st0, st0 + alpha * ct0);
        const auto p2 = pt(ct1 + alpha * st1, st1 - alpha * ct1);
        (void)p0;
        pushCubic(p, p1.first, p1.second, p2.first, p2.second, p3.first, p3.second, w);
        t0 = t1;
    }
}

void transformPathNodes(VectorPath& p, const Affine2D& m) {
    for (VectorNode& n : p.nodes) {
        const auto xy = m.apply(n.x, n.y);
        const auto inxy = m.apply(n.in_x, n.in_y);
        const auto outxy = m.apply(n.out_x, n.out_y);
        n.x = xy.first; n.y = xy.second;
        n.in_x = inxy.first; n.in_y = inxy.second;
        n.out_x = outxy.first; n.out_y = outxy.second;
        n.width = p.stroke_width;
    }
}

void parsePathData(const std::string& d, const SvgStyle& st, std::vector<VectorPath>& outPaths) {
    const char* s = d.c_str();
    const std::size_t len = d.size();
    std::size_t pos = 0;
    char cmd = 0;
    float curX = 0.0f, curY = 0.0f;
    float startX = 0.0f, startY = 0.0f;
    float lastCtrlX = 0.0f, lastCtrlY = 0.0f;
    char prevCmd = 0;

    VectorPath cur;
    bool hasCur = false;
    std::size_t addedNodes = 0;
    auto flushSub = [&]() {
        if (hasCur && !cur.nodes.empty() && outPaths.size() < kMaxVectorPathsPerLayer) {
            if (cur.hasStroke() || cur.hasFill()) {
                transformPathNodes(cur, st.xform);
                addedNodes += cur.nodes.size();
                outPaths.push_back(std::move(cur));
            }
        }
        cur = VectorPath{};
        hasCur = false;
    };

    while (pos < len && addedNodes <= kMaxSvgTotalNodes) {
        while (pos < len && (std::isspace(static_cast<unsigned char>(s[pos])) || s[pos] == ',')) ++pos;
        if (pos >= len) break;
        if (std::isalpha(static_cast<unsigned char>(s[pos]))) {
            cmd = s[pos++];
        } else if (cmd == 0) {
            break;
        }
        const bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
        const char uc = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
        if (uc == 'Z') {
            if (hasCur) {
                cur.closed = true;
                flushSub();
            }
            curX = startX;
            curY = startY;
            prevCmd = uc;
            cmd = 0;
            continue;
        }
        if (uc == 'M') {
            float x = 0, y = 0;
            if (!parseFloatToken(s, len, pos, x) || !parseFloatToken(s, len, pos, y)) break;
            flushSub();
            cur = makePathFromStyle(st, static_cast<std::uint32_t>(outPaths.size() + 1u));
            hasCur = true;
            curX = rel ? curX + x : x;
            curY = rel ? curY + y : y;
            startX = curX;
            startY = curY;
            cur.nodes.push_back(VectorNode{curX, curY, curX, curY, curX, curY, cur.stroke_width});
            cmd = rel ? 'l' : 'L';
            prevCmd = uc;
            continue;
        }
        if (!hasCur) {
            cur = makePathFromStyle(st, static_cast<std::uint32_t>(outPaths.size() + 1u));
            cur.nodes.push_back(VectorNode{curX, curY, curX, curY, curX, curY, cur.stroke_width});
            hasCur = true;
        }
        if (uc == 'L') {
            float x = 0, y = 0;
            if (!parseFloatToken(s, len, pos, x) || !parseFloatToken(s, len, pos, y)) break;
            curX = rel ? curX + x : x;
            curY = rel ? curY + y : y;
            if (cur.nodes.size() < kMaxVectorNodesPerPath) {
                cur.nodes.push_back(VectorNode{curX, curY, curX, curY, curX, curY, cur.stroke_width});
            }
        } else if (uc == 'H') {
            float x = 0;
            if (!parseFloatToken(s, len, pos, x)) break;
            curX = rel ? curX + x : x;
            if (cur.nodes.size() < kMaxVectorNodesPerPath) {
                cur.nodes.push_back(VectorNode{curX, curY, curX, curY, curX, curY, cur.stroke_width});
            }
        } else if (uc == 'V') {
            float y = 0;
            if (!parseFloatToken(s, len, pos, y)) break;
            curY = rel ? curY + y : y;
            if (cur.nodes.size() < kMaxVectorNodesPerPath) {
                cur.nodes.push_back(VectorNode{curX, curY, curX, curY, curX, curY, cur.stroke_width});
            }
        } else if (uc == 'C') {
            float x1, y1, x2, y2, x, y;
            if (!parseFloatToken(s, len, pos, x1) || !parseFloatToken(s, len, pos, y1) ||
                !parseFloatToken(s, len, pos, x2) || !parseFloatToken(s, len, pos, y2) ||
                !parseFloatToken(s, len, pos, x) || !parseFloatToken(s, len, pos, y)) break;
            if (rel) { x1 += curX; y1 += curY; x2 += curX; y2 += curY; x += curX; y += curY; }
            pushCubic(cur, x1, y1, x2, y2, x, y, cur.stroke_width);
            lastCtrlX = x2; lastCtrlY = y2;
            curX = x; curY = y;
        } else if (uc == 'S') {
            float x2, y2, x, y;
            if (!parseFloatToken(s, len, pos, x2) || !parseFloatToken(s, len, pos, y2) ||
                !parseFloatToken(s, len, pos, x) || !parseFloatToken(s, len, pos, y)) break;
            float x1 = (prevCmd == 'C' || prevCmd == 'S') ? (2.0f * curX - lastCtrlX) : curX;
            float y1 = (prevCmd == 'C' || prevCmd == 'S') ? (2.0f * curY - lastCtrlY) : curY;
            if (rel) { x2 += curX; y2 += curY; x += curX; y += curY; }
            pushCubic(cur, x1, y1, x2, y2, x, y, cur.stroke_width);
            lastCtrlX = x2; lastCtrlY = y2;
            curX = x; curY = y;
        } else if (uc == 'Q') {
            float qx, qy, x, y;
            if (!parseFloatToken(s, len, pos, qx) || !parseFloatToken(s, len, pos, qy) ||
                !parseFloatToken(s, len, pos, x) || !parseFloatToken(s, len, pos, y)) break;
            if (rel) { qx += curX; qy += curY; x += curX; y += curY; }
            const float c1x = curX + (2.0f / 3.0f) * (qx - curX);
            const float c1y = curY + (2.0f / 3.0f) * (qy - curY);
            const float c2x = x + (2.0f / 3.0f) * (qx - x);
            const float c2y = y + (2.0f / 3.0f) * (qy - y);
            pushCubic(cur, c1x, c1y, c2x, c2y, x, y, cur.stroke_width);
            lastCtrlX = qx; lastCtrlY = qy;
            curX = x; curY = y;
        } else if (uc == 'T') {
            float x, y;
            if (!parseFloatToken(s, len, pos, x) || !parseFloatToken(s, len, pos, y)) break;
            float qx = (prevCmd == 'Q' || prevCmd == 'T') ? (2.0f * curX - lastCtrlX) : curX;
            float qy = (prevCmd == 'Q' || prevCmd == 'T') ? (2.0f * curY - lastCtrlY) : curY;
            if (rel) { x += curX; y += curY; }
            const float c1x = curX + (2.0f / 3.0f) * (qx - curX);
            const float c1y = curY + (2.0f / 3.0f) * (qy - curY);
            const float c2x = x + (2.0f / 3.0f) * (qx - x);
            const float c2y = y + (2.0f / 3.0f) * (qy - y);
            pushCubic(cur, c1x, c1y, c2x, c2y, x, y, cur.stroke_width);
            lastCtrlX = qx; lastCtrlY = qy;
            curX = x; curY = y;
        } else if (uc == 'A') {
            float rx, ry, rot, x, y;
            bool largeArc = false, sweep = false;
            if (!parseFloatToken(s, len, pos, rx) || !parseFloatToken(s, len, pos, ry) ||
                !parseFloatToken(s, len, pos, rot) || !parseFlagToken(s, len, pos, largeArc) ||
                !parseFlagToken(s, len, pos, sweep) || !parseFloatToken(s, len, pos, x) ||
                !parseFloatToken(s, len, pos, y)) break;
            if (rel) { x += curX; y += curY; }
            appendSvgArc(cur, curX, curY, rx, ry, rot, largeArc, sweep, x, y, cur.stroke_width);
            curX = x; curY = y;
        } else {
            break;
        }
        prevCmd = uc;
    }
    flushSub();
}

void addEllipsePath(float cx, float cy, float rx, float ry, const SvgStyle& st, std::vector<VectorPath>& outPaths) {
    if (rx <= 0.0f || ry <= 0.0f || outPaths.size() >= kMaxVectorPathsPerLayer) return;
    VectorPath p = makePathFromStyle(st, static_cast<std::uint32_t>(outPaths.size() + 1u));
    const float kx = rx * kKappa;
    const float ky = ry * kKappa;
    p.closed = true;
    p.nodes = {
        VectorNode{cx, cy - ry, cx - kx, cy - ry, cx + kx, cy - ry, p.stroke_width},
        VectorNode{cx + rx, cy, cx + rx, cy - ky, cx + rx, cy + ky, p.stroke_width},
        VectorNode{cx, cy + ry, cx + kx, cy + ry, cx - kx, cy + ry, p.stroke_width},
        VectorNode{cx - rx, cy, cx - rx, cy + ky, cx - rx, cy - ky, p.stroke_width},
    };
    if (!p.hasStroke() && !p.hasFill()) return;
    transformPathNodes(p, st.xform);
    outPaths.push_back(std::move(p));
}

void addRectPath(float x, float y, float w, float h, float rx, float ry,
                 const SvgStyle& st, std::vector<VectorPath>& outPaths) {
    if (w <= 0.0f || h <= 0.0f || outPaths.size() >= kMaxVectorPathsPerLayer) return;
    rx = std::clamp(rx, 0.0f, w * 0.5f);
    ry = std::clamp(ry, 0.0f, h * 0.5f);
    if (rx <= 0.0f && ry <= 0.0f) {
        VectorPath p = makePathFromStyle(st, static_cast<std::uint32_t>(outPaths.size() + 1u));
        p.closed = true;
        p.nodes = {
            VectorNode{x, y, x, y, x, y, p.stroke_width},
            VectorNode{x + w, y, x + w, y, x + w, y, p.stroke_width},
            VectorNode{x + w, y + h, x + w, y + h, x + w, y + h, p.stroke_width},
            VectorNode{x, y + h, x, y + h, x, y + h, p.stroke_width},
        };
        if (!p.hasStroke() && !p.hasFill()) return;
        transformPathNodes(p, st.xform);
        outPaths.push_back(std::move(p));
        return;
    }
    if (rx <= 0.0f) rx = ry;
    if (ry <= 0.0f) ry = rx;
    std::ostringstream d;
    d.imbue(std::locale::classic());
    d << "M" << (x + rx) << " " << y
      << "H" << (x + w - rx)
      << "A" << rx << " " << ry << " 0 0 1 " << (x + w) << " " << (y + ry)
      << "V" << (y + h - ry)
      << "A" << rx << " " << ry << " 0 0 1 " << (x + w - rx) << " " << (y + h)
      << "H" << (x + rx)
      << "A" << rx << " " << ry << " 0 0 1 " << x << " " << (y + h - ry)
      << "V" << (y + ry)
      << "A" << rx << " " << ry << " 0 0 1 " << (x + rx) << " " << y << "Z";
    parsePathData(d.str(), st, outPaths);
}

void addPolyPath(const std::string& ptsRaw, bool closed, const SvgStyle& st, std::vector<VectorPath>& outPaths) {
    if (outPaths.size() >= kMaxVectorPathsPerLayer) return;
    VectorPath p = makePathFromStyle(st, static_cast<std::uint32_t>(outPaths.size() + 1u));
    std::size_t pos = 0;
    float x = 0, y = 0;
    while (p.nodes.size() < kMaxVectorNodesPerPath &&
           parseFloatToken(ptsRaw.c_str(), ptsRaw.size(), pos, x) &&
           parseFloatToken(ptsRaw.c_str(), ptsRaw.size(), pos, y)) {
        p.nodes.push_back(VectorNode{x, y, x, y, x, y, p.stroke_width});
    }
    if (p.nodes.size() < 2u) return;
    p.closed = closed;
    if (!p.hasStroke() && !p.hasFill()) return;
    transformPathNodes(p, st.xform);
    outPaths.push_back(std::move(p));
}

bool skipUntil(const char* data, std::size_t size, std::size_t& pos, const char* needle) {
    const std::size_t nLen = std::strlen(needle);
    while (pos + nLen <= size) {
        if (std::memcmp(data + pos, needle, nLen) == 0) {
            pos += nLen;
            return true;
        }
        ++pos;
    }
    pos = size;
    return false;
}

void skipDoctype(const char* data, std::size_t size, std::size_t& pos) {
    int bracketDepth = 0;
    while (pos < size) {
        const char ch = data[pos++];
        if (ch == '[') ++bracketDepth;
        else if (ch == ']' && bracketDepth > 0) --bracketDepth;
        else if (ch == '>' && bracketDepth == 0) break;
    }
}

void parseTagAttributes(const char* data, std::size_t size, std::size_t& pos,
                        std::unordered_map<std::string, std::string>& attrs,
                        bool& selfClosing) {
    selfClosing = false;
    while (pos < size) {
        while (pos < size && std::isspace(static_cast<unsigned char>(data[pos]))) ++pos;
        if (pos >= size) break;
        if (data[pos] == '>') { ++pos; break; }
        if (data[pos] == '/' && pos + 1u < size && data[pos + 1u] == '>') {
            selfClosing = true;
            pos += 2u;
            break;
        }
        const std::size_t kStart = pos;
        while (pos < size && data[pos] != '=' && !std::isspace(static_cast<unsigned char>(data[pos])) &&
               data[pos] != '>' && data[pos] != '/') {
            ++pos;
        }
        std::string key = trimLower(std::string(data + kStart, pos - kStart));
        while (pos < size && std::isspace(static_cast<unsigned char>(data[pos]))) ++pos;
        if (pos >= size || data[pos] != '=') {
            // Un « / » isolé donne une clé vide : il faut le dépasser, sinon la boucle n'avance plus.
            if (pos == kStart && pos < size) ++pos;
            continue;
        }
        ++pos; // '='
        while (pos < size && std::isspace(static_cast<unsigned char>(data[pos]))) ++pos;
        if (pos >= size) break;
        std::string val;
        if (data[pos] == '"' || data[pos] == '\'') {
            const char q = data[pos++];
            const std::size_t vStart = pos;
            while (pos < size && data[pos] != q) ++pos;
            val = xmlDecodeEntities(std::string(data + vStart, pos - vStart));
            if (pos < size) ++pos;
        } else {
            const std::size_t vStart = pos;
            while (pos < size && !std::isspace(static_cast<unsigned char>(data[pos])) && data[pos] != '>') ++pos;
            val = xmlDecodeEntities(std::string(data + vStart, pos - vStart));
        }
        if (!key.empty()) attrs[std::move(key)] = std::move(val);
    }
}

// Un transform hostile peut déborder en infini : un tel chemin rendrait state.bin illisible.
void dropOutOfRangePaths(SvgImportResult& res) {
    const auto unusable = [](const VectorPath& p) {
        return !vector_io::isValidPath(p) || !vector_io::isWithinCoordRange(p);
    };
    const auto end = std::remove_if(res.paths.begin(), res.paths.end(), unusable);
    res.skippedElements += static_cast<std::size_t>(res.paths.end() - end);
    res.paths.erase(end, res.paths.end());
}

void fitResultToCanvas(SvgImportResult& res, int targetW, int targetH) {
    if (res.paths.empty()) return;
    float vw = res.viewBoxWidth;
    float vh = res.viewBoxHeight;
    float shiftX = 0.0f;
    float shiftY = 0.0f;
    if (vw <= 0.0f || vh <= 0.0f) {
        VectorBounds total = vectorPathBounds(res.paths[0]);
        for (std::size_t i = 1; i < res.paths.size(); ++i) {
            const VectorBounds b = vectorPathBounds(res.paths[i]);
            total.x0 = std::min(total.x0, b.x0);
            total.y0 = std::min(total.y0, b.y0);
            total.x1 = std::max(total.x1, b.x1);
            total.y1 = std::max(total.y1, b.y1);
        }
        shiftX = -total.x0;
        shiftY = -total.y0;
        vw = std::max(1.0f, total.x1 - total.x0);
        vh = std::max(1.0f, total.y1 - total.y0);
        res.viewBoxWidth = vw;
        res.viewBoxHeight = vh;
    }
    if (targetW <= 0 || targetH <= 0) return;
    const float sx = static_cast<float>(targetW) / vw;
    const float sy = static_cast<float>(targetH) / vh;
    const float scale = std::min(sx, sy);
    if (!std::isfinite(scale) || scale <= 0.0f) return;
    const float ox = 0.5f * (static_cast<float>(targetW) - vw * scale) + shiftX * scale;
    const float oy = 0.5f * (static_cast<float>(targetH) - vh * scale) + shiftY * scale;
    for (VectorPath& p : res.paths) {
        p.stroke_width = std::clamp(p.stroke_width * scale, 0.25f, 4096.0f);
        for (VectorNode& n : p.nodes) {
            n.x = n.x * scale + ox; n.y = n.y * scale + oy;
            n.in_x = n.in_x * scale + ox; n.in_y = n.in_y * scale + oy;
            n.out_x = n.out_x * scale + ox; n.out_y = n.out_y * scale + oy;
            n.width = p.stroke_width;
        }
    }
}

} // namespace

FormatStatus writeSvgDocument(ByteSink& sink,
                              const SvgExportOptions& options,
                              const std::vector<SvgExportNode>& nodes) {
    if (options.width <= 0 || options.height <= 0) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Dimensions SVG invalides");
    }
    std::ostringstream header;
    header.imbue(std::locale::classic());
    header << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 "
           << options.width << ' ' << options.height
           << "\" width=\"" << options.width << "\" height=\"" << options.height << "\">\n";
    if (options.withPaper) {
        header << "<rect x=\"0\" y=\"0\" width=\"" << options.width << "\" height=\"" << options.height
               << "\" fill=\"" << formatHexColor(options.paperArgb) << "\"/>\n";
    }
    if (!writeStr(sink, header.str())) {
        return FormatStatus::fail(FormatError::IoError, "Écriture en-tête SVG impossible");
    }

    std::unordered_map<int, std::vector<std::size_t>> children;
    std::vector<std::size_t> roots;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].parentId == 0) roots.push_back(i);
        else children[nodes[i].parentId].push_back(i);
    }
    for (const std::size_t rootIdx : roots) {
        if (!writeExportNode(sink, options, nodes, children, rootIdx, 0)) {
            return FormatStatus::fail(FormatError::IoError, "Écriture calque SVG impossible");
        }
    }
    if (!writeStr(sink, "</svg>\n")) {
        return FormatStatus::fail(FormatError::IoError, "Écriture fin SVG impossible");
    }
    return FormatStatus::success();
}

FormatStatus parseSvgBuffer(const char* data, std::size_t size,
                            int targetCanvasW, int targetCanvasH,
                            SvgImportResult& out) {
    out = SvgImportResult{};
    if (data == nullptr || size == 0u) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Tampon SVG vide");
    }
    if (size > kMaxSvgInputBytes) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Fichier SVG trop volumineux (> 8 Mio)");
    }

    std::vector<SvgStyle> styleStack;
    styleStack.emplace_back();
    std::vector<std::string> tagStack;
    bool sawSvgRoot = false;
    std::size_t pos = 0;
    float vbMinX = 0.0f, vbMinY = 0.0f;
    std::size_t totalNodes = 0;

    while (pos < size) {
        const void* lt = std::memchr(data + pos, '<', size - pos);
        if (lt == nullptr) break;
        pos = static_cast<std::size_t>(static_cast<const char*>(lt) - data) + 1u;
        if (pos >= size) break;

        if (pos + 3u <= size && std::memcmp(data + pos, "!--", 3) == 0) {
            pos += 3u;
            skipUntil(data, size, pos, "-->");
            continue;
        }
        if (data[pos] == '?') {
            ++pos;
            skipUntil(data, size, pos, "?>");
            continue;
        }
        if (data[pos] == '!') {
            ++pos;
            // Ignore DOCTYPE/ENTITY/CDATA sans aucune expansion XXE.
            skipDoctype(data, size, pos);
            continue;
        }
        if (data[pos] == '/') {
            ++pos;
            const std::size_t nStart = pos;
            while (pos < size && data[pos] != '>' && !std::isspace(static_cast<unsigned char>(data[pos]))) ++pos;
            const std::string closeTag = trimLower(std::string(data + nStart, pos - nStart));
            skipUntil(data, size, pos, ">");
            if (!tagStack.empty() && tagStack.back() == closeTag) {
                tagStack.pop_back();
                if (styleStack.size() > 1u) styleStack.pop_back();
            }
            continue;
        }

        const std::size_t nStart = pos;
        while (pos < size && !std::isspace(static_cast<unsigned char>(data[pos])) &&
               data[pos] != '>' && data[pos] != '/') {
            ++pos;
        }
        const std::string tag = trimLower(std::string(data + nStart, pos - nStart));
        std::unordered_map<std::string, std::string> attrs;
        bool selfClosing = false;
        parseTagAttributes(data, size, pos, attrs, selfClosing);

        if (static_cast<int>(styleStack.size()) > kMaxSvgNestingDepth + 1) {
            return FormatStatus::fail(FormatError::Corrupted, "Imbrication SVG excessive");
        }

        SvgStyle curStyle = styleStack.back();
        applyStyleAttrs(curStyle, attrs);

        if (tag == "defs" || tag == "clippath" || tag == "mask" || tag == "pattern" || tag == "symbol" ||
            tag == "marker") {
            curStyle.hidden = true;
        }

        const std::size_t pathsBefore = out.paths.size();
        if (tag == "svg") {
            sawSvgRoot = true;
            const auto vbIt = attrs.find("viewbox");
            if (vbIt != attrs.end()) {
                std::size_t vp = 0;
                float x, y, w, h;
                if (parseFloatToken(vbIt->second.c_str(), vbIt->second.size(), vp, x) &&
                    parseFloatToken(vbIt->second.c_str(), vbIt->second.size(), vp, y) &&
                    parseFloatToken(vbIt->second.c_str(), vbIt->second.size(), vp, w) &&
                    parseFloatToken(vbIt->second.c_str(), vbIt->second.size(), vp, h) &&
                    w > 0.0f && h > 0.0f) {
                    vbMinX = x;
                    vbMinY = y;
                    out.viewBoxWidth = w;
                    out.viewBoxHeight = h;
                    curStyle.xform = curStyle.xform.mul(Affine2D{1, 0, 0, 1, -vbMinX, -vbMinY});
                }
            }
            if (out.viewBoxWidth <= 0.0f) {
                const auto wIt = attrs.find("width");
                const auto hIt = attrs.find("height");
                if (wIt != attrs.end()) out.viewBoxWidth = parseLength(wIt->second, 0.0f);
                if (hIt != attrs.end()) out.viewBoxHeight = parseLength(hIt->second, 0.0f);
            }
        } else if (curStyle.hidden) {
            // Définitions réutilisables : rien à dessiner.
        } else if (tag == "path") {
            const auto dIt = attrs.find("d");
            if (dIt != attrs.end()) parsePathData(dIt->second, curStyle, out.paths);
        } else if (tag == "line") {
            const float x1 = parseLength(attrs["x1"]), y1 = parseLength(attrs["y1"]);
            const float x2 = parseLength(attrs["x2"]), y2 = parseLength(attrs["y2"]);
            std::ostringstream d;
            d.imbue(std::locale::classic());
            d << "M" << x1 << " " << y1 << "L" << x2 << " " << y2;
            SvgStyle ls = curStyle;
            ls.hasFill = false;
            parsePathData(d.str(), ls, out.paths);
        } else if (tag == "polyline") {
            addPolyPath(attrs["points"], false, curStyle, out.paths);
        } else if (tag == "polygon") {
            addPolyPath(attrs["points"], true, curStyle, out.paths);
        } else if (tag == "rect") {
            addRectPath(parseLength(attrs["x"]), parseLength(attrs["y"]),
                        parseLength(attrs["width"]), parseLength(attrs["height"]),
                        parseLength(attrs["rx"]), parseLength(attrs["ry"]),
                        curStyle, out.paths);
        } else if (tag == "circle") {
            const float r = parseLength(attrs["r"]);
            addEllipsePath(parseLength(attrs["cx"]), parseLength(attrs["cy"]), r, r, curStyle, out.paths);
        } else if (tag == "ellipse") {
            addEllipsePath(parseLength(attrs["cx"]), parseLength(attrs["cy"]),
                           parseLength(attrs["rx"]), parseLength(attrs["ry"]), curStyle, out.paths);
        } else if (tag != "g" && tag != "defs" && tag != "title" && tag != "desc" && tag != "metadata") {
            ++out.skippedElements;
        }

        for (std::size_t i = pathsBefore; i < out.paths.size(); ++i) totalNodes += out.paths[i].nodes.size();
        if (totalNodes > kMaxSvgTotalNodes) {
            return FormatStatus::fail(FormatError::LimitExceeded, "SVG trop détaillé (> 262 144 nœuds)");
        }

        if (!selfClosing) {
            tagStack.push_back(tag);
            styleStack.push_back(curStyle);
        }
    }

    if (!sawSvgRoot) {
        return FormatStatus::fail(FormatError::Corrupted, "Élément racine <svg> introuvable");
    }
    dropOutOfRangePaths(out);
    fitResultToCanvas(out, targetCanvasW, targetCanvasH);
    dropOutOfRangePaths(out);
    for (std::size_t i = 0; i < out.paths.size(); ++i) {
        out.paths[i].id = static_cast<std::uint32_t>(i + 1u);
    }
    return FormatStatus::success();
}

FormatStatus importSvgFile(const std::string& path,
                           int targetCanvasW, int targetCanvasH,
                           SvgImportResult& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return FormatStatus::fail(FormatError::IoError, "Impossible d'ouvrir le fichier SVG");
    }
    const std::streamsize sz = in.tellg();
    if (sz <= 0) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Fichier SVG vide");
    }
    if (static_cast<std::size_t>(sz) > kMaxSvgInputBytes) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Fichier SVG trop volumineux (> 8 Mio)");
    }
    in.seekg(0, std::ios::beg);
    std::string buf(static_cast<std::size_t>(sz), '\0');
    if (!in.read(&buf[0], sz)) {
        return FormatStatus::fail(FormatError::IoError, "Lecture SVG incomplète");
    }
    return parseSvgBuffer(buf.data(), buf.size(), targetCanvasW, targetCanvasH, out);
}

} // namespace esquisse::formats
