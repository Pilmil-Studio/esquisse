// Outil CLI autonome de vérification des preuves Esquisse (Niveau 1 + Niveau 2 par rejeu CPU).
// Lie OpenSSL::Crypto uniquement dans ce binaire hôte (jamais dans libesquisse_engine, Android ou iOS).
#include <openssl/bn.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "doc/sha256.hpp"
#include "esquisse_engine.h"
#include "formats/FormatTypes.hpp"
#include "formats/OraCodec.hpp"
#include "formats/PerceptualHash.hpp"
#include "formats/PngCodec.hpp"
#include "formats/ZipCodec.hpp"

namespace {

namespace fs = std::filesystem;
using esquisse::Digest256;
using esquisse::Sha256;

constexpr char kDomainSig[] = "ESQUISSE-PROOF-SIG-V1";
constexpr char kDomainRevoke[] = "ESQUISSE-KEY-REVOKE-V1";
constexpr char kDomainRotate[] = "ESQUISSE-KEY-ROTATE-V1";
constexpr char kDomainDeviceCert[] = "ESQUISSE-DEVICE-CERT-V1";
constexpr char kCrockford[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr std::size_t kMaxFileBytes = 256u * 1024u * 1024u;
constexpr std::size_t kMaxZipEntryBytes = 64u * 1024u * 1024u;

// --- Mini parseur JSON autonome ---

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

struct JsonValue {
    std::variant<std::nullptr_t, bool, std::int64_t, double, std::string, JsonArray, JsonObject> v = nullptr;

    bool isObject() const { return std::holds_alternative<JsonObject>(v); }
    bool isArray() const { return std::holds_alternative<JsonArray>(v); }
    bool isString() const { return std::holds_alternative<std::string>(v); }
    bool isBool() const { return std::holds_alternative<bool>(v); }
    bool isInt() const { return std::holds_alternative<std::int64_t>(v); }
    const JsonObject& asObject() const { return std::get<JsonObject>(v); }
    const JsonArray& asArray() const { return std::get<JsonArray>(v); }
    const std::string& asString() const { return std::get<std::string>(v); }
    bool asBool() const { return std::get<bool>(v); }
    std::int64_t asInt() const {
        if (std::holds_alternative<std::int64_t>(v)) return std::get<std::int64_t>(v);
        if (std::holds_alternative<double>(v)) return static_cast<std::int64_t>(std::get<double>(v));
        return 0;
    }

    const JsonValue* get(const std::string& key) const {
        if (!isObject()) return nullptr;
        const auto& obj = asObject();
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }
    std::string getString(const std::string& key, const std::string& def = {}) const {
        const JsonValue* child = get(key);
        return (child && child->isString()) ? child->asString() : def;
    }
    std::uint64_t getUint(const std::string& key, std::uint64_t def = 0) const {
        const JsonValue* child = get(key);
        if (!child) return def;
        if (child->isInt()) return child->asInt() < 0 ? 0 : static_cast<std::uint64_t>(child->asInt());
        return def;
    }
    bool getBool(const std::string& key, bool def = false) const {
        const JsonValue* child = get(key);
        return (child && child->isBool()) ? child->asBool() : def;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : src_(src) {}

    bool parse(JsonValue& out) {
        skipWs();
        if (!parseValue(out, 0)) return false;
        skipWs();
        return pos_ == src_.size();
    }

private:
    void skipWs() {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\n' || src_[pos_] == '\r')) {
            ++pos_;
        }
    }

    bool parseHex4(std::uint32_t& out) {
        if (pos_ + 4 > src_.size()) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<std::uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    static void appendUtf8(std::string& s, std::uint32_t cp) {
        if (cp <= 0x7fu) {
            s.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7ffu) {
            s.push_back(static_cast<char>(0xc0u | (cp >> 6)));
            s.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        } else if (cp <= 0xffffu) {
            s.push_back(static_cast<char>(0xe0u | (cp >> 12)));
            s.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3fu)));
            s.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        } else {
            s.push_back(static_cast<char>(0xf0u | (cp >> 18)));
            s.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3fu)));
            s.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3fu)));
            s.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        }
    }

    bool parseString(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char e = src_[pos_++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!parseHex4(cp)) return false;
                    if (cp >= 0xd800u && cp <= 0xdbffu) {
                        if (pos_ + 2 > src_.size() || src_[pos_] != '\\' || src_[pos_ + 1] != 'u') return false;
                        pos_ += 2;
                        std::uint32_t lo = 0;
                        if (!parseHex4(lo) || lo < 0xdc00u || lo > 0xdfffu) return false;
                        cp = 0x10000u + (((cp - 0xd800u) << 10) | (lo - 0xdc00u));
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseNumber(JsonValue& out) {
        std::size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') ++pos_;
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        bool isFloat = false;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            isFloat = true;
            ++pos_;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            isFloat = true;
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        const std::string token(src_.substr(start, pos_ - start));
        if (token.empty() || token == "-") return false;
        try {
            if (isFloat) {
                out.v = std::stod(token);
            } else {
                out.v = static_cast<std::int64_t>(std::stoll(token));
            }
        } catch (...) {
            return false;
        }
        return true;
    }

    bool parseValue(JsonValue& out, int depth) {
        if (depth > 64) return false;
        skipWs();
        if (pos_ >= src_.size()) return false;
        char c = src_[pos_];
        if (c == '{') {
            ++pos_;
            JsonObject obj;
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                out.v = std::move(obj);
                return true;
            }
            while (pos_ < src_.size()) {
                skipWs();
                std::string key;
                if (!parseString(key)) return false;
                skipWs();
                if (pos_ >= src_.size() || src_[pos_] != ':') return false;
                ++pos_;
                JsonValue val;
                if (!parseValue(val, depth + 1)) return false;
                obj.insert_or_assign(std::move(key), std::move(val));
                skipWs();
                if (pos_ < src_.size() && src_[pos_] == ',') {
                    ++pos_;
                    continue;
                }
                if (pos_ < src_.size() && src_[pos_] == '}') {
                    ++pos_;
                    out.v = std::move(obj);
                    return true;
                }
                return false;
            }
            return false;
        }
        if (c == '[') {
            ++pos_;
            JsonArray arr;
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                out.v = std::move(arr);
                return true;
            }
            while (pos_ < src_.size()) {
                JsonValue val;
                if (!parseValue(val, depth + 1)) return false;
                arr.push_back(std::move(val));
                skipWs();
                if (pos_ < src_.size() && src_[pos_] == ',') {
                    ++pos_;
                    continue;
                }
                if (pos_ < src_.size() && src_[pos_] == ']') {
                    ++pos_;
                    out.v = std::move(arr);
                    return true;
                }
                return false;
            }
            return false;
        }
        if (c == '"') {
            std::string s;
            if (!parseString(s)) return false;
            out.v = std::move(s);
            return true;
        }
        if (src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out.v = true;
            return true;
        }
        if (src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out.v = false;
            return true;
        }
        if (src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            out.v = nullptr;
            return true;
        }
        return parseNumber(out);
    }

    std::string_view src_;
    std::size_t pos_ = 0;
};

void appendJsonEscaped(std::string& out, std::string_view s) {
    static constexpr char kHex[] = "0123456789abcdef";
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                out += "\\u00";
                out.push_back(kHex[(c >> 4) & 0x0f]);
                out.push_back(kHex[c & 0x0f]);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
}

// --- Utilitaires d'encodage ---

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool base64UrlDecode(std::string_view in, std::vector<std::uint8_t>& out) {
    out.clear();
    if (in.empty()) return true;
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-') return 62;
        if (c == '_') return 63;
        return -1;
    };
    if (in.size() % 4 == 1) return false;
    std::uint32_t buf = 0;
    int bits = 0;
    for (char c : in) {
        int v = val(c);
        if (v < 0) return false;
        buf = (buf << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((buf >> bits) & 0xffu));
        }
    }
    return true;
}

std::string shortKeyIdFromFp(const Digest256& fp) {
    std::string syms;
    syms.reserve(12);
    std::uint32_t buf = 0;
    int bits = 0;
    std::size_t idx = 0;
    for (int i = 0; i < 12; ++i) {
        while (bits < 5) {
            buf = (buf << 8) | fp[idx++];
            bits += 8;
        }
        bits -= 5;
        syms.push_back(kCrockford[(buf >> bits) & 0x1fu]);
    }
    return "ESQ-" + syms.substr(0, 4) + "-" + syms.substr(4, 4) + "-" + syms.substr(8, 4);
}

std::string normalizeShortKeyId(std::string_view raw) {
    std::string cleaned;
    for (char ch : raw) {
        char u = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (u == '-' || u == ' ' || u == '\t') continue;
        if (u == 'I' || u == 'L') u = '1';
        else if (u == 'O') u = '0';
        cleaned.push_back(u);
    }
    if (cleaned.rfind("ESQ", 0) == 0) cleaned = cleaned.substr(3);
    if (cleaned.size() != 12) return {};
    for (char c : cleaned) {
        if (std::strchr(kCrockford, c) == nullptr) return {};
    }
    return "ESQ-" + cleaned.substr(0, 4) + "-" + cleaned.substr(4, 4) + "-" + cleaned.substr(8, 4);
}

bool percentDecode(std::string_view s, std::string& out) {
    out.clear();
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%') {
            if (i + 2 >= s.size()) return false;
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi < 0 || lo < 0) return false;
            out.push_back(static_cast<char>((hi << 4) | lo));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return true;
}

struct QrParsed {
    bool valid = false;
    std::string shortId;
    Digest256 fp{};
    std::string artistName;
};

QrParsed parseQrKeyPayload(std::string_view raw) {
    QrParsed out;
    if (raw.rfind("ESQKEY1|", 0) != 0) return out;
    std::string_view rest = raw.substr(8);
    std::string idRaw, fpRaw, nameRaw;
    bool hasId = false, hasFp = false, hasName = false;
    while (!rest.empty()) {
        std::size_t bar = rest.find('|');
        std::string_view part = (bar == std::string_view::npos) ? rest : rest.substr(0, bar);
        rest = (bar == std::string_view::npos) ? std::string_view{} : rest.substr(bar + 1);
        std::size_t eq = part.find('=');
        if (eq == std::string_view::npos || eq == 0) return out;
        std::string_view k = part.substr(0, eq);
        std::string_view v = part.substr(eq + 1);
        if (k == "id") { idRaw = std::string(v); hasId = true; }
        else if (k == "fp") { fpRaw = std::string(v); hasFp = true; }
        else if (k == "name") { nameRaw = std::string(v); hasName = true; }
        else return out;
    }
    if (!hasFp || !Sha256::fromHex(fpRaw, out.fp)) return out;
    out.shortId = shortKeyIdFromFp(out.fp);
    if (hasId && normalizeShortKeyId(idRaw) != out.shortId) return out;
    if (hasName && !percentDecode(nameRaw, out.artistName)) return out;
    out.valid = true;
    return out;
}

bool readFileBytes(const std::string& path, std::vector<std::uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    auto sz = f.tellg();
    if (sz < 0 || static_cast<std::size_t>(sz) > kMaxFileBytes) return false;
    out.resize(static_cast<std::size_t>(sz));
    f.seekg(0, std::ios::beg);
    return f.read(reinterpret_cast<char*>(out.data()), sz).good() || sz == 0;
}

bool isSafeZipPath(std::string_view name) {
    if (name.empty() || name[0] == '/' || name[0] == '\\' || name.find('\\') != std::string_view::npos ||
        name.find('\0') != std::string_view::npos) {
        return false;
    }
    if (name.size() >= 2 && name[1] == ':') return false;
    std::size_t pos = 0;
    while (pos <= name.size()) {
        std::size_t slash = name.find('/', pos);
        std::string_view seg = (slash == std::string_view::npos) ? name.substr(pos) : name.substr(pos, slash - pos);
        if (seg == "." || seg == "..") return false;
        if (slash == std::string_view::npos) break;
        pos = slash + 1;
    }
    return true;
}

// --- Vérification OpenSSL ECDSA P-256 (ES256 raw R||S 64 octets) ---

bool verifyEs256(const std::vector<std::uint8_t>& spki,
                 const std::vector<std::uint8_t>& sigRaw64,
                 const std::uint8_t* msg, std::size_t msgLen) {
    if (spki.empty() || sigRaw64.size() != 64) return false;
    const unsigned char* p = spki.data();
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        d2i_PUBKEY(nullptr, &p, static_cast<long>(spki.size())), EVP_PKEY_free);
    if (!pkey || p != spki.data() + spki.size()) return false;
    if (EVP_PKEY_base_id(pkey.get()) != EVP_PKEY_EC) return false;

    std::unique_ptr<ECDSA_SIG, decltype(&ECDSA_SIG_free)> ecSig(ECDSA_SIG_new(), ECDSA_SIG_free);
    if (!ecSig) return false;
    BIGNUM* r = BN_bin2bn(sigRaw64.data(), 32, nullptr);
    BIGNUM* s = BN_bin2bn(sigRaw64.data() + 32, 32, nullptr);
    if (!r || !s || ECDSA_SIG_set0(ecSig.get(), r, s) != 1) {
        BN_free(r);
        BN_free(s);
        return false;
    }
    unsigned char* derPtr = nullptr;
    int derLen = i2d_ECDSA_SIG(ecSig.get(), &derPtr);
    if (derLen <= 0 || !derPtr) return false;
    std::unique_ptr<unsigned char, void (*)(void*)> derGuard(derPtr, [](void* ptr) { OPENSSL_free(ptr); });

    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> mdCtx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!mdCtx) return false;
    if (EVP_DigestVerifyInit(mdCtx.get(), nullptr, EVP_sha256(), nullptr, pkey.get()) != 1) return false;
    return EVP_DigestVerify(mdCtx.get(), derPtr, static_cast<std::size_t>(derLen), msg, msgLen) == 1;
}

bool verifyWithDomain(const std::vector<std::uint8_t>& spki,
                      const std::vector<std::uint8_t>& sigRaw64,
                      const char* domainWithNul, std::size_t domainLen,
                      const std::uint8_t* payload, std::size_t payloadLen) {
    std::vector<std::uint8_t> msg;
    msg.reserve(domainLen + payloadLen);
    msg.insert(msg.end(), domainWithNul, domainWithNul + domainLen);
    msg.insert(msg.end(), payload, payload + payloadLen);
    return verifyEs256(spki, sigRaw64, msg.data(), msg.size());
}

struct ScopedTempDir {
    fs::path path;
    ~ScopedTempDir() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    }
};

fs::path createUniqueTempDir() {
    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec);
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int attempt = 0; attempt < 64; ++attempt) {
        const fs::path candidate = base / ("esq_cli_" + std::to_string(now) + "_" + std::to_string(attempt));
        if (fs::create_directory(candidate, ec) && !ec) {
            return candidate;
        }
    }
    return {};
}

void printUsage() {
    std::cout << "Usage: esquisse-verify <file> [--proof <file>] [--key <esqkey.json>]\n"
              << "                       [--expected <ESQ-...|sha256|ESQKEY1|...>] [--receipt <tsr|ots>]\n"
              << "                       [--replay] [--json]\n"
              << "\nExit codes:\n"
              << "  0  Verified (exact / full replay)\n"
              << "  2  Valid signature but unconfirmed key or perceptual copy\n"
              << "  1  Invalid, tampered, revoked, or error\n";
}

} // namespace

int main(int argc, char** argv) {
    std::string mainPath;
    std::string proofPath;
    std::string keyPath;
    std::string expected;
    std::string receiptPath;
    bool forceReplay = false;
    bool jsonOut = false;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            printUsage();
            return 0;
        } else if (arg == "--proof" && i + 1 < argc) {
            proofPath = argv[++i];
        } else if (arg == "--key" && i + 1 < argc) {
            keyPath = argv[++i];
        } else if (arg == "--expected" && i + 1 < argc) {
            expected = argv[++i];
        } else if (arg == "--receipt" && i + 1 < argc) {
            receiptPath = argv[++i];
        } else if (arg == "--replay") {
            forceReplay = true;
        } else if (arg == "--json") {
            jsonOut = true;
        } else if (!arg.empty() && arg[0] != '-' && mainPath.empty()) {
            mainPath = std::string(arg);
        } else {
            std::cerr << "Argument inconnu ou incomplet : " << arg << "\n";
            return 1;
        }
    }

    if (mainPath.empty()) {
        printUsage();
        return 1;
    }

    std::vector<std::uint8_t> mainBytes;
    if (!readFileBytes(mainPath, mainBytes)) {
        std::cerr << "Impossible de lire : " << mainPath << "\n";
        return 1;
    }

    std::string format = "binary";
    bool hasPng = false;
    bool hasOra = false;
    bool hasZipProof = false;
    esquisse::formats::PngProvenanceInspection pngInfo;
    esquisse::formats::OraProvenanceInspection oraInfo;
    std::string envelopeJson;
    bool hasJournal = false;
    ScopedTempDir extractDir;
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> zipReceipts;

    const bool isPng = mainBytes.size() >= 8 &&
                       mainBytes[0] == 0x89 && mainBytes[1] == 0x50 &&
                       mainBytes[2] == 0x4e && mainBytes[3] == 0x47;
    const bool isZip = mainBytes.size() >= 22 && mainBytes[0] == 0x50 && mainBytes[1] == 0x4b;

    if (isPng) {
        format = "png";
        pngInfo = esquisse::formats::inspectPngProvenance(mainBytes.data(), mainBytes.size());
        if (!pngInfo.status.ok) {
            std::cerr << "PNG invalide : " << pngInfo.status.message << "\n";
            return 1;
        }
        hasPng = true;
        if (pngInfo.hasEsQp) envelopeJson = pngInfo.esQpJson;
    } else if (isZip) {
        esquisse::formats::MemoryByteSource src(mainBytes);
        esquisse::formats::ZipReader zr;
        if (!zr.open(src).ok) {
            std::cerr << "Archive ZIP invalide\n";
            return 1;
        }
        for (const auto& entry : zr.entries()) {
            if (!isSafeZipPath(entry.name)) {
                std::cerr << "Chemin ZIP non sûr : " << entry.name << "\n";
                return 1;
            }
        }
        if (zr.findEntry("proof_envelope.json") >= 0) {
            format = "esqproof";
            hasZipProof = true;
            std::vector<std::uint8_t> buf;
            if (!zr.readEntryToMemory(static_cast<std::size_t>(zr.findEntry("proof_envelope.json")), buf, kMaxZipEntryBytes).ok) {
                std::cerr << "Lecture proof_envelope.json échouée\n";
                return 1;
            }
            envelopeJson.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
            for (std::size_t i = 0; i < zr.entries().size(); ++i) {
                const auto& e = zr.entries()[i];
                if (!isSafeZipPath(e.name) || e.name.back() == '/') continue;
                if (e.name.rfind("timestamps/", 0) == 0 &&
                    e.name.size() >= 4 &&
                    (e.name.substr(e.name.size() - 4) == ".tsr" || e.name.substr(e.name.size() - 4) == ".ots")) {
                    std::vector<std::uint8_t> data;
                    if (zr.readEntryToMemory(i, data, kMaxZipEntryBytes).ok) {
                        zipReceipts.emplace_back(e.name, std::move(data));
                    }
                }
            }
            if (zr.findEntry("journal.bin") >= 0) {
                hasJournal = true;
                std::error_code ec;
                extractDir.path = createUniqueTempDir();
                if (extractDir.path.empty()) {
                    std::cerr << "Création du dossier temporaire échouée\n";
                    return 1;
                }
                for (std::size_t i = 0; i < zr.entries().size(); ++i) {
                    const auto& e = zr.entries()[i];
                    if (!isSafeZipPath(e.name) || e.name.back() == '/') continue;
                    if (e.name == "journal.bin" ||
                        e.name.rfind("assets/", 0) == 0 ||
                        e.name.rfind("imports/", 0) == 0 ||
                        e.name.rfind("fonts/", 0) == 0 ||
                        e.name.rfind("tips/", 0) == 0) {
                        std::vector<std::uint8_t> data;
                        if (!zr.readEntryToMemory(i, data, kMaxZipEntryBytes).ok) continue;
                        fs::path dst = extractDir.path / e.name;
                        fs::create_directories(dst.parent_path(), ec);
                        std::ofstream out(dst, std::ios::binary);
                        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                    }
                }
            }
        } else if (zr.findEntry("mergedimage.png") >= 0) {
            format = "ora";
            oraInfo = esquisse::formats::inspectOraProvenance(mainPath);
            if (!oraInfo.status.ok) {
                std::cerr << "Archive ORA invalide : " << oraInfo.status.message << "\n";
                return 1;
            }
            hasOra = true;
            if (oraInfo.hasProof) envelopeJson = oraInfo.proofJson;
        } else {
            std::cerr << "Archive ZIP non reconnue\n";
            return 1;
        }
    } else if (!mainBytes.empty() && mainBytes[0] == '{') {
        format = "esqproof.json";
        envelopeJson.assign(reinterpret_cast<const char*>(mainBytes.data()), mainBytes.size());
    }

    if (!proofPath.empty()) {
        std::vector<std::uint8_t> compBytes;
        if (!readFileBytes(proofPath, compBytes)) {
            std::cerr << "Impossible de lire la preuve séparée : " << proofPath << "\n";
            return 1;
        }
        if (compBytes.size() >= 22 && compBytes[0] == 0x50 && compBytes[1] == 0x4b) {
            esquisse::formats::MemoryByteSource src(compBytes);
            esquisse::formats::ZipReader zr;
            if (!zr.open(src).ok || zr.findEntry("proof_envelope.json") < 0) {
                std::cerr << "Paquet --proof invalide\n";
                return 1;
            }
            std::vector<std::uint8_t> buf;
            if (!zr.readEntryToMemory(static_cast<std::size_t>(zr.findEntry("proof_envelope.json")), buf, kMaxZipEntryBytes).ok) {
                std::cerr << "Lecture proof_envelope.json échouée (--proof)\n";
                return 1;
            }
            envelopeJson.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
            for (std::size_t i = 0; i < zr.entries().size(); ++i) {
                const auto& e = zr.entries()[i];
                if (!isSafeZipPath(e.name) || e.name.back() == '/') continue;
                if (e.name.rfind("timestamps/", 0) == 0 &&
                    e.name.size() >= 4 &&
                    (e.name.substr(e.name.size() - 4) == ".tsr" || e.name.substr(e.name.size() - 4) == ".ots")) {
                    std::vector<std::uint8_t> data;
                    if (zr.readEntryToMemory(i, data, kMaxZipEntryBytes).ok) {
                        zipReceipts.emplace_back(e.name, std::move(data));
                    }
                }
            }
            if (zr.findEntry("journal.bin") >= 0 && !hasJournal) {
                hasJournal = true;
                std::error_code ec;
                extractDir.path = createUniqueTempDir();
                if (extractDir.path.empty()) {
                    std::cerr << "Création du dossier temporaire échouée\n";
                    return 1;
                }
                for (std::size_t i = 0; i < zr.entries().size(); ++i) {
                    const auto& e = zr.entries()[i];
                    if (!isSafeZipPath(e.name) || e.name.back() == '/') continue;
                    if (e.name == "journal.bin" || e.name.rfind("assets/", 0) == 0 || e.name.rfind("imports/", 0) == 0 ||
                        e.name.rfind("fonts/", 0) == 0 || e.name.rfind("tips/", 0) == 0) {
                        std::vector<std::uint8_t> data;
                        if (zr.readEntryToMemory(i, data, kMaxZipEntryBytes).ok) {
                            fs::path dst = extractDir.path / e.name;
                            fs::create_directories(dst.parent_path(), ec);
                            std::ofstream out(dst, std::ios::binary);
                            out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                        }
                    }
                }
            }
        } else {
            envelopeJson.assign(reinterpret_cast<const char*>(compBytes.data()), compBytes.size());
        }
    }

    auto emit = [&](const std::string& status, const std::string& reason, const std::string& artistName,
                    const std::string& shortId, const std::string& masterShortId,
                    const std::string& replayVerdict, int exitCode) -> int {
        if (jsonOut) {
            std::string j = "{\"status\":";
            appendJsonEscaped(j, status);
            j += ",\"format\":";
            appendJsonEscaped(j, format);
            if (!reason.empty()) { j += ",\"reason\":"; appendJsonEscaped(j, reason); }
            if (!shortId.empty()) { j += ",\"short_id\":"; appendJsonEscaped(j, shortId); }
            if (!masterShortId.empty()) { j += ",\"master_short_id\":"; appendJsonEscaped(j, masterShortId); }
            if (!artistName.empty()) { j += ",\"artist_name\":"; appendJsonEscaped(j, artistName); }
            if (!replayVerdict.empty()) { j += ",\"replay_verdict\":"; appendJsonEscaped(j, replayVerdict); }
            j.push_back('}');
            std::cout << j << "\n";
        } else {
            std::cout << status;
            if (!reason.empty()) std::cout << " (" << reason << ")";
            std::cout << "\n";
            if (!shortId.empty()) std::cout << "  device_short_id: " << shortId << "\n";
            if (!masterShortId.empty()) std::cout << "  master_short_id: " << masterShortId << "\n";
            if (!artistName.empty()) std::cout << "  artist_name: " << artistName << "\n";
            if (!replayVerdict.empty()) std::cout << "  replay_verdict: " << replayVerdict << "\n";
        }
        return exitCode;
    };

    if (envelopeJson.empty()) {
        return emit("NO_PROOF_FOUND", "aucune preuve détectée", "", "", "", "", 1);
    }

    JsonValue env;
    if (!JsonParser(envelopeJson).parse(env) || !env.isObject()) {
        return emit("INVALID_FORMAT", "enveloppe JSON invalide", "", "", "", "", 1);
    }

    std::vector<std::uint8_t> manifestBytes, sigRaw64, spkiBytes;
    const JsonValue* sigObj = env.get("signature");
    if (!sigObj || !sigObj->isObject() ||
        !base64UrlDecode(env.getString("manifest_utf8_b64"), manifestBytes) || manifestBytes.empty() ||
        !base64UrlDecode(sigObj->getString("sig_b64"), sigRaw64) || sigRaw64.size() != 64 ||
        !base64UrlDecode(sigObj->getString("public_key_spki_b64"), spkiBytes) || spkiBytes.empty()) {
        return emit("INVALID_FORMAT", "champs signature manquants", "", "", "", "", 1);
    }

    const Digest256 manifestHash = Sha256::hash(manifestBytes.data(), manifestBytes.size());
    const std::string envManifestHash = toLower(env.getString("manifest_sha256"));
    if (!envManifestHash.empty() && envManifestHash != Sha256::toHex(manifestHash)) {
        return emit("INVALID_SIGNATURE", "manifest_sha256 mismatch", "", "", "", "", 1);
    }

    const Digest256 spkiHash = Sha256::hash(spkiBytes.data(), spkiBytes.size());
    const std::string spkiHex = Sha256::toHex(spkiHash);
    const std::string envFp = toLower(sigObj->getString("key_fingerprint_sha256"));
    if (!envFp.empty() && envFp != spkiHex) {
        return emit("INVALID_SIGNATURE", "key_fingerprint_sha256 mismatch", "", "", "", "", 1);
    }

    std::vector<std::uint8_t> proofDigestInput;
    proofDigestInput.reserve(manifestBytes.size() + sigRaw64.size());
    proofDigestInput.insert(proofDigestInput.end(), manifestBytes.begin(), manifestBytes.end());
    proofDigestInput.insert(proofDigestInput.end(), sigRaw64.begin(), sigRaw64.end());
    const Digest256 proofDigest = Sha256::hash(proofDigestInput.data(), proofDigestInput.size());
    const std::string envProofDigest = toLower(env.getString("proof_digest_sha256"));
    if (!envProofDigest.empty() && envProofDigest != Sha256::toHex(proofDigest)) {
        return emit("INVALID_SIGNATURE", "proof_digest_sha256 mismatch", "", "", "", "", 1);
    }

    if (sigObj->getString("alg") != "ES256" ||
        !verifyWithDomain(spkiBytes, sigRaw64, kDomainSig, sizeof(kDomainSig),
                          manifestBytes.data(), manifestBytes.size())) {
        return emit("INVALID_SIGNATURE", "signature ECDSA P-256 invalide", "", "", "", "", 1);
    }

    const std::string shortId = shortKeyIdFromFp(spkiHash);
    std::string masterShortId;
    std::string masterHex;
    bool hasMaster = false;

    const JsonValue* artistId = sigObj->get("artist_identity");
    if (artistId && artistId->isObject()) {
        std::vector<std::uint8_t> masterSpki, certPayload, certSig;
        const JsonValue* cert = artistId->get("device_seal_cert");
        if (!cert || !cert->isObject() ||
            !base64UrlDecode(artistId->getString("master_public_key_spki_b64"), masterSpki) || masterSpki.empty() ||
            !base64UrlDecode(cert->getString("payload_utf8_b64"), certPayload) || certPayload.empty() ||
            !base64UrlDecode(cert->getString("sig_b64"), certSig) || certSig.size() != 64) {
            return emit("INVALID_SIGNATURE", "certificat artist_identity incomplet", "", shortId, "", "", 1);
        }
        const Digest256 masterFp = Sha256::hash(masterSpki.data(), masterSpki.size());
        masterHex = Sha256::toHex(masterFp);
        const std::string declaredMasterFp = toLower(artistId->getString("master_fingerprint_sha256"));
        if (!declaredMasterFp.empty() && declaredMasterFp != masterHex) {
            return emit("INVALID_SIGNATURE", "master_fingerprint_sha256 mismatch", "", shortId, "", "", 1);
        }
        if (!verifyWithDomain(masterSpki, certSig, kDomainDeviceCert, sizeof(kDomainDeviceCert),
                              certPayload.data(), certPayload.size())) {
            return emit("INVALID_SIGNATURE", "device_seal_cert signature invalide", "", shortId, "", "", 1);
        }
        JsonValue certJson;
        if (!JsonParser(std::string_view(reinterpret_cast<const char*>(certPayload.data()), certPayload.size())).parse(certJson) ||
            !certJson.isObject() ||
            toLower(certJson.getString("device_fingerprint_sha256")) != spkiHex ||
            toLower(certJson.getString("master_fingerprint_sha256")) != masterHex) {
            return emit("INVALID_SIGNATURE", "device_seal_cert empreintes incohérentes", "", shortId, "", "", 1);
        }
        masterShortId = shortKeyIdFromFp(masterFp);
        hasMaster = true;
    }

    JsonValue manifest;
    if (!JsonParser(std::string_view(reinterpret_cast<const char*>(manifestBytes.data()), manifestBytes.size())).parse(manifest) ||
        !manifest.isObject()) {
        return emit("INVALID_FORMAT", "manifeste JSON invalide", "", shortId, masterShortId, "", 1);
    }

    const JsonValue* art = manifest.get("artifact");
    const JsonValue* ren = manifest.get("render");
    const JsonValue* ph = ren ? ren->get("perceptual_hashes") : nullptr;
    const JsonValue* jrObj = manifest.get("journal");
    const JsonValue* statsObj = manifest.get("session_stats");

    bool exactFailed = false;
    bool perceptualMatch = false;

    if (hasPng) {
        const std::string expArt = art ? toLower(art->getString("artifact_sha256")) : "";
        const std::string expPx = ren ? toLower(ren->getString("canonical_pixels_sha256")) : "";
        if (expArt.empty() && expPx.empty()) exactFailed = true;
        if (!expArt.empty() && Sha256::toHex(pngInfo.artifactSha256) != expArt) exactFailed = true;
        if (!expPx.empty() && Sha256::toHex(pngInfo.canonicalPixelsSha256) != expPx) exactFailed = true;
        std::uint64_t expPh = 0, expDh = 0;
        if (ph && esquisse::formats::parseHex64(ph->getString("phash_64"), expPh) &&
            esquisse::formats::parseHex64(ph->getString("dhash_64"), expDh)) {
            perceptualMatch =
                esquisse::formats::hammingDistance64(pngInfo.phash64, expPh) <= esquisse::formats::kDefaultPhashMaxDist &&
                esquisse::formats::hammingDistance64(pngInfo.dhash64, expDh) <= esquisse::formats::kDefaultDhashMaxDist;
        }
    } else if (hasOra) {
        const std::string expOra = art ? toLower(art->getString("ora_entries_sha256")) : "";
        const std::string expPx = ren ? toLower(ren->getString("canonical_pixels_sha256")) : "";
        if (expOra.empty() && expPx.empty()) exactFailed = true;
        if (!expOra.empty() && Sha256::toHex(oraInfo.oraEntriesSha256) != expOra) exactFailed = true;
        if (!expPx.empty() && Sha256::toHex(oraInfo.canonicalPixelsSha256) != expPx) exactFailed = true;
    } else if (!proofPath.empty() || (!hasZipProof && format != "esqproof.json")) {
        const std::string expArt = art ? toLower(art->getString("artifact_sha256")) : "";
        const std::string actualArt = Sha256::toHex(Sha256::hash(mainBytes.data(), mainBytes.size()));
        if (expArt.empty() || actualArt != expArt) exactFailed = true;
    }

    // Confiance (expected / QR ESQKEY1|... / fiche .esqkey.json)
    std::string trustStatus = "none";
    std::string artistName;
    bool revoked = false;
    bool mismatchExpected = false;

    if (!expected.empty()) {
        QrParsed qr = parseQrKeyPayload(expected);
        if (qr.valid) {
            const std::string qrHex = Sha256::toHex(qr.fp);
            const bool ok = (qrHex == spkiHex) || (hasMaster && qrHex == masterHex);
            if (ok) {
                trustStatus = "match";
                artistName = qr.artistName;
            } else {
                mismatchExpected = true;
            }
        } else {
            const std::string normShort = normalizeShortKeyId(expected);
            if (!normShort.empty()) {
                if (normShort == shortId || (hasMaster && normShort == masterShortId)) {
                    trustStatus = "match";
                } else {
                    mismatchExpected = true;
                }
            } else {
                std::string hexClean;
                for (char c : expected) if (!std::isspace(static_cast<unsigned char>(c))) hexClean.push_back(c);
                Digest256 expFp{};
                if (Sha256::fromHex(hexClean, expFp) &&
                    (Sha256::toHex(expFp) == spkiHex || (hasMaster && Sha256::toHex(expFp) == masterHex))) {
                    trustStatus = "match";
                } else {
                    mismatchExpected = true;
                }
            }
        }
    }

    if (!keyPath.empty()) {
        std::vector<std::uint8_t> kBytes;
        if (!readFileBytes(keyPath, kBytes)) {
            return emit("INVALID_FORMAT", "impossible de lire --key", artistName, shortId, masterShortId, "", 1);
        }
        JsonValue keyDoc;
        if (JsonParser(std::string_view(reinterpret_cast<const char*>(kBytes.data()), kBytes.size())).parse(keyDoc)) {
            JsonArray cards;
            if (keyDoc.isArray()) cards = keyDoc.asArray();
            else if (keyDoc.get("keys") && keyDoc.get("keys")->isArray()) cards = keyDoc.get("keys")->asArray();
            else if (keyDoc.isObject()) cards.push_back(keyDoc);

            for (const auto& card : cards) {
                if (!card.isObject()) continue;
                std::vector<std::uint8_t> cSpki;
                if (!base64UrlDecode(card.getString("public_key_spki_b64"), cSpki) || cSpki.empty()) continue;
                const std::string cHex = Sha256::toHex(Sha256::hash(cSpki.data(), cSpki.size()));

                if (hasMaster && cHex == masterHex && card.get("revoked_devices") && card.get("revoked_devices")->isArray()) {
                    for (const auto& rd : card.get("revoked_devices")->asArray()) {
                        std::vector<std::uint8_t> rPayload, rSig;
                        if (!rd.isObject() ||
                            !base64UrlDecode(rd.getString("payload_utf8_b64"), rPayload) ||
                            !base64UrlDecode(rd.getString("sig_b64"), rSig)) continue;
                        if (verifyWithDomain(cSpki, rSig, kDomainRevoke, sizeof(kDomainRevoke),
                                             rPayload.data(), rPayload.size())) {
                            std::string pStr(reinterpret_cast<const char*>(rPayload.data()), rPayload.size());
                            JsonValue pJson;
                            bool matchesDevice = false;
                            if (JsonParser(pStr).parse(pJson) && pJson.isObject()) {
                                const std::string target = toLower(pJson.getString(
                                    "revoked_device_fingerprint_sha256",
                                    pJson.getString("device_fingerprint_sha256")));
                                matchesDevice = (target == spkiHex);
                            } else {
                                matchesDevice = toLower(pStr).rfind("revoke:" + spkiHex, 0) == 0;
                            }
                            if (matchesDevice) {
                                revoked = true;
                                artistName = card.getString("artist_name", artistName);
                            }
                        }
                    }
                }
                bool cardRevoked = card.getBool("revoked", false);
                const JsonValue* revObj = card.get("revocation");
                if (revObj && revObj->isObject()) {
                    std::vector<std::uint8_t> rPayload, rSig;
                    if (base64UrlDecode(revObj->getString("payload_utf8_b64"), rPayload) &&
                        base64UrlDecode(revObj->getString("sig_b64"), rSig) &&
                        verifyWithDomain(cSpki, rSig, kDomainRevoke, sizeof(kDomainRevoke),
                                         rPayload.data(), rPayload.size())) {
                        cardRevoked = true;
                    }
                }
                if (cHex == spkiHex || (hasMaster && cHex == masterHex)) {
                    const std::string n = card.getString("artist_name");
                    if (!n.empty()) artistName = n;
                    if (cardRevoked) revoked = true;
                    if (trustStatus == "none") trustStatus = "card_ok";
                }
                const JsonValue* rotObj = card.get("rotation");
                if (!cardRevoked && rotObj && rotObj->isObject()) {
                    std::vector<std::uint8_t> newSpki, rotPayload, rotSig;
                    if (base64UrlDecode(rotObj->getString("new_public_key_spki_b64"), newSpki) &&
                        base64UrlDecode(rotObj->getString("payload_utf8_b64"), rotPayload) &&
                        base64UrlDecode(rotObj->getString("sig_b64"), rotSig) &&
                        verifyWithDomain(cSpki, rotSig, kDomainRotate, sizeof(kDomainRotate),
                                         rotPayload.data(), rotPayload.size())) {
                        const std::string nHex = Sha256::toHex(Sha256::hash(newSpki.data(), newSpki.size()));
                        std::string rpStr(reinterpret_cast<const char*>(rotPayload.data()), rotPayload.size());
                        bool bindsNewKey = false;
                        JsonValue rpJson;
                        if (JsonParser(rpStr).parse(rpJson) && rpJson.isObject()) {
                            const std::string dNew = toLower(rpJson.getString(
                                "new_fingerprint_sha256",
                                rpJson.getString("new_key_fingerprint_sha256")));
                            const std::string dOld = toLower(rpJson.getString("old_fingerprint_sha256"));
                            bindsNewKey = (dNew == nHex) && (dOld.empty() || dOld == cHex);
                        } else {
                            const std::string low = toLower(rpStr);
                            if (low.rfind("rotate:", 0) == 0) {
                                const std::size_t p1 = low.find(':', 7);
                                const std::string f1 = low.substr(7, p1 == std::string::npos ? std::string::npos : p1 - 7);
                                std::string f2;
                                if (p1 != std::string::npos) {
                                    const std::size_t p2 = low.find(':', p1 + 1);
                                    f2 = low.substr(p1 + 1, p2 == std::string::npos ? std::string::npos : p2 - (p1 + 1));
                                }
                                bindsNewKey = (f1 == cHex && f2 == nHex) || (f1 == nHex);
                            }
                        }
                        if (bindsNewKey && (nHex == spkiHex || (hasMaster && nHex == masterHex)) && trustStatus == "none") {
                            trustStatus = "card_rotated";
                        }
                    }
                }
            }
        }
    }

    // Reçus externes (.tsr / .ots)
    if (!receiptPath.empty()) {
        std::vector<std::uint8_t> rBytes;
        if (!readFileBytes(receiptPath, rBytes)) {
            return emit("INVALID_RECEIPT", "impossible de lire --receipt", artistName, shortId, masterShortId, "", 1);
        }
        es_provenance_receipt_info rInfo{};
        rInfo.struct_size = sizeof(rInfo);
        if (es_provenance_inspect_receipt(rBytes.data(), rBytes.size(), proofDigest.data(), &rInfo) != ES_OK) {
            return emit("INVALID_RECEIPT", "reçu invalide ou empreinte différente", artistName, shortId, masterShortId, "", 1);
        }
    }
    for (const auto& zr : zipReceipts) {
        es_provenance_receipt_info rInfo{};
        rInfo.struct_size = sizeof(rInfo);
        if (es_provenance_inspect_receipt(zr.second.data(), zr.second.size(), proofDigest.data(), &rInfo) != ES_OK) {
            return emit("INVALID_RECEIPT", "reçu embarqué invalide : " + zr.first, artistName, shortId, masterShortId, "", 1);
        }
    }

    // Niveau 2 : rejeu déterministe CPU si journal.bin présent
    std::string replayVerdict;
    if (hasJournal && (forceReplay || hasZipProof || !proofPath.empty())) {
        es_provenance_replay_params rp{};
        rp.struct_size = sizeof(rp);
        const std::string jPath = (extractDir.path / "journal.bin").string();
        const std::string aDir = extractDir.path.string();
        rp.journal_path = jPath.c_str();
        rp.assets_dir = aDir.c_str();
        rp.with_paper = ren ? (ren->getBool("with_paper", true) ? 1 : 0) : 1;
        rp.paper_tint_argb = 0xFFF7F4EEu;
        rp.paper_grain = 0.03f;
        if (ren) {
            std::string tint = ren->getString("paper_tint_argb");
            if (!tint.empty() && tint[0] == '#') {
                tint.erase(0, 1);
            }
            if (tint.size() == 8 && std::all_of(tint.begin(), tint.end(),
                                                [](unsigned char c) { return std::isxdigit(c) != 0; })) {
                rp.paper_tint_argb = static_cast<std::uint32_t>(std::strtoul(tint.c_str(), nullptr, 16));
            }
            if (ren->get("paper_grain_milli") != nullptr) {
                rp.paper_grain = static_cast<float>(ren->getUint("paper_grain_milli", 0)) / 1000.0f;
            }
            Digest256 expPx{};
            if (Sha256::fromHex(ren->getString("canonical_pixels_sha256"), expPx)) {
                rp.has_expected_pixels_sha256 = 1;
                std::memcpy(rp.expected_pixels_sha256, expPx.data(), 32u);
            }
        }
        if (jrObj) {
            Digest256 expHead{};
            if (Sha256::fromHex(jrObj->getString("chain_head_sha256"), expHead)) {
                rp.has_expected_chain_head = 1;
                std::memcpy(rp.expected_chain_head_sha256, expHead.data(), 32u);
            }
        }
        if (jrObj && statsObj &&
            jrObj->get("last_seq") != nullptr &&
            statsObj->get("stroke_count") != nullptr &&
            statsObj->get("total_sample_count") != nullptr) {
            rp.has_expected_counts = 1;
            rp.expected_last_seq = jrObj->getUint("last_seq");
            rp.expected_stroke_count = statsObj->getUint("stroke_count");
            rp.expected_total_sample_count = statsObj->getUint("total_sample_count");
        }
        if (ph) {
            std::uint64_t p = 0, d = 0;
            if (esquisse::formats::parseHex64(ph->getString("phash_64"), p) &&
                esquisse::formats::parseHex64(ph->getString("dhash_64"), d)) {
                rp.has_expected_phash = 1;
                rp.expected_phash_64 = p;
                rp.expected_dhash_64 = d;
            }
        }
        if (hasPng) rp.reference_png_path = mainPath.c_str();

        es_provenance_replay_result rr{};
        rr.struct_size = sizeof(rr);
        if (es_provenance_replay_verify(&rp, &rr) != ES_OK) {
            replayVerdict = "ERROR";
        } else {
            switch (rr.verdict) {
            case ES_REPLAY_VERIFIED_FULL: replayVerdict = "VERIFIED_FULL"; break;
            case ES_REPLAY_VERIFIED_TOLERANCE: replayVerdict = "VERIFIED_REPLAY_ROUNDING_TOLERANCE"; break;
            case ES_REPLAY_ERR_CHAIN_MISMATCH: replayVerdict = "INVALID_CHAIN_MISMATCH"; break;
            case ES_REPLAY_ERR_STATS_MISMATCH: replayVerdict = "INVALID_STATS_MISMATCH"; break;
            case ES_REPLAY_ERR_PIXELS_MISMATCH: replayVerdict = "INVALID_REPLAY_MISMATCH"; break;
            default: replayVerdict = "INVALID_JOURNAL"; break;
            }
        }
        if (replayVerdict != "VERIFIED_FULL" && replayVerdict != "VERIFIED_REPLAY_ROUNDING_TOLERANCE") {
            return emit("TAMPERED_CONTENT", "rejeu Niveau 2 échoué", artistName, shortId, masterShortId, replayVerdict, 1);
        }
    }

    if (revoked) {
        return emit("KEY_REVOKED", "clé révoquée", artistName, shortId, masterShortId, replayVerdict, 1);
    }
    if (mismatchExpected) {
        return emit("TAMPERED_CONTENT", "empreinte attendue différente", artistName, shortId, masterShortId, replayVerdict, 1);
    }
    if (exactFailed) {
        if (perceptualMatch && !hasOra && format != "png") {
            return emit("VERIFIED_PERCEPTUAL_COPY", "correspondance visuelle", artistName, shortId, masterShortId, replayVerdict, 2);
        }
        if (perceptualMatch && !hasOra && !proofPath.empty()) {
            return emit("VERIFIED_PERCEPTUAL_COPY", "correspondance visuelle", artistName, shortId, masterShortId, replayVerdict, 2);
        }
        return emit("TAMPERED_CONTENT", "empreintes altérées", artistName, shortId, masterShortId, replayVerdict, 1);
    }
    if (trustStatus == "none") {
        return emit("VERIFIED_UNTRUSTED_KEY", "signature valide, clé non confirmée", artistName, shortId, masterShortId, replayVerdict, 2);
    }
    return emit("VERIFIED_EXACT", "", artistName, shortId, masterShortId, replayVerdict, 0);
}
