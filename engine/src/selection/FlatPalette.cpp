#include "selection/FlatPalette.hpp"

#include <algorithm>

#include "formats/Premul.hpp"

namespace esquisse {

bool FlatPalette::setColor(std::uint8_t label, std::uint32_t argb) noexcept {
    if (label == 0) {
        return false;
    }

    const Pixel straight{
        static_cast<std::uint8_t>(argb >> 16),
        static_cast<std::uint8_t>(argb >> 8),
        static_cast<std::uint8_t>(argb),
        static_cast<std::uint8_t>(argb >> 24),
    };
    Pixel premul{};
    formats::straightToPremul(straight.data(), premul.data());
    if (colors_[label] == premul) {
        return false;
    }
    colors_[label] = premul;
    return true;
}

void FlatPalette::render(
    const std::uint8_t* labels, std::size_t count, std::uint8_t* output) const noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        const auto& pixel = colors_[labels[i]];
        output = std::copy(pixel.begin(), pixel.end(), output);
    }
}

bool FlatPalette::uses(
    const std::uint8_t* labels, std::size_t count, std::uint8_t label) noexcept {
    if (label == 0 || count == 0) {
        return false;
    }
    return std::find(labels, labels + count, label) != labels + count;
}

} // namespace esquisse
