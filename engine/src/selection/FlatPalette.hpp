#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace esquisse {

// Projection RGBA de tuiles d'aplats indexés. L'indice 0 reste transparent.
class FlatPalette {
public:
    bool setColor(std::uint8_t label, std::uint32_t argb) noexcept;
    void render(const std::uint8_t* labels, std::size_t count, std::uint8_t* output) const noexcept;
    static bool uses(const std::uint8_t* labels, std::size_t count, std::uint8_t label) noexcept;

private:
    using Pixel = std::array<std::uint8_t, 4>;
    std::array<Pixel, 256> colors_{};
};

} // namespace esquisse
