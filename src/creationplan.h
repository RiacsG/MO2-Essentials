#pragma once

// A creation changes the mod set, unlike ordinary movement. Plan only
// the new empty header; the relative order, depth, limit and owner of
// every existing entry must remain exactly unchanged.
#include "movementplan.h"

namespace SubSeparator::CreationPlan {
using MovementPlan::Kind;
using MovementPlan::Layout;
struct Plan {
    Layout expected;
    int parent;
    int position;
};

inline std::optional<Plan> insert(const Layout& before, int target, int newId, bool below = false, int admissionDepth = static_cast<int>(Hierarchy::liveDepth)) {
    if (admissionDepth < 1 || admissionDepth > static_cast<int>(Hierarchy::liveDepth)) return std::nullopt;
    const auto original = MovementPlan::owners(before);
    if (!original || newId < 0 || original->contains(newId)) return std::nullopt;
    const int targetPos = MovementPlan::position(before, target);
    if (targetPos < 0) return std::nullopt;
    const auto& header = before[static_cast<std::size_t>(targetPos)];
    if (header.kind != Kind::Separator || header.depth < 0 ||
        header.depth > static_cast<int>(Hierarchy::liveDepth)) return std::nullopt;
    const bool inside = !below;
    if ((inside && header.depth >= admissionDepth) || (below && header.depth > admissionDepth)) return std::nullopt;
    const int parent = inside ? target : original->at(target);
    if (parent < 0) return std::nullopt;
    const int parentPos = MovementPlan::position(before, parent);
    if (parentPos < 0 || before[static_cast<std::size_t>(parentPos)].kind != Kind::Separator)
        return std::nullopt;
    const int newDepth = before[static_cast<std::size_t>(parentPos)].depth + 1;
    // Append a sibling or child after the target's actual branch.
    std::size_t at = static_cast<std::size_t>(targetPos) + 1;
    for (; at < before.size(); ++at) {
        const auto& next = before[at];
        if (next.kind == Kind::Special) break;
        bool descendant = false;
        for (int owner = original->at(next.id); owner >= 0; owner = original->at(owner))
            if (owner == target) { descendant = true; break; }
        if (!descendant) break;
    }
    Layout expected = before;
    expected.insert(expected.begin() + static_cast<Layout::difference_type>(at),
        {newId, Kind::Separator, newDepth, 0});
    const auto actual = MovementPlan::owners(expected);
    if (!actual || actual->at(newId) != parent) return std::nullopt;
    for (const auto& [id, owner] : *original)
        if (actual->at(id) != owner) return std::nullopt;
    return Plan{std::move(expected), parent, static_cast<int>(at)};
}

// Re-resolve numeric IDs by exact native names following creation. Native
// indices may shift even when the existing mod set/order is unchanged.
// Only one additional, default independent separator may be present.
inline std::optional<Layout> remapExisting(const Layout& before, const Layout& after,
    const std::map<int, int>& remap, int createdId) {
    if (remap.size() != before.size() || after.size() != before.size() + 1) return std::nullopt;
    Layout mapped = before;
    std::set<int> used;
    for (auto& e : mapped) {
        const auto found = remap.find(e.id);
        if (found == remap.end() || found->second < 0 || found->second == createdId ||
            !used.insert(found->second).second) return std::nullopt;
        e.id = found->second;
    }
    Layout observed;
    bool created = false;
    for (const auto& e : after) {
        if (e.id == createdId) {
            if (created || e.kind != Kind::Separator || e.depth != 0 || e.limit != -1) return std::nullopt;
            created = true;
        } else observed.push_back(e);
    }
    if (!created || observed != mapped) return std::nullopt;
    return mapped;
}
} // namespace SubSeparator::CreationPlan
