#pragma once

#include <map>
#include <string>
#include <vector>

#include "doc/doc_state.hpp"

namespace esquisse {

struct VisibilityComposition {
    std::string name;
    std::map<std::uint32_t, bool> visibility;

    static VisibilityComposition capture(std::string name, const std::vector<LayerState>& layers);

    // Les calques créés depuis la capture gardent leur visibilité.
    // Les identifiants retournés permettent d'invalider les zones modifiées.
    std::vector<std::uint32_t> apply(std::vector<LayerState>& layers) const;
};

} // namespace esquisse
