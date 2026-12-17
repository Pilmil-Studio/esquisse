#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "formats/FormatTypes.hpp"

namespace esquisse::formats {

/// Profondeur de groupes maximale d'un fichier échangé (kGroupDepthHardMax du format du document).
inline constexpr int kMaxFileGroupDepth = 16;

/// Arbre reconstruit depuis une liste plate. Les enfants sont rangés de bas en haut.
struct NodeTree {
    std::vector<int> roots;
    std::vector<std::vector<int>> children;  ///< Même indexation que la liste plate.
    int depth = 0;                           ///< Profondeur de groupes la plus grande.
};

/// Valide la liste plate d'un export (évolution 19 §3.1) : de bas en haut, `parentIndex` = -1 ou
/// indice d'un groupe placé avant le nœud, chaque sous-arbre contigu juste après son groupe.
/// `Node` expose `isGroup` et `parentIndex`.
template <typename Node>
FormatStatus buildNodeTree(const std::vector<Node>& nodes, NodeTree& out) {
    out = NodeTree{};
    out.children.resize(nodes.size());
    std::vector<int> open;  // groupes ouverts, du plus extérieur au plus intérieur
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const int parent = nodes[i].parentIndex;
        while (!open.empty() && open.back() != parent) {
            open.pop_back();
        }
        if (parent != -1 && open.empty()) {
            return FormatStatus::fail(FormatError::InvalidArgument, "Arbre de calques incohérent");
        }
        (parent == -1 ? out.roots : out.children[static_cast<std::size_t>(parent)])
            .push_back(static_cast<int>(i));
        if (nodes[i].isGroup) {
            open.push_back(static_cast<int>(i));
            const int depth = static_cast<int>(open.size());
            if (depth > kMaxFileGroupDepth) {
                return FormatStatus::fail(FormatError::LimitExceeded, "Groupes trop imbriqués");
            }
            if (depth > out.depth) {
                out.depth = depth;
            }
        }
    }
    return FormatStatus::success();
}

} // namespace esquisse::formats
