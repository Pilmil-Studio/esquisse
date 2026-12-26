#pragma once

#include <map>
#include <string>

#include "selection/SelectionMask.hpp"

namespace esquisse {

class NamedSelections {
public:
    explicit NamedSelections(std::size_t pointBudget) : pointBudget_(pointBudget) {}

    bool save(std::string name, const SelectionDesc& selection);
    const SelectionDesc* find(const std::string& name) const;
    bool erase(const std::string& name);

private:
    std::size_t pointBudget_;
    std::size_t usedPoints_ = 0;
    std::map<std::string, SelectionDesc> selections_;
};

} // namespace esquisse
