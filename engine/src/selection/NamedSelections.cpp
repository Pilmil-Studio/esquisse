#include "selection/NamedSelections.hpp"

#include <utility>

namespace esquisse {

bool NamedSelections::save(std::string name, const SelectionDesc& selection) {
    if (name.empty() || selection.whole || selection.polys.size() > kSelectionMaxPolygons) {
        return false;
    }

    const auto existing = selections_.find(name);
    const auto previousPoints = existing == selections_.end() ? 0 : existing->second.pointCount();
    const auto points = selection.pointCount();
    const auto retained = usedPoints_ - previousPoints;
    if (points == 0 || points > kSelectionMaxPoints || points > pointBudget_ - retained) {
        return false;
    }

    SelectionDesc copy(selection);
    selections_.insert_or_assign(std::move(name), std::move(copy));
    usedPoints_ = retained + points;
    return true;
}

const SelectionDesc* NamedSelections::find(const std::string& name) const {
    const auto existing = selections_.find(name);
    return existing == selections_.end() ? nullptr : &existing->second;
}

bool NamedSelections::erase(const std::string& name) {
    const auto existing = selections_.find(name);
    if (existing == selections_.end()) {
        return false;
    }
    usedPoints_ -= existing->second.pointCount();
    selections_.erase(existing);
    return true;
}

} // namespace esquisse
