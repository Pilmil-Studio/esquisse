#pragma once

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

struct ExportRegion {
    int left;
    int top;
    int width;
    int height;
};

/// Exporte une zone contenue dans le composite, avec son canal alpha.
FormatStatus exportPngRegion(TileSource& source, ByteSink& sink, ExportRegion region);

} // namespace esquisse::formats
