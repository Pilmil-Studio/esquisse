#include "doc/provenance_chain.hpp"

#include "doc/journal.hpp"
#include "doc/posix_io.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <random>
#include <unistd.h>

namespace esquisse {

namespace {

constexpr std::uint8_t kProvenanceBlockVersion = 1;
constexpr std::size_t kStrokeBeginFlagsOffset = 98;   // STROKE_BEGIN v9 : juste après les champs de la version 5
constexpr std::size_t kStrokeSampleBytes = 24;
constexpr std::uint8_t kVectorOpImportSvg = 7;   // VECTOR_OP : version:u8, op:u8 (voir VectorOpRecord)

std::uint64_t satAdd(std::uint64_t a, std::uint64_t b) noexcept {
    return a > std::numeric_limits<std::uint64_t>::max() - b ? std::numeric_limits<std::uint64_t>::max() : a + b;
}

std::uint64_t satMul(std::uint64_t a, std::uint64_t b) noexcept {
    return b != 0 && a > std::numeric_limits<std::uint64_t>::max() / b ? std::numeric_limits<std::uint64_t>::max()
                                                                       : a * b;
}

void bump(std::uint64_t& counter, std::uint64_t by = 1) noexcept {
    counter = satAdd(counter, by);
}

int highestBit(std::uint32_t v) noexcept {
    int e = 0;
    while (v >>= 1u) {
        ++e;
    }
    return e;
}

std::uint64_t meanOf(std::uint64_t sum, std::uint64_t n) noexcept {
    return n == 0 ? 0 : sum / n;
}

std::uint64_t stddevOf(std::uint64_t sum, std::uint64_t sq, std::uint64_t n) noexcept {
    if (n == 0) {
        return 0;
    }
    const std::uint64_t mean = sum / n;
    const std::uint64_t rest = sum % n;
    const std::uint64_t meanSq = sq / n;
    const std::uint64_t sub = satAdd(satMul(mean, mean), satMul(satMul(2, mean), rest) / n);
    return meanSq > sub ? integerSqrt(meanSq - sub) : 0;
}

void appendU16Le(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    detail::appendU8(buf, static_cast<std::uint8_t>(v & 0xFFu));
    detail::appendU8(buf, static_cast<std::uint8_t>(v >> 8));
}

bool readU16Le(detail::ByteCursor& c, std::uint16_t& out) {
    std::uint8_t lo = 0;
    std::uint8_t hi = 0;
    if (!c.readU8(lo) || !c.readU8(hi)) {
        return false;
    }
    out = static_cast<std::uint16_t>(lo | (hi << 8));
    return true;
}

// Compteurs u64 du bloc persisté, dans l'ordre du fichier (partagé par l'écriture et la lecture).
template <typename Stats, typename Fn>
void forEachCounter(Stats& s, Fn&& fn) {
    fn(s.sessionCount);
    fn(s.activeDrawDurationMs);
    fn(s.strokeCount);
    fn(s.cancelledStrokeCount);
    fn(s.totalSampleCount);
    fn(s.undoCount);
    fn(s.redoCount);
    fn(s.fillCount);
    fn(s.transformCount);
    fn(s.adjustCount);
    for (auto& v : s.strokesByInput) {
        fn(v);
    }
    fn(s.samplesWithHardwarePressure);
    fn(s.samplesWithTilt);
    fn(s.inputIntegrity.osVerifiedEventCount);
    fn(s.inputIntegrity.accessibilityGeneratedCount);
    fn(s.inputIntegrity.obscuredWindowCount);
    fn(s.kinematics.pressureSumMilli);
    fn(s.kinematics.pressureSqSum);
    fn(s.kinematics.pressureSampleCount);
    fn(s.kinematics.speedSumPxS);
    fn(s.kinematics.speedSqSum);
    fn(s.kinematics.speedStrokeCount);
    fn(s.disclosures.importRecordCount);
    fn(s.disclosures.selectiveUndoCount);
    fn(s.disclosures.forkLayerCount);
    fn(s.disclosures.textRecordCount);
}

// --- JSON canonique -----------------------------------------------------------------------------

// Longueur de la séquence UTF-8 valide qui commence à s[i], 0 si elle est invalide.
std::size_t utf8SequenceLength(std::string_view s, std::size_t i) noexcept {
    const auto at = [&](std::size_t k) { return static_cast<std::uint8_t>(s[k]); };
    const std::uint8_t c = at(i);
    std::size_t n = 0;
    std::uint32_t cp = 0;
    if (c < 0x80u) {
        return 1;
    }
    if (c >= 0xC2u && c <= 0xDFu) {
        n = 2;
        cp = c & 0x1Fu;
    } else if ((c & 0xF0u) == 0xE0u) {
        n = 3;
        cp = c & 0x0Fu;
    } else if (c >= 0xF0u && c <= 0xF4u) {
        n = 4;
        cp = c & 0x07u;
    } else {
        return 0;
    }
    if (n > s.size() - i) {
        return 0;
    }
    for (std::size_t k = 1; k < n; ++k) {
        if ((at(i + k) & 0xC0u) != 0x80u) {
            return 0;
        }
        cp = (cp << 6) | (at(i + k) & 0x3Fu);
    }
    const bool overlong = (n == 3 && cp < 0x800u) || (n == 4 && cp < 0x10000u);
    return overlong || (cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0x10FFFFu ? 0 : n;
}

// Écrivain JSON compact ; n'expose volontairement aucune écriture de flottant.
class JsonWriter {
public:
    void beginObject() { open('{'); }
    void beginObject(const char* k) { key(k); open('{'); }
    void endObject() { close('}'); }
    void beginArray(const char* k) { key(k); open('['); }
    void endArray() { close(']'); }

    void field(const char* k, std::string_view v) { key(k); string(v); }
    void field(const char* k, std::uint64_t v) { key(k); raw(std::to_string(v)); }
    void fieldSigned(const char* k, std::int64_t v) { key(k); raw(std::to_string(v)); }
    void fieldBool(const char* k, bool v) { key(k); raw(v ? "true" : "false"); }
    void field(const char* k, const Digest256& v) { field(k, std::string_view(Sha256::toHex(v))); }
    void item(std::string_view v) { string(v); }
    void item(std::uint64_t v) { raw(std::to_string(v)); }

    std::string take() { return std::move(out_); }

private:
    void separate() {
        if (needComma_) {
            out_.push_back(',');
        }
    }
    void open(char c) {
        separate();
        out_.push_back(c);
        needComma_ = false;
    }
    void close(char c) {
        out_.push_back(c);
        needComma_ = true;
    }
    void key(const char* k) {
        string(k);
        out_.push_back(':');
        needComma_ = false;
    }
    void raw(std::string_view v) {
        separate();
        out_.append(v);
        needComma_ = true;
    }
    void string(std::string_view v) {
        static constexpr char kHex[] = "0123456789abcdef";
        separate();
        out_.push_back('"');
        for (std::size_t i = 0; i < v.size();) {
            const auto c = static_cast<std::uint8_t>(v[i]);
            if (c == '"' || c == '\\') {
                out_.push_back('\\');
                out_.push_back(static_cast<char>(c));
                ++i;
            } else if (c < 0x20u) {
                out_.append("\\u00");
                out_.push_back(kHex[c >> 4]);
                out_.push_back(kHex[c & 0x0Fu]);
                ++i;
            } else if (const std::size_t n = utf8SequenceLength(v, i); n != 0) {
                out_.append(v.substr(i, n));
                i += n;
            } else {
                out_.append("\xEF\xBF\xBD");
                ++i;
            }
        }
        out_.push_back('"');
        needComma_ = true;
    }

    std::string out_;
    bool needComma_ = false;
};

const char* genesisModeName(GenesisMode mode) noexcept {
    switch (mode) {
    case GenesisMode::Blank: return "blank";
    case GenesisMode::ImportedOra: return "imported_ora";
    case GenesisMode::ImportedPsd: return "imported_psd";
    case GenesisMode::ForkedVariant: return "forked_variant";
    }
    return "blank";
}

std::string hex64(std::uint64_t v) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string s(16, '0');
    for (std::size_t i = 0; i < 16; ++i) {
        s[15 - i] = kHex[(v >> (4u * i)) & 0xFu];
    }
    return s;
}

// --- ASN.1 DER ----------------------------------------------------------------------------------

constexpr std::uint8_t kDerBoolean = 0x01;
constexpr std::uint8_t kDerInteger = 0x02;
constexpr std::uint8_t kDerOctetString = 0x04;
constexpr std::uint8_t kDerNull = 0x05;
constexpr std::uint8_t kDerOid = 0x06;
constexpr std::uint8_t kDerGeneralizedTime = 0x18;
constexpr std::uint8_t kDerSequence = 0x30;
constexpr std::uint8_t kDerSet = 0x31;
constexpr std::uint8_t kDerContext0 = 0xA0;

constexpr std::uint8_t kOidSha256[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01};
constexpr std::uint8_t kOidSignedData[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x07, 0x02};
constexpr std::uint8_t kOidTstInfo[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x09, 0x10, 0x01, 0x04};

struct Span {
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;

    template <std::size_t N>
    bool equals(const std::uint8_t (&other)[N]) const noexcept {
        return size == N && std::memcmp(data, other, N) == 0;
    }
};

// Lecteur borné : chaque élément reste dans le contenu de son parent.
class DerReader {
public:
    explicit DerReader(Span s) noexcept : p_(s.data), left_(s.size) {}

    bool atEnd() const noexcept { return left_ == 0; }

    bool read(std::uint8_t expectedTag, Span& out) noexcept {
        if (left_ < 2 || p_[0] != expectedTag) {
            return false;
        }
        std::size_t header = 2;
        std::size_t len = p_[1];
        if (len >= 0x80u) {
            const std::size_t n = len & 0x7Fu;
            if (n == 0 || n > 4 || left_ < 2 + n) {   // forme indéfinie interdite en DER
                return false;
            }
            std::uint32_t v = 0;
            for (std::size_t i = 0; i < n; ++i) {
                v = (v << 8) | p_[2 + i];
            }
            len = v;
            header += n;
        }
        if (len > left_ - header) {
            return false;
        }
        out = Span{p_ + header, len};
        p_ += header + len;
        left_ -= header + len;
        return true;
    }

private:
    const std::uint8_t* p_;
    std::size_t left_;
};

bool smallInteger(Span s, std::uint32_t& out) noexcept {
    if (s.size == 0 || s.size > 4 || (s.data[0] & 0x80u) != 0) {
        return false;
    }
    out = 0;
    for (std::size_t i = 0; i < s.size; ++i) {
        out = (out << 8) | s.data[i];
    }
    return true;
}

std::int64_t daysFromCivil(std::int64_t y, unsigned m, unsigned d) noexcept {
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

// AAAAMMJJHHMMSS[.f…]Z (RFC 3161, §2.4.2).
bool parseGeneralizedTime(Span s, std::int64_t& epoch) noexcept {
    if (s.size < 15 || s.data[s.size - 1] != 'Z') {
        return false;
    }
    const auto isDigit = [&](std::size_t i) { return s.data[i] >= '0' && s.data[i] <= '9'; };
    for (std::size_t i = 0; i < 14; ++i) {
        if (!isDigit(i)) {
            return false;
        }
    }
    if (s.size > 15) {
        if (s.data[14] != '.' || s.size < 17) {
            return false;
        }
        for (std::size_t i = 15; i + 1 < s.size; ++i) {
            if (!isDigit(i)) {
                return false;
            }
        }
    }
    const auto num = [&](std::size_t from, std::size_t n) {
        unsigned v = 0;
        for (std::size_t i = from; i < from + n; ++i) {
            v = v * 10u + static_cast<unsigned>(s.data[i] - '0');
        }
        return v;
    };
    const unsigned year = num(0, 4);
    const unsigned month = num(4, 2);
    const unsigned day = num(6, 2);
    const unsigned hour = num(8, 2);
    const unsigned minute = num(10, 2);
    const unsigned second = num(12, 2);
    static constexpr unsigned kMonthDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12 || hour > 23 || minute > 59 || second > 59) {
        return false;
    }
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (day < 1 || day > kMonthDays[month - 1] + (month == 2 && leap ? 1u : 0u)) {
        return false;
    }
    epoch = daysFromCivil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
    return true;
}

ReceiptStatus inspectTstInfo(Span tstInfo, const Digest256& expected, TimestampReceipt& out) {
    DerReader outer(tstInfo);
    Span body;
    if (!outer.read(kDerSequence, body) || !outer.atEnd()) {
        return ReceiptStatus::Malformed;
    }
    DerReader r(body);
    Span version, policy, imprint, algorithm, oid, digest, serial, genTime;
    std::uint32_t v = 0;
    if (!r.read(kDerInteger, version) || !smallInteger(version, v)) {
        return ReceiptStatus::Malformed;
    }
    if (v != 1) {
        return ReceiptStatus::UnsupportedVersion;
    }
    if (!r.read(kDerOid, policy) || !r.read(kDerSequence, imprint)) {
        return ReceiptStatus::Malformed;
    }
    DerReader ri(imprint);
    if (!ri.read(kDerSequence, algorithm) || !ri.read(kDerOctetString, digest) || !ri.atEnd() ||
        !DerReader(algorithm).read(kDerOid, oid)) {
        return ReceiptStatus::Malformed;
    }
    std::int64_t epoch = 0;
    if (!r.read(kDerInteger, serial) || !r.read(kDerGeneralizedTime, genTime) || !parseGeneralizedTime(genTime, epoch)) {
        return ReceiptStatus::Malformed;
    }
    if (!oid.equals(kOidSha256)) {
        return ReceiptStatus::UnsupportedAlgorithm;
    }
    if (digest.size != expected.size()) {
        return ReceiptStatus::Malformed;
    }
    if (std::memcmp(digest.data, expected.data(), expected.size()) != 0) {
        return ReceiptStatus::DigestMismatch;
    }
    out.hasGenTime = true;
    out.genTimeEpochS = epoch;
    out.genTimeUtc = formatUtcIso8601(epoch);
    return ReceiptStatus::Valid;
}

ReceiptStatus inspectTsr(Span bytes, const Digest256& expected, TimestampReceipt& out) {
    DerReader top(bytes);
    Span response, statusInfo, status;
    if (!top.read(kDerSequence, response) || !top.atEnd()) {
        return ReceiptStatus::Malformed;
    }
    DerReader r(response);
    std::uint32_t code = 0;
    if (!r.read(kDerSequence, statusInfo) || !DerReader(statusInfo).read(kDerInteger, status) ||
        !smallInteger(status, code)) {
        return ReceiptStatus::Malformed;
    }
    if (code > 1) {
        return ReceiptStatus::Refused;
    }

    Span contentInfo, contentType, explicitContent, signedData;
    if (!r.read(kDerSequence, contentInfo) || !r.atEnd()) {
        return ReceiptStatus::Malformed;
    }
    DerReader rc(contentInfo);
    if (!rc.read(kDerOid, contentType) || !contentType.equals(kOidSignedData) || !rc.read(kDerContext0, explicitContent) ||
        !DerReader(explicitContent).read(kDerSequence, signedData)) {
        return ReceiptStatus::Malformed;
    }
    DerReader rs(signedData);
    Span version, digestAlgorithms, encap, encapType, encapExplicit, tstInfo;
    if (!rs.read(kDerInteger, version) || !rs.read(kDerSet, digestAlgorithms) || !rs.read(kDerSequence, encap)) {
        return ReceiptStatus::Malformed;
    }
    DerReader re(encap);
    if (!re.read(kDerOid, encapType) || !encapType.equals(kOidTstInfo) || !re.read(kDerContext0, encapExplicit) ||
        !DerReader(encapExplicit).read(kDerOctetString, tstInfo)) {
        return ReceiptStatus::Malformed;
    }
    return inspectTstInfo(tstInfo, expected, out);
}

constexpr std::uint8_t kOtsMagic[] = {0x00, 'O', 'p', 'e', 'n', 'T', 'i', 'm', 'e', 's', 't', 'a', 'm', 'p', 's', 0x00,
                                      0x00, 'P', 'r', 'o', 'o', 'f', 0x00, 0xBF, 0x89, 0xE2, 0xE8, 0x84, 0xE8, 0x92, 0x94};
static_assert(sizeof(kOtsMagic) == 31, "en-tête OpenTimestamps");

ReceiptStatus inspectOts(Span bytes, const Digest256& expected) {
    const std::uint8_t* p = bytes.data + sizeof(kOtsMagic);
    const std::size_t left = bytes.size - sizeof(kOtsMagic);
    if (left < 1) {
        return ReceiptStatus::Malformed;
    }
    if (p[0] != 0x01) {
        return ReceiptStatus::UnsupportedVersion;
    }
    if (left < 2) {
        return ReceiptStatus::Malformed;
    }
    if (p[1] != 0x08) {
        return ReceiptStatus::UnsupportedAlgorithm;
    }
    // Une empreinte que rien ne suit n'atteste rien : le fichier est coupé.
    if (left < 2 + expected.size() + 1) {
        return ReceiptStatus::Malformed;
    }
    return std::memcmp(p + 2, expected.data(), expected.size()) == 0 ? ReceiptStatus::Valid
                                                                     : ReceiptStatus::DigestMismatch;
}

} // namespace

std::uint64_t integerSqrt(std::uint64_t v) noexcept {
    std::uint64_t result = 0;
    std::uint64_t bit = std::uint64_t{1} << 62;
    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (v >= result + bit) {
            v -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
}

std::size_t PauseHistogram::bucketOf(std::uint32_t ms) noexcept {
    if (ms < 4u) {
        return ms;
    }
    const int e = highestBit(ms);
    return 4u + 4u * static_cast<std::size_t>(e - 2) + ((ms >> (e - 2)) & 3u);
}

std::uint32_t PauseHistogram::bucketMid(std::size_t bucket) noexcept {
    if (bucket < 4u) {
        return static_cast<std::uint32_t>(bucket);
    }
    const std::size_t shift = (bucket - 4u) / 4u;
    const std::uint32_t width = std::uint32_t{1} << shift;
    return (4u + static_cast<std::uint32_t>((bucket - 4u) % 4u)) * width + width / 2u;
}

void PauseHistogram::add(std::uint32_t ms) noexcept {
    if (ms == 0) {
        return;
    }
    std::uint32_t& c = counts[bucketOf(ms)];
    if (c != std::numeric_limits<std::uint32_t>::max()) {
        ++c;
    }
}

std::uint32_t PauseHistogram::quantile(std::uint32_t percent) const noexcept {
    std::uint64_t n = 0;
    for (const std::uint32_t c : counts) {
        n += c;
    }
    if (n == 0) {
        return 0;
    }
    const std::uint64_t rank = std::max<std::uint64_t>(1, (n * percent + 99u) / 100u);
    std::uint64_t seen = 0;
    for (std::size_t i = 0; i < counts.size(); ++i) {
        seen += counts[i];
        if (seen >= rank) {
            return bucketMid(i);
        }
    }
    return bucketMid(kBuckets - 1);
}

std::uint64_t ProvenanceKinematics::pressureMeanMilli() const noexcept {
    return meanOf(pressureSumMilli, pressureSampleCount);
}
std::uint64_t ProvenanceKinematics::pressureStddevMilli() const noexcept {
    return stddevOf(pressureSumMilli, pressureSqSum, pressureSampleCount);
}
std::uint64_t ProvenanceKinematics::speedMeanPxS() const noexcept {
    return meanOf(speedSumPxS, speedStrokeCount);
}
std::uint64_t ProvenanceKinematics::speedStddevPxS() const noexcept {
    return stddevOf(speedSumPxS, speedSqSum, speedStrokeCount);
}

std::uint64_t ProvenanceStats::cancelledRateBps() const noexcept {
    const std::uint64_t total = satAdd(strokeCount, cancelledStrokeCount);
    return total == 0 ? 0 : satMul(cancelledStrokeCount, 10000u) / total;
}

// --- Chaîne -------------------------------------------------------------------------------------

void ProvenanceChain::hashRecord(Sha256& h, RecordType type, std::uint64_t seq, const std::uint8_t* payload,
                                 std::size_t len) const {
    h.updateU8(static_cast<std::uint8_t>(type));
    h.updateU64Le(seq);
    h.updateU32Le(static_cast<std::uint32_t>(len));
    if (len != 0) {
        h.update(payload, len);
    }
}

void ProvenanceChain::initGenesis(const std::uint8_t docId[16], std::uint32_t w, std::uint32_t h, GenesisMode mode,
                                  const std::uint8_t initialStateHash[32], std::int64_t createdUtcEpochS,
                                  const std::uint8_t* seq1RecordPayload, std::size_t seq1RecordPayloadLen) {
    *this = ProvenanceChain{};
    active = true;
    std::copy_n(docId, docId_.size(), docId_.begin());
    std::copy_n(initialStateHash, initialStateHash_.size(), initialStateHash_.begin());
    genesisMode_ = mode;
    createdUtcEpochS_ = createdUtcEpochS;

    Sha256 sha;
    sha.update(kDomainGenesis, sizeof(kDomainGenesis));
    sha.update(docId_.data(), docId_.size());
    sha.updateU32Le(w);
    sha.updateU32Le(h);
    sha.updateU8(static_cast<std::uint8_t>(mode));
    sha.update(initialStateHash_.data(), initialStateHash_.size());
    hashRecord(sha, RecordType::PROVENANCE_GENESIS, 1, seq1RecordPayload, seq1RecordPayloadLen);
    head_ = sha.finalize();
    lastSeq_ = 1;
    recordCount_ = 1;
}

bool ProvenanceChain::advance(RecordType type, std::uint64_t seq, const std::uint8_t* payload, std::size_t len) {
    if (!active) {
        ProvenanceGenesisPayload genesis;
        if (type != RecordType::PROVENANCE_GENESIS || seq != 1 || !decodeProvenanceGenesis(payload, len, genesis)) {
            return false;
        }
        initGenesis(genesis.documentId.data(), genesis.canvasW, genesis.canvasH, genesis.mode,
                    genesis.initialStateHash.data(), genesis.createdUtcEpochS, payload, len);
        return true;
    }
    if (seq <= lastSeq_) {
        return false;
    }
    Sha256 sha;
    sha.update(kDomainRecord, sizeof(kDomainRecord));
    sha.update(head_.data(), head_.size());
    hashRecord(sha, type, seq, payload, len);
    head_ = sha.finalize();
    lastSeq_ = seq;
    ++recordCount_;
    updateStats(type, seq, payload, len);
    return true;
}

void ProvenanceChain::updateStats(RecordType type, std::uint64_t seq, const std::uint8_t* payload, std::size_t len) {
    ProvenanceStats& s = stats_;
    switch (type) {
    case RecordType::PROVENANCE_GENESIS:
        return;
    case RecordType::PROVENANCE_SESSION: {
        // Un trait retouché après coup se déclare avec les retraits après coup (évolution 24).
        std::uint64_t rewritten = 0;
        if (decodeHistoryRewrite(payload, len, rewritten)) {
            bump(s.disclosures.selectiveUndoCount);
        } else {
            onSession(payload, len);
        }
        return;
    }
    case RecordType::STROKE_BEGIN:
        strokeOpen_ = true;
        strokeFlags_ = len > kStrokeBeginFlagsOffset && payload[0] == kStrokeBeginVersionInput
                           ? payload[kStrokeBeginFlagsOffset] : std::uint8_t{0};
        strokeSamples_ = 0;
        return;
    case RecordType::STROKE_SAMPLES: {
        if (!strokeOpen_ || len < 5) {
            return;
        }
        const std::uint64_t n = std::min<std::uint64_t>(detail::decodeU32Le(payload + 1), (len - 5) / kStrokeSampleBytes);
        bump(strokeSamples_, n);
        bump(s.totalSampleCount, n);
        if ((strokeFlags_ & kInputHardwarePressure) != 0) {
            bump(s.samplesWithHardwarePressure, n);
        }
        if ((strokeFlags_ & kInputHardwareTilt) != 0) {
            bump(s.samplesWithTilt, n);
        }
        return;
    }
    case RecordType::STROKE_END:
        if (strokeOpen_) {
            onStrokeEnd(payload, len);
        }
        break;
    case RecordType::STROKE_CANCEL:
        if (strokeOpen_) {
            bump(s.cancelledStrokeCount);
        }
        break;
    case RecordType::UNDO: bump(s.undoCount); break;
    case RecordType::REDO: bump(s.redoCount); break;
    case RecordType::FILL:
    case RecordType::GRADIENT:
    case RecordType::PATTERN: bump(s.fillCount); break;
    case RecordType::TRANSFORM:
    case RecordType::TRANSFORM_MESH: bump(s.transformCount); break;
    case RecordType::ADJUST_COLOR:
    case RecordType::ADJUST_V2:
    case RecordType::ADJUST_LAYER: bump(s.adjustCount); break;
    case RecordType::TEXT:
    case RecordType::TEXT_LAYER: bump(s.disclosures.textRecordCount); break;
    case RecordType::SELECTIVE_UNDO: bump(s.disclosures.selectiveUndoCount); break;
    case RecordType::FORK_LAYER:
        // Version 2 : calque reçu d'un pair, déclaré comme un contenu venu d'ailleurs.
        if (len >= 1 && payload[0] == 2u) {
            onImport(seq);
        } else {
            bump(s.disclosures.forkLayerCount);
        }
        break;
    case RecordType::IMPORT:
        onImport(seq);
        break;
    case RecordType::VECTOR_OP:
        // Un SVG importé est un contenu venu d'ailleurs, au même titre qu'une image : version:u8, op:u8.
        if (len >= 2 && payload[1] == kVectorOpImportSvg) {
            onImport(seq);
        }
        break;
    default: break;
    }
    strokeOpen_ = false;   // comme au rejeu : toute autre opération abandonne un trait ouvert
}

void ProvenanceChain::onImport(std::uint64_t seq) {
    ProvenanceDisclosures& d = stats_.disclosures;
    bump(d.importRecordCount);
    if (d.importRecordSeqs.size() < ProvenanceDisclosures::kMaxImportSeqs) {
        d.importRecordSeqs.push_back(seq);
    }
}

void ProvenanceChain::onStrokeEnd(const std::uint8_t* payload, std::size_t len) {
    ProvenanceStats& s = stats_;
    bump(s.strokeCount);
    const std::uint8_t source = strokeFlags_ & kInputSourceMask;
    bump(s.strokesByInput[source < s.strokesByInput.size() ? source : 0u]);
    if ((strokeFlags_ & kInputOsVerified) != 0) {
        bump(s.inputIntegrity.osVerifiedEventCount);
    }
    if ((strokeFlags_ & kInputAccessibility) != 0) {
        bump(s.inputIntegrity.accessibilityGeneratedCount);
    }
    if ((strokeFlags_ & kInputObscured) != 0) {
        bump(s.inputIntegrity.obscuredWindowCount);
    }

    StrokeEndPayload end;
    if (!decodeStrokeEndPayload(payload, len, end)) {
        return;
    }
    bump(s.activeDrawDurationMs, end.monoDurationMs);
    bump(sessionAccountedMs_, end.monoDurationMs);
    ProvenanceKinematics& k = s.kinematics;
    if ((strokeFlags_ & kInputHardwarePressure) != 0 && strokeSamples_ != 0) {
        const std::uint64_t m = end.pressureMeanMilli;
        bump(k.pressureSumMilli, satMul(m, strokeSamples_));
        bump(k.pressureSqSum, satMul(m * m + end.pressureM2Scaled, strokeSamples_));
        bump(k.pressureSampleCount, strokeSamples_);
    }
    if (end.speedMeanPxS != 0) {
        const std::uint64_t v = std::min(end.speedMeanPxS, ProvenanceKinematics::kMaxSpeedPxS);
        bump(k.speedSumPxS, v);
        bump(k.speedSqSum, v * v);
        bump(k.speedStrokeCount);
    }
    k.pauses.add(end.interStrokePauseMs);
}

void ProvenanceChain::onSession(const std::uint8_t* payload, std::size_t len) {
    ProvenanceSessionPayload session;
    if (!decodeProvenanceSession(payload, len, session)) {
        return;
    }
    if (session.event == kProvenanceSessionOpen) {
        bump(stats_.sessionCount);
        sessionIndex_ = session.sessionIndex;
        sessionAccountedMs_ = session.activeSessionMs;   // base monotone de la session
        return;
    }
    if (session.sessionIndex != sessionIndex_) {
        sessionIndex_ = session.sessionIndex;
        sessionAccountedMs_ = 0;
    }
    if (session.activeSessionMs > sessionAccountedMs_) {   // seuls les écarts positifs comptent
        bump(stats_.activeDrawDurationMs, session.activeSessionMs - sessionAccountedMs_);
        sessionAccountedMs_ = session.activeSessionMs;
    }
}

bool ProvenanceChain::operator==(const ProvenanceChain& o) const {
    return active == o.active && docId_ == o.docId_ && genesisMode_ == o.genesisMode_ &&
           initialStateHash_ == o.initialStateHash_ && head_ == o.head_ && lastSeq_ == o.lastSeq_ &&
           recordCount_ == o.recordCount_ && createdUtcEpochS_ == o.createdUtcEpochS_ && stats_ == o.stats_ &&
           sessionIndex_ == o.sessionIndex_ && sessionAccountedMs_ == o.sessionAccountedMs_ &&
           strokeOpen_ == o.strokeOpen_ && strokeFlags_ == o.strokeFlags_ && strokeSamples_ == o.strokeSamples_;
}

void ProvenanceChain::serialize(std::vector<std::uint8_t>& out) const {
    detail::appendU8(out, kProvenanceBlockVersion);
    out.insert(out.end(), docId_.begin(), docId_.end());
    detail::appendU8(out, static_cast<std::uint8_t>(genesisMode_));
    out.insert(out.end(), initialStateHash_.begin(), initialStateHash_.end());
    out.insert(out.end(), head_.begin(), head_.end());
    detail::appendU64Le(out, lastSeq_);
    detail::appendU64Le(out, recordCount_);
    detail::appendU64Le(out, static_cast<std::uint64_t>(createdUtcEpochS_));
    forEachCounter(stats_, [&](const std::uint64_t& v) { detail::appendU64Le(out, v); });
    for (const std::uint32_t c : stats_.kinematics.pauses.counts) {
        detail::appendU32Le(out, c);
    }
    detail::appendU32Le(out, sessionIndex_);
    detail::appendU64Le(out, sessionAccountedMs_);
    detail::appendU8(out, strokeOpen_ ? 1u : 0u);
    detail::appendU8(out, strokeFlags_);
    detail::appendU64Le(out, strokeSamples_);
    const auto& seqs = stats_.disclosures.importRecordSeqs;
    appendU16Le(out, static_cast<std::uint16_t>(seqs.size()));
    for (const std::uint64_t seq : seqs) {
        detail::appendU64Le(out, seq);
    }
}

bool ProvenanceChain::deserialize(const std::uint8_t* data, std::size_t size) {
    detail::ByteCursor c(data, size);
    ProvenanceChain p;
    std::uint8_t version = 0;
    std::uint8_t mode = 0;
    std::uint8_t open = 0;
    std::uint64_t created = 0;
    if (!c.readU8(version) || version != kProvenanceBlockVersion || !c.readBytes(p.docId_.data(), p.docId_.size()) ||
        !c.readU8(mode) || mode > static_cast<std::uint8_t>(GenesisMode::ForkedVariant) ||
        !c.readBytes(p.initialStateHash_.data(), p.initialStateHash_.size()) ||
        !c.readBytes(p.head_.data(), p.head_.size()) || !c.readU64Le(p.lastSeq_) || !c.readU64Le(p.recordCount_) ||
        !c.readU64Le(created) || p.recordCount_ == 0 || p.recordCount_ > p.lastSeq_) {
        return false;
    }
    p.genesisMode_ = static_cast<GenesisMode>(mode);
    p.createdUtcEpochS_ = static_cast<std::int64_t>(created);
    bool ok = true;
    forEachCounter(p.stats_, [&](std::uint64_t& v) { ok = ok && c.readU64Le(v); });
    for (std::uint32_t& v : p.stats_.kinematics.pauses.counts) {
        ok = ok && c.readU32Le(v);
    }
    std::uint16_t count = 0;
    if (!ok || !c.readU32Le(p.sessionIndex_) || !c.readU64Le(p.sessionAccountedMs_) || !c.readU8(open) || open > 1u ||
        !c.readU8(p.strokeFlags_) || !c.readU64Le(p.strokeSamples_) || !readU16Le(c, count) ||
        count > ProvenanceDisclosures::kMaxImportSeqs ||
        count != std::min<std::uint64_t>(p.stats_.disclosures.importRecordCount, ProvenanceDisclosures::kMaxImportSeqs) ||
        c.remaining() != static_cast<std::size_t>(count) * 8u) {
        return false;
    }
    p.strokeOpen_ = open != 0;
    auto& seqs = p.stats_.disclosures.importRecordSeqs;
    seqs.resize(count);
    std::uint64_t previous = 1;
    for (std::uint64_t& seq : seqs) {
        if (!c.readU64Le(seq) || seq <= previous || seq > p.lastSeq_) {
            return false;
        }
        previous = seq;
    }
    p.active = true;
    *this = std::move(p);
    return true;
}

std::string ProvenanceChain::buildCanonicalManifestJson(const ProvenanceManifestInputs& in) const {
    const ProvenanceStats& s = stats_;
    const ProvenanceDisclosures& d = s.disclosures;
    const std::string phash = hex64(in.phash64);
    const std::string dhash = hex64(in.dhash64);
    const std::string softBinding = "ESQ-SB1:" + phash + ":" + dhash;
    const bool importedGenesis = genesisMode_ == GenesisMode::ImportedOra || genesisMode_ == GenesisMode::ImportedPsd;
    const std::string agent = "Esquisse " + in.engineVersion;

    JsonWriter w;
    w.beginObject();
    w.field("schema", "fr.pilmil.esquisse.proof.v1");
    w.field("document_id", formatUuidV4(docId_));
    w.field("genesis_mode", genesisModeName(genesisMode_));
    w.field("initial_state_sha256", initialStateHash_);

    w.beginObject("journal");
    w.field("chain_version", std::uint64_t{1});
    w.field("chain_head_sha256", head_);
    w.field("last_seq", lastSeq_);
    w.field("record_count", recordCount_);
    w.field("journal_file_sha256", in.journalFileSha256);
    w.endObject();

    w.beginObject("render");
    w.field("determinism_profile", "cpu-rgba8-v1");
    w.field("engine_version", in.engineVersion);
    w.field("platform", in.platform);
    w.field("canvas_width", std::uint64_t{in.canvasWidth});
    w.field("canvas_height", std::uint64_t{in.canvasHeight});
    w.fieldBool("with_paper", in.withPaper);
    w.field("paper_tint_argb", hex64(in.paperTintArgb).substr(8));
    w.fieldSigned("paper_texture_code", in.paperTextureCode);
    w.field("paper_grain_milli", std::uint64_t{in.paperGrainMilli});
    w.field("canonical_pixels_sha256", in.canonicalPixelsSha256);
    w.beginObject("perceptual_hashes");
    w.field("phash_64", phash);
    w.field("dhash_64", dhash);
    w.field("iscc_style_visual_id", softBinding);
    w.endObject();
    w.endObject();

    // IPTC : « digitalArt » ne vaut que sans élément venu d'ailleurs ; avec un import, « composite » (l'origine des
    // éléments importés est inconnue du moteur).
    w.beginObject("c2pa_aligned");
    w.field("spec_reference", "C2PA-v2.2-semantic");
    w.field("digital_source_type", importedGenesis || d.importRecordCount != 0
                                       ? "http://cv.iptc.org/newscodes/digitalsourcetype/composite"
                                       : "http://cv.iptc.org/newscodes/digitalsourcetype/digitalArt");
    w.beginArray("actions");
    w.beginObject();
    w.field("action", genesisMode_ == GenesisMode::Blank ? "c2pa.created" : "c2pa.opened");
    w.field("software_agent", agent);
    w.endObject();
    if (d.importRecordCount != 0) {
        w.beginObject();
        w.field("action", "c2pa.placed");
        w.field("software_agent", agent);
        w.endObject();
    }
    w.endArray();
    w.beginArray("ingredients");
    if (genesisMode_ != GenesisMode::Blank) {
        w.beginObject();
        w.field("relationship", "parentOf");
        w.field("title", genesisModeName(genesisMode_));
        w.field("sha256", initialStateHash_);
        w.endObject();
    }
    for (const ProvenanceExternalAsset& a : d.externalAssets) {
        if (a.kind == "import") {
            w.beginObject();
            w.field("relationship", "componentOf");
            w.field("title", a.path);
            w.field("sha256", a.resolved ? std::string_view(Sha256::toHex(a.sha256)) : std::string_view());
            w.endObject();
        }
    }
    w.endArray();
    w.beginObject("soft_binding");
    w.field("alg", "esquisse-phash-dhash-v1");
    w.field("iso_ref", "ISO-24138-inspired-no-server");
    w.field("value", softBinding);
    w.endObject();
    w.endObject();

    w.beginObject("artifact");
    w.field("format", in.artifactFormat);
    w.field("artifact_sha256", in.artifactSha256);
    w.beginArray("excluded_chunks");
    if (in.artifactFormat == "png") {
        w.item("esQp");
        w.item("iTXt:XML:com.adobe.xmp");
    } else if (in.artifactFormat == "ora") {
        w.item("META-INF/esquisse-proof.json");
    }
    w.endArray();
    if (in.hasOraEntries) {
        w.field("ora_entries_sha256", in.oraEntriesSha256);
    }
    w.endObject();

    w.beginObject("session_stats");
    w.field("session_count", s.sessionCount);
    w.field("active_draw_duration_ms", s.activeDrawDurationMs);
    w.field("stroke_count", s.strokeCount);
    w.field("cancelled_stroke_count", s.cancelledStrokeCount);
    w.field("total_sample_count", s.totalSampleCount);
    w.field("undo_count", s.undoCount);
    w.field("redo_count", s.redoCount);
    w.field("fill_count", s.fillCount);
    w.field("transform_count", s.transformCount);
    w.field("adjust_count", s.adjustCount);
    w.beginObject("strokes_by_input");
    w.field("finger", s.strokesByInput[1]);
    w.field("stylus", s.strokesByInput[2]);
    w.field("stylus_eraser", s.strokesByInput[3]);
    w.field("mouse", s.strokesByInput[4]);
    w.field("unknown", s.strokesByInput[0]);
    w.endObject();
    w.field("samples_with_hardware_pressure", s.samplesWithHardwarePressure);
    w.field("samples_with_tilt", s.samplesWithTilt);
    w.beginObject("input_integrity");
    w.field("os_verified_event_count", s.inputIntegrity.osVerifiedEventCount);
    w.field("accessibility_generated_count", s.inputIntegrity.accessibilityGeneratedCount);
    w.field("obscured_window_count", s.inputIntegrity.obscuredWindowCount);
    w.field("api_level_note",
            "VerifiedMotionEvent Android API 30+ informatif ; ne bloque jamais l'accessibilité.");
    w.endObject();
    w.beginObject("kinematics");
    w.field("pressure_mean_milli", s.kinematics.pressureMeanMilli());
    w.field("pressure_stddev_milli", s.kinematics.pressureStddevMilli());
    w.field("speed_mean_px_s", s.kinematics.speedMeanPxS());
    w.field("speed_stddev_px_s", s.kinematics.speedStddevPxS());
    w.field("pause_p50_ms", std::uint64_t{s.kinematics.pauseP50Ms()});
    w.field("pause_p90_ms", std::uint64_t{s.kinematics.pauseP90Ms()});
    w.field("cancelled_rate_bps", s.cancelledRateBps());
    w.endObject();
    w.endObject();

    w.beginObject("provenance_disclosures");
    w.beginArray("import_record_seqs");
    for (const std::uint64_t seq : d.importRecordSeqs) {
        w.item(seq);
    }
    w.endArray();
    w.field("import_record_count", d.importRecordCount);
    w.field("selective_undo_count", d.selectiveUndoCount);
    w.field("fork_layer_count", d.forkLayerCount);
    w.field("text_record_count", d.textRecordCount);
    w.beginArray("custom_bitmap_tips_sha256");
    for (const Digest256& tip : d.customBitmapTipsSha256) {
        w.item(std::string_view(Sha256::toHex(tip)));
    }
    w.endArray();
    w.field("custom_bitmap_tips_unresolved", d.customBitmapTipsUnresolved);
    w.beginArray("external_assets");
    for (const ProvenanceExternalAsset& a : d.externalAssets) {
        w.beginObject();
        w.field("kind", a.kind);
        w.field("path", a.path);
        w.field("record_seq", a.recordSeq);
        w.fieldBool("resolved", a.resolved);
        w.field("sha256", a.resolved ? std::string_view(Sha256::toHex(a.sha256)) : std::string_view());
        w.endObject();
    }
    w.endArray();
    w.field("external_assets_omitted", d.externalAssetsOmitted);
    w.endObject();

    w.beginObject("declarative_utc");
    w.field("created_utc", formatUtcIso8601(createdUtcEpochS_));
    w.field("sealed_utc", formatUtcIso8601(in.sealedUtcEpochS));
    w.field("note", "Horloge appareil déclarative (UTC), non opposable sans reçu d'horodatage externe.");
    w.endObject();
    w.endObject();
    return w.take();
}

// --- Identifiant et dates -----------------------------------------------------------------------

std::array<std::uint8_t, 16> generateDocumentId() {
    std::array<std::uint8_t, 16> id{};
    int fd = -1;
    do {
        fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    std::size_t got = 0;
    const bool ok = fd >= 0 && detail::readUpTo(fd, id.data(), id.size(), got) && got == id.size();
    if (fd >= 0) {
        ::close(fd);
    }
    if (!ok) {
        std::random_device rd;
        for (std::uint8_t& b : id) {
            b = static_cast<std::uint8_t>(rd() & 0xFFu);
        }
    }
    id[6] = static_cast<std::uint8_t>((id[6] & 0x0Fu) | 0x40u);
    id[8] = static_cast<std::uint8_t>((id[8] & 0x3Fu) | 0x80u);
    return id;
}

std::string formatUuidV4(const std::array<std::uint8_t, 16>& id) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::array<std::uint8_t, 16> v = id;
    v[6] = static_cast<std::uint8_t>((v[6] & 0x0Fu) | 0x40u);
    v[8] = static_cast<std::uint8_t>((v[8] & 0x3Fu) | 0x80u);
    std::string s;
    s.reserve(36);
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            s.push_back('-');
        }
        s.push_back(kHex[v[i] >> 4]);
        s.push_back(kHex[v[i] & 0x0Fu]);
    }
    return s;
}

std::string formatUtcIso8601(std::int64_t epochS) {
    constexpr std::int64_t kMin = -62167219200;   // 0000-01-01T00:00:00Z
    constexpr std::int64_t kMax = 253402300799;   // 9999-12-31T23:59:59Z
    epochS = std::clamp(epochS, kMin, kMax);
    std::int64_t days = epochS / 86400;
    std::int64_t rem = epochS % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    days += 719468;
    const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const auto doe = static_cast<unsigned>(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned day = doy - (153 * mp + 2) / 5 + 1;
    const unsigned month = mp < 10 ? mp + 3 : mp - 9;
    const auto year = static_cast<unsigned>(static_cast<std::int64_t>(yoe) + era * 400 + (month <= 2 ? 1 : 0));
    const auto secs = static_cast<unsigned>(rem);

    std::string s;
    s.reserve(20);
    const auto put = [&s](unsigned v, unsigned div) {
        for (; div != 0; div /= 10) {
            s.push_back(static_cast<char>('0' + (v / div) % 10));
        }
    };
    put(year, 1000);
    s.push_back('-');
    put(month, 10);
    s.push_back('-');
    put(day, 10);
    s.push_back('T');
    put(secs / 3600, 10);
    s.push_back(':');
    put(secs / 60 % 60, 10);
    s.push_back(':');
    put(secs % 60, 10);
    s.push_back('Z');
    return s;
}

// --- Horodatage externe -------------------------------------------------------------------------

std::vector<std::uint8_t> buildRfc3161Tsq(const Digest256& digest, const std::uint8_t nonce[8]) {
    // INTEGER positif minimal : pas de zéro de tête superflu, un seul si le bit de signe serait pris.
    std::size_t first = 0;
    while (first < 7 && nonce[first] == 0) {
        ++first;
    }
    const bool signByte = (nonce[first] & 0x80u) != 0;
    const std::size_t nonceLen = 8 - first + (signByte ? 1u : 0u);

    // Tous les contenus font moins de 128 octets : longueurs DER en forme courte, calculées de l'intérieur vers
    // l'extérieur.
    constexpr std::size_t kAlgorithmLen = 2 + sizeof(kOidSha256) + 2;
    constexpr std::size_t kImprintLen = 2 + kAlgorithmLen + 2 + 32;
    const std::size_t requestLen = 3 + 2 + kImprintLen + 2 + nonceLen + 3;

    std::vector<std::uint8_t> out;
    out.reserve(2 + requestLen);
    const auto header = [&out](std::uint8_t tag, std::size_t len) {
        out.push_back(tag);
        out.push_back(static_cast<std::uint8_t>(len));
    };
    header(kDerSequence, requestLen);
    header(kDerInteger, 1);
    out.push_back(0x01);
    header(kDerSequence, kImprintLen);
    header(kDerSequence, kAlgorithmLen);
    header(kDerOid, sizeof(kOidSha256));
    for (const std::uint8_t b : kOidSha256) {
        out.push_back(b);
    }
    header(kDerNull, 0);
    header(kDerOctetString, digest.size());
    for (const std::uint8_t b : digest) {
        out.push_back(b);
    }
    header(kDerInteger, nonceLen);
    if (signByte) {
        out.push_back(0x00);
    }
    for (std::size_t i = first; i < 8; ++i) {
        out.push_back(nonce[i]);
    }
    header(kDerBoolean, 1);
    out.push_back(0xFF);
    return out;
}

TimestampReceipt inspectTimestampReceipt(const std::uint8_t* bytes, std::size_t len, const Digest256& expectedDigest) {
    TimestampReceipt out;
    if (bytes == nullptr || len == 0) {
        return out;
    }
    const Span span{bytes, len};
    // Un en-tête .ots coupé reste reconnaissable à son premier octet nul, impossible en tête d'un .tsr.
    if (std::memcmp(bytes, kOtsMagic, std::min(len, sizeof(kOtsMagic))) == 0) {
        out.kind = ReceiptKind::OpenTimestamps;
        out.status = len < sizeof(kOtsMagic) ? ReceiptStatus::Malformed : inspectOts(span, expectedDigest);
    } else if (bytes[0] == kDerSequence) {
        out.kind = ReceiptKind::Rfc3161;
        out.status = inspectTsr(span, expectedDigest, out);
    }
    return out;
}

} // namespace esquisse
