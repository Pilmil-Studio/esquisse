#include "doc/VisibilityComposition.hpp"

#include <utility>

namespace esquisse {

VisibilityComposition VisibilityComposition::capture(
    std::string name, const std::vector<LayerState>& layers) {
    VisibilityComposition composition{std::move(name), {}};
    for (const auto& layer : layers) {
        composition.visibility.emplace(layer.id, layer.visible);
    }
    return composition;
}

std::vector<std::uint32_t> VisibilityComposition::apply(std::vector<LayerState>& layers) const {
    std::vector<std::uint32_t> changed;
    changed.reserve(layers.size());
    for (auto& layer : layers) {
        const auto saved = visibility.find(layer.id);
        if (saved != visibility.end() && layer.visible != saved->second) {
            layer.visible = saved->second;
            changed.push_back(layer.id);
        }
    }
    return changed;
}

} // namespace esquisse
