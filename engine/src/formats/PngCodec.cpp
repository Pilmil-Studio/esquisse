#include "formats/PngCodec.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string_view>

#include "doc/crc32.hpp"
#include "formats/Premul.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse::formats {
namespace {

constexpr std::uint8_t kPngSignature[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
constexpr std::uint8_t kPngIendChunk[12] = {
    0x00u, 0x00u, 0x00u, 0x00u,
    0x49u, 0x45u, 0x4Eu, 0x44u,
    0xAEu, 0x42u, 0x60u, 0x82u
};
constexpr std::uint32_t kMaxAncillaryChunkBytes = 16u * 1024u * 1024u;
constexpr std::uint64_t kMaxInspectionPixelBytes = 256ull * 1024ull * 1024ull;
constexpr std::size_t kIoChunkSize = 32u * 1024u;
constexpr std::string_view kXmpItxtKeyword = "XML:com.adobe.xmp";

void writeBe32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<std::uint8_t>(v & 0xFFu);
}

std::uint32_t readBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

std::uint16_t readBe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::uint8_t paethPredictor(std::uint8_t a, std::uint8_t b, std::uint8_t c) noexcept {
    const int p = static_cast<int>(a) + static_cast<int>(b) - static_cast<int>(c);
    const int pa = std::abs(p - static_cast<int>(a));
    const int pb = std::abs(p - static_cast<int>(b));
    const int pc = std::abs(p - static_cast<int>(c));
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

std::size_t filterScore(const std::uint8_t* filtered, std::size_t len) noexcept {
    std::size_t sum = 0;
    for (std::size_t i = 0; i < len; ++i) {
        const auto s = static_cast<std::int8_t>(filtered[i]);
        sum += static_cast<std::size_t>(s < 0 ? -static_cast<int>(s) : static_cast<int>(s));
    }
    return sum;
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

/// Extrait la valeur hexadécimale d'un champ JSON `"proof_digest_sha256":"..."` s'il est présent.
std::string extractJsonStringField(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t pos = 0;
    while (true) {
        pos = json.find(needle, pos);
        if (pos == std::string_view::npos) {
            return {};
        }
        std::size_t cur = pos + needle.size();
        while (cur < json.size() &&
               (json[cur] == ' ' || json[cur] == '\t' || json[cur] == '\n' || json[cur] == '\r')) {
            ++cur;
        }
        if (cur >= json.size() || json[cur] != ':') {
            pos += needle.size();
            continue;
        }
        ++cur;
        while (cur < json.size() &&
               (json[cur] == ' ' || json[cur] == '\t' || json[cur] == '\n' || json[cur] == '\r')) {
            ++cur;
        }
        if (cur >= json.size() || json[cur] != '"') {
            return {};
        }
        ++cur;
        std::string val;
        while (cur < json.size()) {
            const char c = json[cur++];
            if (c == '"') {
                return val;
            }
            if (c == '\\') {
                if (cur >= json.size()) {
                    return {};
                }
                val.push_back(json[cur++]);
                continue;
            }
            if (static_cast<unsigned char>(c) < 0x20u) {
                return {};
            }
            val.push_back(c);
            if (val.size() > 128u) {
                return {};
            }
        }
        return {};
    }
}

std::string buildMinimalXmpPacket(const PngProvenanceDigest& digest, const std::string& envelopeJson) {
    const std::string proofDigest = extractJsonStringField(envelopeJson, "proof_digest_sha256");

    std::string xmp;
    xmp.reserve(768u);
    xmp += "<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n";
    xmp += "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n";
    xmp += "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n";
    xmp += "<rdf:Description rdf:about=\"\" "
           "xmlns:iptcExt=\"http://iptc.org/std/Iptc4xmpExt/2008-02-29/\" "
           "xmlns:esquisse=\"https://pilmil.org/ns/esquisse/1.0/\">\n";
    xmp += "<iptcExt:DigitalSourceType>http://cv.iptc.org/newscodes/digitalsourcetype/digitalArt</iptcExt:DigitalSourceType>\n";
    xmp += "<esquisse:SoftBinding>";
    xmp += xmlEscape(digest.isccStyleVisualId);
    xmp += "</esquisse:SoftBinding>\n";
    if (!proofDigest.empty()) {
        const std::string digestTag =
            "<esquisse:ProofDigestSha256>" + xmlEscape(proofDigest) + "</esquisse:ProofDigestSha256>\n";
        if (xmp.size() + digestTag.size() + 64u <= 1024u) {
            xmp += digestTag;
        }
    }
    xmp += "</rdf:Description>\n";
    xmp += "</rdf:RDF>\n";
    xmp += "</x:xmpmeta>\n";
    xmp += "<?xpacket end=\"r\"?>";
    return xmp;
}

bool isInspectableChunkType(const char type[4]) noexcept {
    return std::memcmp(type, "esQp", 4) == 0 || std::memcmp(type, "iTXt", 4) == 0;
}

FormatStatus inflateZlibBounded(const std::uint8_t* src, std::size_t srcLen,
                                std::size_t maxOut, std::string& out) {
    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) {
        return FormatStatus::fail(FormatError::MemoryLimit, "Échec d'initialisation inflate iTXt");
    }
    zs.next_in = const_cast<Bytef*>(src);
    zs.avail_in = static_cast<uInt>(srcLen);

    std::array<std::uint8_t, 4096> buf{};
    out.clear();
    while (true) {
        zs.next_out = buf.data();
        zs.avail_out = static_cast<uInt>(buf.size());
        const int rc = inflate(&zs, Z_NO_FLUSH);
        const std::size_t produced = buf.size() - zs.avail_out;
        if (out.size() + produced > maxOut) {
            inflateEnd(&zs);
            return FormatStatus::fail(FormatError::LimitExceeded, "Contenu iTXt compressé trop volumineux");
        }
        out.append(reinterpret_cast<const char*>(buf.data()), produced);
        if (rc == Z_STREAM_END) {
            inflateEnd(&zs);
            return FormatStatus::success();
        }
        if (rc != Z_OK || (zs.avail_in == 0 && produced == 0)) {
            inflateEnd(&zs);
            return FormatStatus::fail(FormatError::Corrupted, "Flux iTXt compressé corrompu");
        }
    }
}

class PngInspectionObserver final : public PngStreamReader::ChunkObserver {
public:
    explicit PngInspectionObserver(PngProvenanceInspection& out) : out_(out) {}

    void onArtifactBytes(const void* data, std::size_t size) override {
        artifactHasher_.update(data, size);
    }

    FormatStatus onHeaderParsed(int width, int height) override {
        const std::uint64_t pixelBytes =
            static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) * 4ull;
        if (pixelBytes > kMaxInspectionPixelBytes) {
            return FormatStatus::fail(FormatError::LimitExceeded, "Image PNG trop grande (plafond 256 Mio)");
        }
        return FormatStatus::success();
    }

    FormatStatus onInspectableChunk(const char type[4],
                                      const std::uint8_t hdr[8],
                                      const std::vector<std::uint8_t>& payload,
                                      const std::uint8_t crcBuf[4]) override {
        if (std::memcmp(type, "esQp", 4) == 0) {
            if (out_.hasEsQp) {
                return FormatStatus::fail(FormatError::Corrupted, "Plusieurs blocs esQp dans le PNG");
            }
            out_.hasEsQp = true;
            out_.esQpJson.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
            return FormatStatus::success();
        }

        if (std::memcmp(type, "iTXt", 4) == 0) {
            const auto nul1It = std::find(payload.begin(), payload.end(), std::uint8_t{0});
            if (nul1It != payload.end()) {
                const std::size_t nul1 = static_cast<std::size_t>(nul1It - payload.begin());
                const std::string_view keyword(reinterpret_cast<const char*>(payload.data()), nul1);
                if (keyword == kXmpItxtKeyword) {
                    if (out_.hasXmp) {
                        return FormatStatus::fail(FormatError::Corrupted, "Plusieurs blocs XMP dans le PNG");
                    }
                    if (nul1 + 3u >= payload.size()) {
                        return FormatStatus::fail(FormatError::Corrupted, "Bloc iTXt XMP tronqué");
                    }
                    const std::uint8_t compFlag = payload[nul1 + 1u];
                    const std::uint8_t compMethod = payload[nul1 + 2u];
                    const auto nul2It = std::find(payload.begin() + static_cast<std::ptrdiff_t>(nul1 + 3u),
                                                  payload.end(), std::uint8_t{0});
                    if (nul2It == payload.end()) {
                        return FormatStatus::fail(FormatError::Corrupted, "Langue iTXt XMP tronquée");
                    }
                    const auto nul3It = std::find(nul2It + 1, payload.end(), std::uint8_t{0});
                    if (nul3It == payload.end()) {
                        return FormatStatus::fail(FormatError::Corrupted, "Mot-clé traduit iTXt XMP tronqué");
                    }
                    const std::size_t textOffset = static_cast<std::size_t>(nul3It - payload.begin()) + 1u;
                    const std::size_t textLen = payload.size() - textOffset;
                    if (compFlag == 0u) {
                        out_.xmpXml.assign(reinterpret_cast<const char*>(payload.data() + textOffset), textLen);
                    } else if (compFlag == 1u) {
                        if (compMethod != 0u) {
                            return FormatStatus::fail(FormatError::Unsupported,
                                                      "Méthode de compression iTXt non prise en charge");
                        }
                        FormatStatus st = inflateZlibBounded(payload.data() + textOffset, textLen,
                                                             kMaxAncillaryChunkBytes, out_.xmpXml);
                        if (!st.ok) return st;
                    } else {
                        return FormatStatus::fail(FormatError::Corrupted, "Indicateur de compression iTXt invalide");
                    }
                    out_.hasXmp = true;
                    return FormatStatus::success();
                }
            }
        }

        // Autre iTXt (hors XMP) : inclus dans l'empreinte d'artefact.
        artifactHasher_.update(hdr, 8u);
        if (!payload.empty()) {
            artifactHasher_.update(payload.data(), payload.size());
        }
        artifactHasher_.update(crcBuf, 4u);
        return FormatStatus::success();
    }

    Digest256 finalizeArtifact() noexcept { return artifactHasher_.finalize(); }

private:
    PngProvenanceInspection& out_;
    Sha256 artifactHasher_;
};

} // namespace

// --- PngStreamWriter ----------------------------------------------------------------------------

PngStreamWriter::~PngStreamWriter() {
    if (zInit_) {
        deflateEnd(&z_);
        zInit_ = false;
    }
}

bool PngStreamWriter::writeRawAndHash(const void* data, std::size_t size, bool hashArtifact) {
    if (!sink_ || (size > 0 && !data)) {
        return false;
    }
    if (!sink_->write(data, size)) {
        return false;
    }
    if (provenanceActive_ && hashArtifact && size > 0) {
        artifactHasher_.update(data, size);
    }
    return true;
}

bool PngStreamWriter::writeChunk(const char type[4], const void* data, std::size_t size, bool hashArtifact) {
    if (!sink_ || size > 0x7FFFFFFFu) {
        return false;
    }
    std::uint8_t header[8];
    writeBe32(header, static_cast<std::uint32_t>(size));
    std::memcpy(header + 4, type, 4);
    if (!writeRawAndHash(header, 8, hashArtifact)) {
        return false;
    }
    std::uint32_t crc = crc32Update(0u, type, 4);
    if (size > 0) {
        if (!writeRawAndHash(data, size, hashArtifact)) {
            return false;
        }
        crc = crc32Update(crc, data, size);
    }
    std::uint8_t crcBuf[4];
    writeBe32(crcBuf, crc);
    return writeRawAndHash(crcBuf, 4, hashArtifact);
}

FormatStatus PngStreamWriter::begin(int width, int height, ByteSink& sink, bool withAlpha,
                                    const PngProvenanceOptions* provenance) {
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint32_t>(width) > kMaxImageDimension ||
        static_cast<std::uint32_t>(height) > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Dimensions PNG invalides");
    }

    if (zInit_) {
        deflateEnd(&z_);
        zInit_ = false;
    }

    sink_ = &sink;
    width_ = width;
    height_ = height;
    rowsWritten_ = 0;
    bpp_ = withAlpha ? 4 : 3;
    rowBytes_ = static_cast<std::size_t>(width) * static_cast<std::size_t>(bpp_);
    finished_ = false;
    failed_ = false;

    provenanceActive_ = (provenance != nullptr && provenance->enabled);
    if (provenanceActive_) {
        provenance_ = *provenance;
        canonicalPixelsHasher_.reset();
        canonicalPixelsHasher_.update(kDomainPixels, sizeof(kDomainPixels));
        canonicalPixelsHasher_.updateU32Le(static_cast<std::uint32_t>(width));
        canonicalPixelsHasher_.updateU32Le(static_cast<std::uint32_t>(height));
        canonicalPixelsHasher_.updateU8(static_cast<std::uint8_t>(bpp_));
        artifactHasher_.reset();
        if (!phashAcc_.begin(width, height, bpp_)) {
            failed_ = true;
            return FormatStatus::fail(FormatError::InvalidArgument, "Initialisation PerceptualHash impossible");
        }
    } else {
        provenance_ = PngProvenanceOptions{};
    }

    if (!writeRawAndHash(kPngSignature, sizeof(kPngSignature), true)) {
        failed_ = true;
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture de la signature PNG");
    }

    std::uint8_t ihdr[13]{};
    writeBe32(ihdr + 0, static_cast<std::uint32_t>(width));
    writeBe32(ihdr + 4, static_cast<std::uint32_t>(height));
    ihdr[8] = 8;
    ihdr[9] = withAlpha ? 6 : 2;
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    if (!writeChunk("IHDR", ihdr, sizeof(ihdr), true)) {
        failed_ = true;
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture IHDR");
    }

    std::memset(&z_, 0, sizeof(z_));
    if (deflateInit(&z_, Z_DEFAULT_COMPRESSION) != Z_OK) {
        failed_ = true;
        return FormatStatus::fail(FormatError::MemoryLimit, "Échec d'initialisation zlib deflate");
    }
    zInit_ = true;

    prevRow_.assign(rowBytes_, 0);
    bestFilt_.resize(1 + rowBytes_);
    candFilt_.resize(1 + rowBytes_);
    zlibOut_.resize(kIoChunkSize);

    return FormatStatus::success();
}

FormatStatus PngStreamWriter::flushDeflate(int flushMode) {
    while (true) {
        z_.next_out = zlibOut_.data();
        z_.avail_out = static_cast<uInt>(zlibOut_.size());
        const int rc = deflate(&z_, flushMode);
        if (rc == Z_STREAM_ERROR || rc == Z_BUF_ERROR) {
            if (rc == Z_BUF_ERROR && z_.avail_out == zlibOut_.size() && flushMode == Z_NO_FLUSH) {
                break;
            }
            failed_ = true;
            return FormatStatus::fail(FormatError::IoError, "Erreur interne zlib deflate");
        }
        const std::size_t produced = zlibOut_.size() - z_.avail_out;
        if (produced > 0) {
            if (!writeChunk("IDAT", zlibOut_.data(), produced, true)) {
                failed_ = true;
                return FormatStatus::fail(FormatError::IoError, "Échec d'écriture IDAT");
            }
        }
        if (flushMode == Z_FINISH) {
            if (rc == Z_STREAM_END) {
                break;
            }
        } else {
            if (z_.avail_in == 0 && z_.avail_out > 0) {
                break;
            }
        }
    }
    return FormatStatus::success();
}

FormatStatus PngStreamWriter::writeRow(const std::uint8_t* rowPixels) {
    if (!zInit_ || finished_ || failed_ || !rowPixels) {
        return FormatStatus::fail(FormatError::InvalidArgument, "État écrivain PNG invalide");
    }
    if (rowsWritten_ >= height_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Trop de lignes écrites dans le PNG");
    }

    if (provenanceActive_) {
        canonicalPixelsHasher_.update(rowPixels, rowBytes_);
        if (!phashAcc_.addRow(rowPixels)) {
            failed_ = true;
            return FormatStatus::fail(FormatError::IoError, "Échec d'accumulation PerceptualHash");
        }
    }

    const int bpp = bpp_;
    const std::size_t n = rowBytes_;
    const std::uint8_t* prev = prevRow_.data();

    // Filtre 0 : None
    bestFilt_[0] = 0;
    std::memcpy(bestFilt_.data() + 1, rowPixels, n);
    std::size_t bestScore = filterScore(bestFilt_.data() + 1, n);

    // Filtres 1..4 : Sub, Up, Average, Paeth
    for (int f = 1; f <= 4; ++f) {
        candFilt_[0] = static_cast<std::uint8_t>(f);
        std::uint8_t* dst = candFilt_.data() + 1;
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint8_t x = rowPixels[i];
            const std::uint8_t a = (i >= static_cast<std::size_t>(bpp)) ? rowPixels[i - bpp] : 0;
            const std::uint8_t b = prev[i];
            const std::uint8_t c = (i >= static_cast<std::size_t>(bpp)) ? prev[i - bpp] : 0;
            std::uint8_t pred = 0;
            switch (f) {
            case 1: pred = a; break;
            case 2: pred = b; break;
            case 3: pred = static_cast<std::uint8_t>((static_cast<int>(a) + static_cast<int>(b)) >> 1); break;
            case 4: pred = paethPredictor(a, b, c); break;
            default: break;
            }
            dst[i] = static_cast<std::uint8_t>(x - pred);
        }
        const std::size_t score = filterScore(dst, n);
        if (score < bestScore) {
            bestScore = score;
            bestFilt_.swap(candFilt_);
        }
    }

    std::memcpy(prevRow_.data(), rowPixels, n);
    ++rowsWritten_;

    z_.next_in = bestFilt_.data();
    z_.avail_in = static_cast<uInt>(bestFilt_.size());
    return flushDeflate(Z_NO_FLUSH);
}

FormatStatus PngStreamWriter::finish() {
    if (failed_) {
        return FormatStatus::fail(FormatError::IoError, "Flux PNG déjà en erreur");
    }
    if (finished_) {
        return FormatStatus::success();
    }
    if (!zInit_ || rowsWritten_ != height_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Nombre de lignes PNG incomplet");
    }

    z_.next_in = nullptr;
    z_.avail_in = 0;
    FormatStatus st = flushDeflate(Z_FINISH);
    if (!st.ok) {
        return st;
    }

    deflateEnd(&z_);
    zInit_ = false;

    if (provenanceActive_) {
        Sha256 artifactWithIend = artifactHasher_;
        artifactWithIend.update(kPngIendChunk, sizeof(kPngIendChunk));

        PerceptualHashes ph{};
        if (!phashAcc_.finalize(ph)) {
            failed_ = true;
            return FormatStatus::fail(FormatError::IoError, "Finalisation PerceptualHash impossible");
        }

        PngProvenanceDigest digest;
        digest.width = width_;
        digest.height = height_;
        digest.channels = bpp_;
        digest.canonicalPixelsSha256 = canonicalPixelsHasher_.finalize();
        digest.artifactSha256 = artifactWithIend.finalize();
        digest.phash64 = ph.phash64;
        digest.dhash64 = ph.dhash64;
        digest.isccStyleVisualId = isccStyleVisualId(ph.phash64, ph.dhash64);

        std::string envelopeJson;
        if (provenance_.signCallback) {
            envelopeJson = provenance_.signCallback(digest);
        }

        if (!envelopeJson.empty()) {
            if (envelopeJson.size() > kMaxAncillaryChunkBytes) {
                failed_ = true;
                return FormatStatus::fail(FormatError::LimitExceeded, "Enveloppe esQp trop volumineuse");
            }
            if (!writeChunk("esQp", envelopeJson.data(), envelopeJson.size(), false)) {
                failed_ = true;
                return FormatStatus::fail(FormatError::IoError, "Échec d'écriture du bloc esQp");
            }
        }

        if (provenance_.embedXmp) {
            const std::string xmp = provenance_.xmpCallback
                ? provenance_.xmpCallback(digest, envelopeJson)
                : buildMinimalXmpPacket(digest, envelopeJson);
            if (!xmp.empty()) {
                static constexpr char kXmpHeader[22] = {
                    'X', 'M', 'L', ':', 'c', 'o', 'm', '.', 'a', 'd', 'o', 'b', 'e', '.', 'x', 'm', 'p', '\0',
                    0, 0, 0, 0
                };
                std::vector<std::uint8_t> itxt;
                itxt.reserve(sizeof(kXmpHeader) + xmp.size());
                itxt.insert(itxt.end(), kXmpHeader, kXmpHeader + sizeof(kXmpHeader));
                itxt.insert(itxt.end(), xmp.begin(), xmp.end());
                if (itxt.size() > kMaxAncillaryChunkBytes) {
                    failed_ = true;
                    return FormatStatus::fail(FormatError::LimitExceeded, "Bloc XMP trop volumineux");
                }
                if (!writeChunk("iTXt", itxt.data(), itxt.size(), false)) {
                    failed_ = true;
                    return FormatStatus::fail(FormatError::IoError, "Échec d'écriture du bloc iTXt XMP");
                }
            }
        }
    }

    if (!writeChunk("IEND", nullptr, 0, false)) {
        failed_ = true;
        return FormatStatus::fail(FormatError::IoError, "Échec d'écriture IEND");
    }
    finished_ = true;
    return FormatStatus::success();
}

// --- PngStreamReader ----------------------------------------------------------------------------

PngStreamReader::~PngStreamReader() {
    if (zInit_) {
        inflateEnd(&z_);
        zInit_ = false;
    }
}

FormatStatus PngStreamReader::readExactAndCrc(void* dst, std::size_t size, std::uint32_t& crc, bool hashArtifact) {
    if (!src_->readExact(dst, size)) {
        return FormatStatus::fail(FormatError::Corrupted, "Fin de fichier PNG prématurée");
    }
    crc = crc32Update(crc, dst, size);
    if (observer_ && hashArtifact && size > 0) {
        observer_->onArtifactBytes(dst, size);
    }
    return FormatStatus::success();
}

FormatStatus PngStreamReader::readChunkHeader(std::uint32_t& outLen, char outType[4], std::uint8_t outHdr[8]) {
    if (!src_->readExact(outHdr, 8u)) {
        return FormatStatus::fail(FormatError::Corrupted, "En-tête de bloc PNG tronqué");
    }
    outLen = readBe32(outHdr);
    std::memcpy(outType, outHdr + 4, 4);
    if (outLen > 0x7FFFFFFFu) {
        return FormatStatus::fail(FormatError::Corrupted, "Taille de bloc PNG hors norme");
    }
    return FormatStatus::success();
}

FormatStatus PngStreamReader::skipAndVerifyChunk(const char type[4], std::uint32_t len, std::uint32_t initCrc,
                                                 const std::uint8_t hdr[8]) {
    if (len > kMaxAncillaryChunkBytes) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Bloc PNG trop volumineux");
    }

    if (observer_ && isInspectableChunkType(type)) {
        std::vector<std::uint8_t> payload(len);
        std::uint32_t crc = initCrc;
        if (len > 0) {
            FormatStatus st = readExactAndCrc(payload.data(), len, crc, false);
            if (!st.ok) return st;
        }
        std::uint8_t crcBuf[4]{};
        if (!src_->readExact(crcBuf, 4)) {
            return FormatStatus::fail(FormatError::Corrupted, "CRC de bloc PNG tronqué");
        }
        if (readBe32(crcBuf) != crc) {
            return FormatStatus::fail(FormatError::Corrupted, "CRC de bloc PNG invalide");
        }
        return observer_->onInspectableChunk(type, hdr, payload, crcBuf);
    }

    if (observer_) {
        observer_->onArtifactBytes(hdr, 8u);
    }
    std::array<std::uint8_t, 4096> scratch{};
    std::uint32_t crc = initCrc;
    std::uint32_t rem = len;
    while (rem > 0) {
        const std::size_t n = std::min<std::size_t>(rem, scratch.size());
        FormatStatus st = readExactAndCrc(scratch.data(), n, crc, true);
        if (!st.ok) return st;
        rem -= static_cast<std::uint32_t>(n);
    }
    std::uint8_t crcBuf[4]{};
    if (!src_->readExact(crcBuf, 4)) {
        return FormatStatus::fail(FormatError::Corrupted, "CRC de bloc PNG tronqué");
    }
    if (readBe32(crcBuf) != crc) {
        return FormatStatus::fail(FormatError::Corrupted, "CRC de bloc PNG invalide");
    }
    if (observer_) {
        observer_->onArtifactBytes(crcBuf, 4u);
    }
    return FormatStatus::success();
}

FormatStatus PngStreamReader::begin(SequentialSource& src) {
    if (zInit_) {
        inflateEnd(&z_);
        zInit_ = false;
    }

    src_ = &src;
    width_ = 0;
    height_ = 0;
    rowsRead_ = 0;
    hasPlte_ = false;
    hasTrns_ = false;
    palette_.clear();
    trns_.clear();
    idatRemaining_ = 0;
    idatCrc_ = 0;
    reachedIend_ = false;
    zStreamEnd_ = false;

    std::uint8_t sig[8]{};
    if (!src_->readExact(sig, sizeof(sig)) || std::memcmp(sig, kPngSignature, sizeof(sig)) != 0) {
        return FormatStatus::fail(FormatError::Corrupted, "Signature PNG invalide");
    }
    if (observer_) {
        observer_->onArtifactBytes(sig, sizeof(sig));
    }

    std::uint32_t len = 0;
    char type[4]{};
    std::uint8_t hdr[8]{};
    FormatStatus st = readChunkHeader(len, type, hdr);
    if (!st.ok) return st;
    if (std::memcmp(type, "IHDR", 4) != 0 || len != 13) {
        return FormatStatus::fail(FormatError::Corrupted, "Bloc IHDR manquant ou invalide");
    }
    if (observer_) {
        observer_->onArtifactBytes(hdr, 8u);
    }

    std::uint8_t ihdr[13]{};
    std::uint32_t crc = crc32Update(0u, type, 4);
    st = readExactAndCrc(ihdr, sizeof(ihdr), crc, true);
    if (!st.ok) return st;
    std::uint8_t crcBuf[4]{};
    if (!src_->readExact(crcBuf, 4) || readBe32(crcBuf) != crc) {
        return FormatStatus::fail(FormatError::Corrupted, "CRC IHDR invalide");
    }
    if (observer_) {
        observer_->onArtifactBytes(crcBuf, 4u);
    }

    const std::uint32_t w = readBe32(ihdr);
    const std::uint32_t h = readBe32(ihdr + 4);
    if (w == 0 || h == 0 || w > kMaxImageDimension || h > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::LimitExceeded, "Dimensions PNG hors limites");
    }
    width_ = static_cast<int>(w);
    height_ = static_cast<int>(h);
    if (observer_) {
        st = observer_->onHeaderParsed(width_, height_);
        if (!st.ok) return st;
    }

    bitDepth_ = ihdr[8];
    colorType_ = ihdr[9];
    const std::uint8_t compMethod = ihdr[10];
    const std::uint8_t filterMethod = ihdr[11];
    const std::uint8_t interlace = ihdr[12];

    if (compMethod != 0 || filterMethod != 0) {
        return FormatStatus::fail(FormatError::Unsupported, "Méthode de compression ou filtre PNG non pris en charge");
    }
    if (interlace != 0) {
        return FormatStatus::fail(FormatError::Unsupported, "Entrelacement PNG Adam7 non pris en charge");
    }

    bool validFormat = false;
    switch (colorType_) {
    case 0:
        channels_ = 1;
        validFormat = (bitDepth_ == 1 || bitDepth_ == 2 || bitDepth_ == 4 || bitDepth_ == 8 || bitDepth_ == 16);
        break;
    case 2:
        channels_ = 3;
        validFormat = (bitDepth_ == 8 || bitDepth_ == 16);
        break;
    case 3:
        channels_ = 1;
        validFormat = (bitDepth_ == 1 || bitDepth_ == 2 || bitDepth_ == 4 || bitDepth_ == 8);
        break;
    case 4:
        channels_ = 2;
        validFormat = (bitDepth_ == 8 || bitDepth_ == 16);
        break;
    case 6:
        channels_ = 4;
        validFormat = (bitDepth_ == 8 || bitDepth_ == 16);
        break;
    default:
        validFormat = false;
        break;
    }
    if (!validFormat) {
        return FormatStatus::fail(FormatError::Unsupported, "Type de couleur ou profondeur PNG non pris en charge");
    }

    const std::uint64_t bitsPerPixel = static_cast<std::uint64_t>(channels_) * bitDepth_;
    const std::uint64_t rowBits = static_cast<std::uint64_t>(width_) * bitsPerPixel;
    rawRowBytes_ = static_cast<std::size_t>((rowBits + 7u) / 8u);
    filterBpp_ = static_cast<std::uint8_t>(std::max<std::uint64_t>(1u, bitsPerPixel / 8u));

    // Parcourt les blocs jusqu'au premier IDAT
    bool foundIdat = false;
    while (!foundIdat) {
        st = readChunkHeader(len, type, hdr);
        if (!st.ok) return st;
        std::uint32_t chunkCrc = crc32Update(0u, type, 4);

        if (std::memcmp(type, "IDAT", 4) == 0) {
            if (observer_) {
                observer_->onArtifactBytes(hdr, 8u);
            }
            idatRemaining_ = len;
            idatCrc_ = chunkCrc;
            foundIdat = true;
            break;
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            if (hasPlte_ || len == 0 || len > 768 || (len % 3) != 0) {
                return FormatStatus::fail(FormatError::Corrupted, "Palette PNG invalide");
            }
            if (observer_) {
                observer_->onArtifactBytes(hdr, 8u);
            }
            palette_.resize(len);
            st = readExactAndCrc(palette_.data(), len, chunkCrc, true);
            if (!st.ok) return st;
            if (!src_->readExact(crcBuf, 4) || readBe32(crcBuf) != chunkCrc) {
                return FormatStatus::fail(FormatError::Corrupted, "CRC PLTE invalide");
            }
            if (observer_) {
                observer_->onArtifactBytes(crcBuf, 4u);
            }
            hasPlte_ = true;
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            if (hasTrns_ || len > 256) {
                return FormatStatus::fail(FormatError::Corrupted, "Bloc tRNS invalide");
            }
            if ((colorType_ == 0 && len != 2) ||
                (colorType_ == 2 && len != 6) ||
                (colorType_ == 3 && (!hasPlte_ || len > palette_.size() / 3)) ||
                (colorType_ == 4 || colorType_ == 6)) {
                return FormatStatus::fail(FormatError::Corrupted, "Bloc tRNS incohérent");
            }
            if (observer_) {
                observer_->onArtifactBytes(hdr, 8u);
            }
            trns_.resize(len);
            if (len > 0) {
                st = readExactAndCrc(trns_.data(), len, chunkCrc, true);
                if (!st.ok) return st;
            }
            if (!src_->readExact(crcBuf, 4) || readBe32(crcBuf) != chunkCrc) {
                return FormatStatus::fail(FormatError::Corrupted, "CRC tRNS invalide");
            }
            if (observer_) {
                observer_->onArtifactBytes(crcBuf, 4u);
            }
            hasTrns_ = true;
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            return FormatStatus::fail(FormatError::Corrupted, "Image PNG sans données IDAT");
        } else {
            if ((static_cast<std::uint8_t>(type[0]) & 0x20u) == 0u) {
                return FormatStatus::fail(FormatError::Unsupported, "Bloc critique PNG inconnu");
            }
            st = skipAndVerifyChunk(type, len, chunkCrc, hdr);
            if (!st.ok) return st;
        }
    }

    if (colorType_ == 3 && !hasPlte_) {
        return FormatStatus::fail(FormatError::Corrupted, "PNG indexé sans palette PLTE");
    }

    std::memset(&z_, 0, sizeof(z_));
    if (inflateInit(&z_) != Z_OK) {
        return FormatStatus::fail(FormatError::MemoryLimit, "Échec d'initialisation zlib inflate");
    }
    zInit_ = true;

    inBuf_.resize(kIoChunkSize);
    rawRow_.assign(rawRowBytes_, 0);
    prevRawRow_.assign(rawRowBytes_, 0);

    return FormatStatus::success();
}

FormatStatus PngStreamReader::advanceToNextIdat() {
    // Vérifie le CRC du bloc IDAT qui vient de se terminer
    std::uint8_t crcBuf[4]{};
    if (!src_->readExact(crcBuf, 4) || readBe32(crcBuf) != idatCrc_) {
        return FormatStatus::fail(FormatError::Corrupted, "CRC IDAT invalide");
    }
    if (observer_) {
        observer_->onArtifactBytes(crcBuf, 4u);
    }

    while (true) {
        std::uint32_t len = 0;
        char type[4]{};
        std::uint8_t hdr[8]{};
        FormatStatus st = readChunkHeader(len, type, hdr);
        if (!st.ok) return st;
        std::uint32_t chunkCrc = crc32Update(0u, type, 4);
        if (std::memcmp(type, "IDAT", 4) == 0) {
            if (observer_) {
                observer_->onArtifactBytes(hdr, 8u);
            }
            idatRemaining_ = len;
            idatCrc_ = chunkCrc;
            return FormatStatus::success();
        }
        if (std::memcmp(type, "IEND", 4) == 0) {
            if (len != 0) {
                return FormatStatus::fail(FormatError::Corrupted, "Bloc IEND non vide");
            }
            if (!src_->readExact(crcBuf, 4) || readBe32(crcBuf) != chunkCrc) {
                return FormatStatus::fail(FormatError::Corrupted, "CRC IEND invalide");
            }
            if (observer_) {
                observer_->onArtifactBytes(hdr, 8u);
                observer_->onArtifactBytes(crcBuf, 4u);
            }
            reachedIend_ = true;
            return FormatStatus::success();
        }
        if ((static_cast<std::uint8_t>(type[0]) & 0x20u) == 0u) {
            return FormatStatus::fail(FormatError::Corrupted, "Bloc critique inattendu après IDAT");
        }
        st = skipAndVerifyChunk(type, len, chunkCrc, hdr);
        if (!st.ok) return st;
    }
}

FormatStatus PngStreamReader::inflateExact(void* dst, std::size_t size) {
    if (size == 0) {
        return FormatStatus::success();
    }
    z_.next_out = static_cast<Bytef*>(dst);
    z_.avail_out = static_cast<uInt>(size);

    while (z_.avail_out > 0) {
        if (z_.avail_in == 0) {
            while (idatRemaining_ == 0) {
                if (reachedIend_) {
                    return FormatStatus::fail(FormatError::Corrupted, "Flux IDAT tronqué");
                }
                FormatStatus st = advanceToNextIdat();
                if (!st.ok) return st;
                if (reachedIend_ && idatRemaining_ == 0) {
                    return FormatStatus::fail(FormatError::Corrupted, "Données image PNG incomplètes");
                }
            }
            const std::size_t toRead = std::min<std::size_t>(idatRemaining_, inBuf_.size());
            FormatStatus st = readExactAndCrc(inBuf_.data(), toRead, idatCrc_, true);
            if (!st.ok) return st;
            idatRemaining_ -= static_cast<std::uint32_t>(toRead);
            z_.next_in = inBuf_.data();
            z_.avail_in = static_cast<uInt>(toRead);
        }

        const int rc = inflate(&z_, Z_NO_FLUSH);
        if (rc == Z_STREAM_END) {
            zStreamEnd_ = true;
            if (z_.avail_out > 0) {
                return FormatStatus::fail(FormatError::Corrupted, "Flux zlib PNG terminé trop tôt");
            }
            break;
        }
        if (rc != Z_OK) {
            return FormatStatus::fail(FormatError::Corrupted, "Flux zlib PNG corrompu");
        }
    }
    return FormatStatus::success();
}

FormatStatus PngStreamReader::decodeRowToRgba8(std::uint8_t* outRgba8) {
    const std::uint8_t* src = rawRow_.data();
    if (colorType_ == 6) {
        if (bitDepth_ == 8) {
            std::memcpy(outRgba8, src, static_cast<std::size_t>(width_) * 4u);
        } else {
            for (int x = 0; x < width_; ++x) {
                outRgba8[x * 4 + 0] = src[x * 8 + 0];
                outRgba8[x * 4 + 1] = src[x * 8 + 2];
                outRgba8[x * 4 + 2] = src[x * 8 + 4];
                outRgba8[x * 4 + 3] = src[x * 8 + 6];
            }
        }
        return FormatStatus::success();
    }

    if (colorType_ == 2) {
        const std::uint16_t keyR = hasTrns_ ? readBe16(trns_.data() + 0) : 0;
        const std::uint16_t keyG = hasTrns_ ? readBe16(trns_.data() + 2) : 0;
        const std::uint16_t keyB = hasTrns_ ? readBe16(trns_.data() + 4) : 0;
        if (bitDepth_ == 8) {
            for (int x = 0; x < width_; ++x) {
                const std::uint8_t r = src[x * 3 + 0];
                const std::uint8_t g = src[x * 3 + 1];
                const std::uint8_t b = src[x * 3 + 2];
                const bool trans = hasTrns_ && r == keyR && g == keyG && b == keyB;
                outRgba8[x * 4 + 0] = r;
                outRgba8[x * 4 + 1] = g;
                outRgba8[x * 4 + 2] = b;
                outRgba8[x * 4 + 3] = trans ? 0 : 255;
            }
        } else {
            for (int x = 0; x < width_; ++x) {
                const std::uint16_t r16 = readBe16(src + x * 6 + 0);
                const std::uint16_t g16 = readBe16(src + x * 6 + 2);
                const std::uint16_t b16 = readBe16(src + x * 6 + 4);
                const bool trans = hasTrns_ && r16 == keyR && g16 == keyG && b16 == keyB;
                outRgba8[x * 4 + 0] = static_cast<std::uint8_t>(r16 >> 8);
                outRgba8[x * 4 + 1] = static_cast<std::uint8_t>(g16 >> 8);
                outRgba8[x * 4 + 2] = static_cast<std::uint8_t>(b16 >> 8);
                outRgba8[x * 4 + 3] = trans ? 0 : 255;
            }
        }
        return FormatStatus::success();
    }

    if (colorType_ == 4) {
        if (bitDepth_ == 8) {
            for (int x = 0; x < width_; ++x) {
                const std::uint8_t g = src[x * 2 + 0];
                outRgba8[x * 4 + 0] = g;
                outRgba8[x * 4 + 1] = g;
                outRgba8[x * 4 + 2] = g;
                outRgba8[x * 4 + 3] = src[x * 2 + 1];
            }
        } else {
            for (int x = 0; x < width_; ++x) {
                const std::uint8_t g = src[x * 4 + 0];
                outRgba8[x * 4 + 0] = g;
                outRgba8[x * 4 + 1] = g;
                outRgba8[x * 4 + 2] = g;
                outRgba8[x * 4 + 3] = src[x * 4 + 2];
            }
        }
        return FormatStatus::success();
    }

    if (colorType_ == 0) {
        const std::uint16_t keyG = hasTrns_ ? readBe16(trns_.data()) : 0;
        if (bitDepth_ == 16) {
            for (int x = 0; x < width_; ++x) {
                const std::uint16_t g16 = readBe16(src + x * 2);
                const std::uint8_t g = static_cast<std::uint8_t>(g16 >> 8);
                const bool trans = hasTrns_ && g16 == keyG;
                outRgba8[x * 4 + 0] = g;
                outRgba8[x * 4 + 1] = g;
                outRgba8[x * 4 + 2] = g;
                outRgba8[x * 4 + 3] = trans ? 0 : 255;
            }
        } else if (bitDepth_ == 8) {
            for (int x = 0; x < width_; ++x) {
                const std::uint8_t g = src[x];
                const bool trans = hasTrns_ && g == keyG;
                outRgba8[x * 4 + 0] = g;
                outRgba8[x * 4 + 1] = g;
                outRgba8[x * 4 + 2] = g;
                outRgba8[x * 4 + 3] = trans ? 0 : 255;
            }
        } else {
            const int ppb = 8 / bitDepth_;
            const std::uint8_t mask = static_cast<std::uint8_t>((1u << bitDepth_) - 1u);
            const std::uint8_t maxVal = mask;
            for (int x = 0; x < width_; ++x) {
                const std::uint8_t byte = src[x / ppb];
                const int shift = (ppb - 1 - (x % ppb)) * bitDepth_;
                const std::uint8_t sample = static_cast<std::uint8_t>((byte >> shift) & mask);
                const std::uint8_t g = static_cast<std::uint8_t>((static_cast<int>(sample) * 255 + maxVal / 2) / maxVal);
                const bool trans = hasTrns_ && sample == keyG;
                outRgba8[x * 4 + 0] = g;
                outRgba8[x * 4 + 1] = g;
                outRgba8[x * 4 + 2] = g;
                outRgba8[x * 4 + 3] = trans ? 0 : 255;
            }
        }
        return FormatStatus::success();
    }

    // colorType_ == 3 (Indexé)
    const std::size_t palEntries = palette_.size() / 3u;
    const int ppb = 8 / bitDepth_;
    const std::uint8_t mask = static_cast<std::uint8_t>((1u << bitDepth_) - 1u);
    for (int x = 0; x < width_; ++x) {
        std::uint8_t idx = 0;
        if (bitDepth_ == 8) {
            idx = src[x];
        } else {
            const std::uint8_t byte = src[x / ppb];
            const int shift = (ppb - 1 - (x % ppb)) * bitDepth_;
            idx = static_cast<std::uint8_t>((byte >> shift) & mask);
        }
        if (idx >= palEntries) {
            return FormatStatus::fail(FormatError::Corrupted, "Indice de palette PNG hors bornes");
        }
        outRgba8[x * 4 + 0] = palette_[static_cast<std::size_t>(idx) * 3u + 0];
        outRgba8[x * 4 + 1] = palette_[static_cast<std::size_t>(idx) * 3u + 1];
        outRgba8[x * 4 + 2] = palette_[static_cast<std::size_t>(idx) * 3u + 2];
        outRgba8[x * 4 + 3] = (hasTrns_ && idx < trns_.size()) ? trns_[idx] : 255;
    }
    return FormatStatus::success();
}

FormatStatus PngStreamReader::readRow(std::uint8_t* outRgba8) {
    if (!zInit_ || !outRgba8) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Lecteur PNG non initialisé");
    }
    if (rowsRead_ >= height_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Toutes les lignes PNG ont déjà été lues");
    }

    std::uint8_t filterType = 0;
    FormatStatus st = inflateExact(&filterType, 1);
    if (!st.ok) return st;
    if (filterType > 4) {
        return FormatStatus::fail(FormatError::Corrupted, "Type de filtre PNG invalide");
    }

    st = inflateExact(rawRow_.data(), rawRowBytes_);
    if (!st.ok) return st;

    const int bpp = filterBpp_;
    const std::uint8_t* prev = prevRawRow_.data();
    std::uint8_t* cur = rawRow_.data();

    switch (filterType) {
    case 0:
        break;
    case 1:
        for (std::size_t i = bpp; i < rawRowBytes_; ++i) {
            cur[i] = static_cast<std::uint8_t>(cur[i] + cur[i - bpp]);
        }
        break;
    case 2:
        for (std::size_t i = 0; i < rawRowBytes_; ++i) {
            cur[i] = static_cast<std::uint8_t>(cur[i] + prev[i]);
        }
        break;
    case 3:
        for (std::size_t i = 0; i < rawRowBytes_; ++i) {
            const std::uint8_t a = (i >= static_cast<std::size_t>(bpp)) ? cur[i - bpp] : 0;
            const std::uint8_t b = prev[i];
            cur[i] = static_cast<std::uint8_t>(cur[i] + ((static_cast<int>(a) + static_cast<int>(b)) >> 1));
        }
        break;
    case 4:
        for (std::size_t i = 0; i < rawRowBytes_; ++i) {
            const std::uint8_t a = (i >= static_cast<std::size_t>(bpp)) ? cur[i - bpp] : 0;
            const std::uint8_t b = prev[i];
            const std::uint8_t c = (i >= static_cast<std::size_t>(bpp)) ? prev[i - bpp] : 0;
            cur[i] = static_cast<std::uint8_t>(cur[i] + paethPredictor(a, b, c));
        }
        break;
    default:
        break;
    }

    st = decodeRowToRgba8(outRgba8);
    if (!st.ok) return st;

    std::memcpy(prevRawRow_.data(), rawRow_.data(), rawRowBytes_);
    ++rowsRead_;
    return FormatStatus::success();
}

FormatStatus PngStreamReader::finish() {
    if (!zInit_) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Lecteur PNG non initialisé");
    }
    if (rowsRead_ != height_) {
        return FormatStatus::fail(FormatError::Corrupted, "Nombre de lignes PNG lu incomplet");
    }

    std::array<std::uint8_t, 64> extra{};
    while (!zStreamEnd_) {
        if (z_.avail_in == 0) {
            while (idatRemaining_ == 0 && !reachedIend_) {
                FormatStatus st = advanceToNextIdat();
                if (!st.ok) return st;
            }
            if (idatRemaining_ > 0) {
                const std::size_t toRead = std::min<std::size_t>(idatRemaining_, inBuf_.size());
                FormatStatus st = readExactAndCrc(inBuf_.data(), toRead, idatCrc_, true);
                if (!st.ok) return st;
                idatRemaining_ -= static_cast<std::uint32_t>(toRead);
                z_.next_in = inBuf_.data();
                z_.avail_in = static_cast<uInt>(toRead);
            } else if (reachedIend_) {
                return FormatStatus::fail(FormatError::Corrupted, "Flux zlib PNG non terminé avant IEND");
            }
        }
        z_.next_out = extra.data();
        z_.avail_out = static_cast<uInt>(extra.size());
        const int rc = inflate(&z_, Z_NO_FLUSH);
        if (z_.avail_out < extra.size()) {
            return FormatStatus::fail(FormatError::Corrupted, "Données décompressées excédentaires dans le PNG");
        }
        if (rc == Z_STREAM_END) {
            zStreamEnd_ = true;
            break;
        }
        if (rc != Z_OK) {
            return FormatStatus::fail(FormatError::Corrupted, "Fin de flux zlib PNG corrompue");
        }
    }

    while (!reachedIend_) {
        if (idatRemaining_ > 0) {
            std::array<std::uint8_t, 256> discard{};
            while (idatRemaining_ > 0) {
                const std::size_t n = std::min<std::size_t>(idatRemaining_, discard.size());
                FormatStatus st = readExactAndCrc(discard.data(), n, idatCrc_, true);
                if (!st.ok) return st;
                idatRemaining_ -= static_cast<std::uint32_t>(n);
            }
        }
        FormatStatus st = advanceToNextIdat();
        if (!st.ok) return st;
    }

    inflateEnd(&z_);
    zInit_ = false;
    return FormatStatus::success();
}

// --- Helpers haut niveau et inspection ----------------------------------------------------------

FormatStatus exportPng(TileSource& src, ByteSink& sink, bool withAlpha,
                       const PngProvenanceOptions* provenance) {
    const int width = src.width();
    const int height = src.height();
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint32_t>(width) > kMaxImageDimension ||
        static_cast<std::uint32_t>(height) > kMaxImageDimension) {
        return FormatStatus::fail(FormatError::InvalidArgument, "Dimensions TileSource invalides");
    }

    PngStreamWriter writer;
    FormatStatus st = writer.begin(width, height, sink, withAlpha, provenance);
    if (!st.ok) return st;

    const int tilesX = (width + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);
    const int tilesY = (height + static_cast<int>(kTileHeight) - 1) / static_cast<int>(kTileHeight);
    const std::size_t outChannels = withAlpha ? 4u : 3u;

    std::vector<std::uint8_t> tileRowBuf(static_cast<std::size_t>(tilesX) * kTileBytes);
    std::vector<std::uint8_t> scanline(static_cast<std::size_t>(width) * outChannels);

    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            std::uint8_t* tilePtr = tileRowBuf.data() + static_cast<std::size_t>(tx) * kTileBytes;
            if (!src.readTile(tx, ty, tilePtr)) {
                return FormatStatus::fail(FormatError::IoError, "Échec de lecture de tuile source");
            }
        }

        const int rowsInTile = std::min(static_cast<int>(kTileHeight), height - ty * static_cast<int>(kTileHeight));
        for (int ly = 0; ly < rowsInTile; ++ly) {
            for (int tx = 0; tx < tilesX; ++tx) {
                const std::uint8_t* tileRow = tileRowBuf.data() +
                    static_cast<std::size_t>(tx) * kTileBytes +
                    static_cast<std::size_t>(ly) * kTileWidth * kTileChannels;
                const int xStart = tx * static_cast<int>(kTileWidth);
                const int cols = std::min(static_cast<int>(kTileWidth), width - xStart);
                for (int lx = 0; lx < cols; ++lx) {
                    const std::uint8_t* p = tileRow + static_cast<std::size_t>(lx) * 4u;
                    std::uint8_t* dst = scanline.data() + static_cast<std::size_t>(xStart + lx) * outChannels;
                    if (withAlpha) {
                        premulToStraight(p, dst);
                    } else {
                        std::uint8_t r = 0, g = 0, b = 0;
                        flattenPremulOnRgb(p, kDefaultPaperRgb, r, g, b);
                        dst[0] = r;
                        dst[1] = g;
                        dst[2] = b;
                    }
                }
            }
            st = writer.writeRow(scanline.data());
            if (!st.ok) return st;
        }
    }

    return writer.finish();
}

FormatStatus importPng(SequentialSource& src, TileSink& sink, int& outWidth, int& outHeight) {
    PngStreamReader reader;
    FormatStatus st = reader.begin(src);
    if (!st.ok) return st;

    const int width = reader.width();
    const int height = reader.height();
    outWidth = width;
    outHeight = height;

    const int tilesX = (width + static_cast<int>(kTileWidth) - 1) / static_cast<int>(kTileWidth);
    const int tilesY = (height + static_cast<int>(kTileHeight) - 1) / static_cast<int>(kTileHeight);

    std::vector<std::uint8_t> tileRowBuf(static_cast<std::size_t>(tilesX) * kTileBytes, 0);
    std::vector<std::uint8_t> scanline(static_cast<std::size_t>(width) * 4u);

    for (int ty = 0; ty < tilesY; ++ty) {
        std::fill(tileRowBuf.begin(), tileRowBuf.end(), std::uint8_t{0});
        const int rowsInTile = std::min(static_cast<int>(kTileHeight), height - ty * static_cast<int>(kTileHeight));
        for (int ly = 0; ly < rowsInTile; ++ly) {
            st = reader.readRow(scanline.data());
            if (!st.ok) return st;

            for (int tx = 0; tx < tilesX; ++tx) {
                std::uint8_t* tileRow = tileRowBuf.data() +
                    static_cast<std::size_t>(tx) * kTileBytes +
                    static_cast<std::size_t>(ly) * kTileWidth * kTileChannels;
                const int xStart = tx * static_cast<int>(kTileWidth);
                const int cols = std::min(static_cast<int>(kTileWidth), width - xStart);
                for (int lx = 0; lx < cols; ++lx) {
                    const std::uint8_t* p = scanline.data() + static_cast<std::size_t>(xStart + lx) * 4u;
                    straightToPremul(p, tileRow + static_cast<std::size_t>(lx) * 4u);
                }
            }
        }
        for (int tx = 0; tx < tilesX; ++tx) {
            sink.writeTile(tx, ty, tileRowBuf.data() + static_cast<std::size_t>(tx) * kTileBytes);
        }
    }

    return reader.finish();
}

PngProvenanceInspection inspectPngStream(SequentialSource& src) {
    PngProvenanceInspection out;
    PngInspectionObserver observer(out);
    PngStreamReader reader;
    reader.setChunkObserver(&observer);

    FormatStatus st = reader.begin(src);
    if (!st.ok) {
        out.status = std::move(st);
        return out;
    }

    const int width = reader.width();
    const int height = reader.height();
    const int channels = (reader.colorType() == 2 && !reader.hasTrns()) ? 3 : 4;
    out.width = width;
    out.height = height;
    out.channels = channels;

    Sha256 pixelsHasher;
    pixelsHasher.update(kDomainPixels, sizeof(kDomainPixels));
    pixelsHasher.updateU32Le(static_cast<std::uint32_t>(width));
    pixelsHasher.updateU32Le(static_cast<std::uint32_t>(height));
    pixelsHasher.updateU8(static_cast<std::uint8_t>(channels));

    PerceptualHashAccumulator phashAcc;
    if (!phashAcc.begin(width, height, channels)) {
        out.status = FormatStatus::fail(FormatError::InvalidArgument, "Dimensions PNG hors bornes");
        return out;
    }

    std::vector<std::uint8_t> rgbaRow(static_cast<std::size_t>(width) * 4u);
    std::vector<std::uint8_t> rgbRow(channels == 3 ? static_cast<std::size_t>(width) * 3u : 0u);

    for (int y = 0; y < height; ++y) {
        st = reader.readRow(rgbaRow.data());
        if (!st.ok) {
            out.status = std::move(st);
            return out;
        }
        const std::uint8_t* rowPtr = rgbaRow.data();
        std::size_t rowBytes = rgbaRow.size();
        if (channels == 3) {
            for (int x = 0; x < width; ++x) {
                rgbRow[static_cast<std::size_t>(x) * 3u + 0u] = rgbaRow[static_cast<std::size_t>(x) * 4u + 0u];
                rgbRow[static_cast<std::size_t>(x) * 3u + 1u] = rgbaRow[static_cast<std::size_t>(x) * 4u + 1u];
                rgbRow[static_cast<std::size_t>(x) * 3u + 2u] = rgbaRow[static_cast<std::size_t>(x) * 4u + 2u];
            }
            rowPtr = rgbRow.data();
            rowBytes = rgbRow.size();
        }
        pixelsHasher.update(rowPtr, rowBytes);
        if (!phashAcc.addRow(rowPtr)) {
            out.status = FormatStatus::fail(FormatError::Corrupted, "Erreur PerceptualHash à la lecture PNG");
            return out;
        }
    }

    st = reader.finish();
    if (!st.ok) {
        out.status = std::move(st);
        return out;
    }

    std::uint8_t trailing = 0;
    if (src.read(&trailing, 1u) != 0u || src.hasError()) {
        out.status = FormatStatus::fail(FormatError::Corrupted, "Données excédentaires après IEND");
        return out;
    }

    PerceptualHashes ph{};
    if (!phashAcc.finalize(ph)) {
        out.status = FormatStatus::fail(FormatError::Corrupted, "Finalisation PerceptualHash impossible");
        return out;
    }

    out.canonicalPixelsSha256 = pixelsHasher.finalize();
    out.artifactSha256 = observer.finalizeArtifact();
    out.phash64 = ph.phash64;
    out.dhash64 = ph.dhash64;
    out.isccStyleVisualId = isccStyleVisualId(ph.phash64, ph.dhash64);
    out.status = FormatStatus::success();
    return out;
}

PngProvenanceInspection inspectPngProvenance(const std::string& path) {
    FileByteSource src(path);
    if (!src.isOpen()) {
        PngProvenanceInspection out;
        out.status = FormatStatus::fail(FormatError::IoError, "Impossible d'ouvrir le fichier PNG");
        return out;
    }
    return inspectPngStream(src);
}

PngProvenanceInspection inspectPngProvenance(const std::uint8_t* data, std::size_t size) {
    if (!data && size > 0) {
        PngProvenanceInspection out;
        out.status = FormatStatus::fail(FormatError::InvalidArgument, "Tampon PNG nul");
        return out;
    }
    MemoryByteSource src(data, size);
    return inspectPngStream(src);
}

} // namespace esquisse::formats
