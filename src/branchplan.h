#pragma once
#include "movementplan.h"

// Value-only planning. No native pointers or writes. A move is accepted
// only if the serialized order and limits reconstruct every intended owner.
namespace SubSeparator::BranchPlan {
using MovementPlan::Entry;
using MovementPlan::Kind;
using MovementPlan::Layout;
using MovementPlan::Owners;
enum class Action { Nest, Detach, DropInside, DropBefore };

template<std::size_t Depth>
std::optional<Owners> readOwners(const Layout& rows) {
    Hierarchy::Path<const Entry*, Depth> path(nullptr);
    Owners result;
    bool branchReachedSpecialTail = false;
    for (const auto& row : rows) {
        if (row.id < 0 || result.contains(row.id)) return std::nullopt;
        if (row.kind == Kind::Special) branchReachedSpecialTail = true;
        else if (branchReachedSpecialTail) return std::nullopt;
        const Entry* owner = nullptr;
        if (row.kind == Kind::Separator) {
            if (!path.accepts(row.depth) || (row.depth && row.limit < -1)) return std::nullopt;
            owner = path.separator(&row, row.depth);
        } else if (row.kind == Kind::Mod) {
            owner = path.ordinaryMod([](const Entry* h) { return h->limit; });
        }
        result.emplace(row.id, owner ? owner->id : -1);
    }
    return result;
}

// Move complete branches only. Keep every non-selected row with its owner.
// Nest uses the preceding unselected sibling. Detach lifts one level and
// places the branch immediately after the former parent's remaining subtree.
template<std::size_t Depth = Hierarchy::liveDepth>
std::optional<Layout> plan(const Layout& rows, const std::vector<int>& requested,
                           Action action, int target = -1) {
    const auto original = readOwners<Depth>(rows);
    const std::set<int> selected(requested.begin(), requested.end());
    if (!original || selected.empty() || selected.size() != requested.size()) return std::nullopt;
    std::map<int, Entry> entries;
    std::map<int, std::vector<int>> children;
    std::vector<int> roots;
    for (const auto& row : rows) {
        entries.emplace(row.id, row);
        children[original->at(row.id)].push_back(row.id);
        if (selected.contains(row.id)) {
            if (row.kind != Kind::Separator) return std::nullopt;
            roots.push_back(row.id);
        }
    }
    if (roots.size() != selected.size()) return std::nullopt;
    const auto insideSelection = [&](int id) {
        for (; id >= 0; id = original->at(id)) if (selected.contains(id)) return true;
        return false;
    };
    const bool dropping = action == Action::DropInside || action == Action::DropBefore;
    if (dropping && (!entries.contains(target) || entries.at(target).kind != Kind::Separator ||
                     insideSelection(target))) return std::nullopt;
    Owners intended = *original;
    std::map<int, std::vector<int>> afterParent;
    std::map<int, std::vector<int>> append;
    for (int id : roots) {
        const int old = original->at(id);
        if (insideSelection(old)) return std::nullopt;
        int destination = -1;
        if (action == Action::Nest) {
            for (int sibling : children.at(old)) {
                if (sibling == id) break;
                if (!selected.contains(sibling) && entries.at(sibling).kind == Kind::Separator)
                    destination = sibling;
            }
            if (destination < 0) return std::nullopt;
            append[destination].push_back(id);
        } else if (action == Action::Detach) {
            if (old < 0) return std::nullopt;
            destination = original->at(old);
            afterParent[old].push_back(id);
        } else if (action == Action::DropInside) {
            destination = target;
            append[target].push_back(id);
        } else if (action == Action::DropBefore) destination = original->at(target);
        else return std::nullopt;
        intended.at(id) = destination;
    }
    for (auto& [owner, list] : children) {
        (void)owner;
        std::vector<int> updated;
        for (int id : list) {
            if (selected.contains(id)) continue;
            if (action == Action::DropBefore && id == target)
                updated.insert(updated.end(), roots.begin(), roots.end());
            updated.push_back(id);
            const auto lifted = afterParent.find(id);
            if (lifted != afterParent.end())
                updated.insert(updated.end(), lifted->second.begin(), lifted->second.end());
        }
        list = std::move(updated);
    }
    for (const auto& [owner, group] : append)
        children[owner].insert(children[owner].end(), group.begin(), group.end());
    Layout output;
    output.reserve(rows.size());
    const auto flatten = [&](auto&& visit, int owner, int depth) -> bool {
        const auto found = children.find(owner);
        if (found == children.end()) return true;
        for (int id : found->second) {
            auto row = entries.at(id);
            if (row.kind == Kind::Separator) {
                if (depth > static_cast<int>(Depth)) return false;
                if (selected.contains(id) && row.depth != depth && (row.depth == 0 || depth == 0))
                    row.limit = -1;
                row.depth = depth;
            }
            output.push_back(row);
            if (row.kind == Kind::Separator && !visit(visit, id, depth + 1)) return false;
        }
        return true;
    };
    if (!flatten(flatten, -1, 0) || output.size() != rows.size()) return std::nullopt;
    // Tighten only a limit that would otherwise adopt a following loose mod.
    // Repeat for ancestors when closing a deeper branch reveals another boundary.
    for (std::size_t pass = 0; pass <= Depth; ++pass) {
        const auto observed = readOwners<Depth>(output);
        if (!observed) return std::nullopt;
        if (*observed == intended) return output;
        std::set<int> spill;
        for (const auto& row : output) {
            const int actual = observed->at(row.id);
            if (actual == intended.at(row.id)) continue;
            if (row.kind != Kind::Mod || actual < 0) return std::nullopt;
            spill.insert(actual);
        }
        bool changed = false;
        for (auto& row : output) {
            if (!spill.contains(row.id) || row.depth == 0) continue;
            const auto& owned = children[row.id];
            const auto direct = static_cast<int>(std::count_if(owned.begin(), owned.end(),
                [&](int id) { return entries.at(id).kind == Kind::Mod; }));
            if (row.limit != direct) { row.limit = direct; changed = true; }
        }
        if (!changed) return std::nullopt;
    }
    return std::nullopt;
}
} // namespace SubSeparator::BranchPlan
