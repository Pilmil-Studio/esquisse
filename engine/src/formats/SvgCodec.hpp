#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "formats/FormatTypes.hpp"
#include "vector/VectorTypes.hpp"

namespace esquisse::formats {

inline constexpr std::size_t kMaxSvgInputBytes = 8u * 1024u * 1024u;
inline constexpr int kMaxSvgNestingDepth = 16;
// Environ 7 Mio de nœuds : au-delà, un calque importé ne tient plus sur une tablette de 2 Go.
inline constexpr std::size_t kMaxSvgTotalNodes = 256u * 1024u;

struct SvgTextElement {
    float x = 0.0f;
    float y = 0.0f;
    float fontPx = 24.0f;
    float angleDeg = 0.0f;
    std::uint32_t argb = 0xFF000000u;
    int align = 0;
    std::string text;
};

struct SvgRasterImage {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pngBytes;
};

struct SvgExportNode {
    int id = 0;
    int kind = 0; // 0 = pixel, 1 = group, 2 = adjust, 3 = vector
    int parentId = 0;
    bool visible = true;
    float opacity = 1.0f;
    int blendMode = 0;
    std::string name;
    bool hasVector = false;
    VectorLayerData vectorData;
    bool hasText = false;
    SvgTextElement text;
    /// Fourni sur demande pour les calques pixels (Option A journal ou repli PNG base64).
    std::vector<VectorPath> journalPaths;
    bool hasJournalPaths = false;
    std::function<bool(SvgRasterImage&)> fetchRasterPng;
};

struct SvgExportOptions {
    int width = 0;
    int height = 0;
    bool withPaper = true;
    std::uint32_t paperArgb = 0xFFFAF6F0u;
    bool embedRaster = true;
};

struct SvgImportResult {
    float viewBoxWidth = 0.0f;
    float viewBoxHeight = 0.0f;
    std::vector<VectorPath> paths;
    std::size_t skippedElements = 0;
};

/// Écrit un document SVG complet (groupes, calques vectoriels, textes, traits Option A et images PNG).
FormatStatus writeSvgDocument(ByteSink& sink,
                              const SvgExportOptions& options,
                              const std::vector<SvgExportNode>& nodes);

/// Parse un document SVG depuis un tampon mémoire (sécurisé : aucune expansion XXE, borné).
/// Si `targetCanvasW > 0 && targetCanvasH > 0`, redimensionne homothétiquement et centre dans la toile.
FormatStatus parseSvgBuffer(const char* data, std::size_t size,
                            int targetCanvasW, int targetCanvasH,
                            SvgImportResult& out);

/// Parse un fichier SVG depuis le disque (refuse tout fichier > `kMaxSvgInputBytes`).
FormatStatus importSvgFile(const std::string& path,
                           int targetCanvasW, int targetCanvasH,
                           SvgImportResult& out);

} // namespace esquisse::formats
