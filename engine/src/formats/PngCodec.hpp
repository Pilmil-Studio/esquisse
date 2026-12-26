#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <zlib.h>

#include "doc/sha256.hpp"
#include "formats/FormatTypes.hpp"
#include "formats/PerceptualHash.hpp"

namespace esquisse::formats {

/// Séparateur de domaine exact pour l'empreinte canonique des pixels (19 octets, nul inclus).
inline constexpr char kDomainPixels[19] = "ESQUISSE-PIXELS-V1";

/// Résumé cryptographique et perceptuel calculé en une passe lors de l'export PNG.
struct PngProvenanceDigest {
    int width = 0;
    int height = 0;
    int channels = 0;
    Digest256 canonicalPixelsSha256{};
    Digest256 artifactSha256{};
    std::uint64_t phash64 = 0;
    std::uint64_t dhash64 = 0;
    std::string isccStyleVisualId;
};

/// Options d'embarquement de preuve de provenance dans un export PNG.
struct PngProvenanceOptions {
    bool enabled = false;
    bool embedXmp = false;
    /// Appelé une seule fois juste avant IEND. Retourne l'UTF-8 de `proof_envelope.json`
    /// à écrire dans le chunk `esQp` (ou chaîne vide pour ne pas écrire `esQp`).
    std::function<std::string(const PngProvenanceDigest&)> signCallback;
    /// Optionnel : si vide et `embedXmp == true`, utilise le générateur XMP minimal intégré.
    std::function<std::string(const PngProvenanceDigest&, const std::string& envelopeJson)> xmpCallback;
};

/// Résultat d'inspection et de vérification structurelle d'un PNG signé ou nu.
struct PngProvenanceInspection {
    FormatStatus status;
    int width = 0;
    int height = 0;
    int channels = 0;
    Digest256 canonicalPixelsSha256{};
    Digest256 artifactSha256{};
    std::uint64_t phash64 = 0;
    std::uint64_t dhash64 = 0;
    std::string isccStyleVisualId;
    bool hasEsQp = false;
    std::string esQpJson;
    bool hasXmp = false;
    std::string xmpXml;
};

/// Écrivain PNG en flux ligne par ligne (8 bits, RGB ou RGBA non prémultiplié, filtre adaptatif).
class PngStreamWriter {
public:
    PngStreamWriter() = default;
    ~PngStreamWriter();

    PngStreamWriter(const PngStreamWriter&) = delete;
    PngStreamWriter& operator=(const PngStreamWriter&) = delete;

    /// Démarre l'écriture d'un PNG (en-tête + flux zlib).
    FormatStatus begin(int width, int height, ByteSink& sink, bool withAlpha = true,
                       const PngProvenanceOptions* provenance = nullptr);

    /// Écrit une ligne de pixels (width * (withAlpha ? 4 : 3) octets non prémultipliés).
    FormatStatus writeRow(const std::uint8_t* rowPixels);

    /// Finalise le flux zlib, écrit les chunks de provenance éventuels et le bloc IEND.
    FormatStatus finish();

private:
    FormatStatus flushDeflate(int flushMode);
    bool writeRawAndHash(const void* data, std::size_t size, bool hashArtifact);
    bool writeChunk(const char type[4], const void* data, std::size_t size, bool hashArtifact);

    ByteSink* sink_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int rowsWritten_ = 0;
    int bpp_ = 4;
    std::size_t rowBytes_ = 0;

    z_stream z_{};
    bool zInit_ = false;
    bool finished_ = false;
    bool failed_ = false;

    std::vector<std::uint8_t> prevRow_;
    std::vector<std::uint8_t> bestFilt_;
    std::vector<std::uint8_t> candFilt_;
    std::vector<std::uint8_t> zlibOut_;

    bool provenanceActive_ = false;
    PngProvenanceOptions provenance_;
    Sha256 canonicalPixelsHasher_;
    Sha256 artifactHasher_;
    PerceptualHashAccumulator phashAcc_;
};

/// Lecteur PNG en flux ligne par ligne (types 0, 2, 3, 4, 6 en 8 bits et 16 bits ramenés à 8).
/// L'entrelacement Adam7 est refusé avec FormatError::Unsupported.
class PngStreamReader {
public:
    /// Observateur interne utilisé par `inspectPngProvenance` pour éviter toute duplication de parseur.
    class ChunkObserver {
    public:
        virtual ~ChunkObserver() = default;
        virtual void onArtifactBytes(const void* data, std::size_t size) = 0;
        virtual FormatStatus onHeaderParsed(int width, int height) = 0;
        virtual FormatStatus onInspectableChunk(const char type[4],
                                                  const std::uint8_t hdr[8],
                                                  const std::vector<std::uint8_t>& payload,
                                                  const std::uint8_t crcBuf[4]) = 0;
    };

    PngStreamReader() = default;
    ~PngStreamReader();

    PngStreamReader(const PngStreamReader&) = delete;
    PngStreamReader& operator=(const PngStreamReader&) = delete;

    /// Lit la signature, IHDR, PLTE/tRNS éventuels et prépare la décompression.
    FormatStatus begin(SequentialSource& src);

    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    std::uint8_t colorType() const noexcept { return colorType_; }
    std::uint8_t bitDepth() const noexcept { return bitDepth_; }
    bool hasTrns() const noexcept { return hasTrns_; }

    /// Décode la ligne suivante en RGBA8 non prémultiplié (width * 4 octets).
    FormatStatus readRow(std::uint8_t* outRgba8);

    /// Termine la vérification du flux (fin zlib + IEND).
    FormatStatus finish();

private:
    friend PngProvenanceInspection inspectPngStream(SequentialSource& src);

    void setChunkObserver(ChunkObserver* observer) noexcept { observer_ = observer; }
    FormatStatus readChunkHeader(std::uint32_t& outLen, char outType[4], std::uint8_t outHdr[8]);
    FormatStatus readExactAndCrc(void* dst, std::size_t size, std::uint32_t& crc, bool hashArtifact);
    FormatStatus skipAndVerifyChunk(const char type[4], std::uint32_t len, std::uint32_t initCrc,
                                    const std::uint8_t hdr[8]);
    FormatStatus advanceToNextIdat();
    FormatStatus inflateExact(void* dst, std::size_t size);
    FormatStatus decodeRowToRgba8(std::uint8_t* outRgba8);

    SequentialSource* src_ = nullptr;
    ChunkObserver* observer_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int rowsRead_ = 0;
    std::uint8_t bitDepth_ = 0;
    std::uint8_t colorType_ = 0;
    std::uint8_t channels_ = 0;
    std::uint8_t filterBpp_ = 1;
    std::size_t rawRowBytes_ = 0;

    std::vector<std::uint8_t> palette_; // RGB triplets (3 * N)
    std::vector<std::uint8_t> trns_;    // Données tRNS brutes
    bool hasPlte_ = false;
    bool hasTrns_ = false;

    std::uint32_t idatRemaining_ = 0;
    std::uint32_t idatCrc_ = 0;
    bool reachedIend_ = false;
    bool zInit_ = false;
    bool zStreamEnd_ = false;
    z_stream z_{};

    std::vector<std::uint8_t> inBuf_;
    std::vector<std::uint8_t> rawRow_;
    std::vector<std::uint8_t> prevRawRow_;
};

/// Exporte un TileSource en PNG (RGBA8 non prémultiplié) en flux par rangée de tuiles.
FormatStatus exportPng(TileSource& src, ByteSink& sink, bool withAlpha = true,
                       const PngProvenanceOptions* provenance = nullptr);

/// Importe un PNG en flux vers un TileSink (RGBA8 prémultiplié).
FormatStatus importPng(SequentialSource& src, TileSink& sink, int& outWidth, int& outHeight);

/// Inspecte un fichier PNG sur disque : vérifie structure, CRC32, décompression IDAT,
/// calcule `artifactSha256` (hors `esQp` et `iTXt:XML:com.adobe.xmp`), `canonicalPixelsSha256`,
/// `phash64`, `dhash64` et extrait `esQp` / XMP éventuels.
PngProvenanceInspection inspectPngProvenance(const std::string& path);

/// Surcharge mémoire de `inspectPngProvenance`.
PngProvenanceInspection inspectPngProvenance(const std::uint8_t* data, std::size_t size);

} // namespace esquisse::formats
