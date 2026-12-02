#pragma once

#include <cstdint>
#include <cstdio>
#include <vector>

namespace esquisse::formats {

/// Encodeur GIF89a minimaliste en flux (Boucle infinie, palette fixe 256 couleurs 6×6×6 + gris).
class GifWriter {
public:
    GifWriter() = default;
    ~GifWriter();

    GifWriter(const GifWriter&) = delete;
    GifWriter& operator=(const GifWriter&) = delete;

    bool open(const char* path, int width, int height);
    bool addFrame(const std::uint8_t* rgba, int delayCs);
    bool close();

private:
    std::FILE* fp_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    bool closed_ = false;
    std::vector<std::uint8_t> indices_;
};

} // namespace esquisse::formats
