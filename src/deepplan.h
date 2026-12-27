#pragma once
#include "branchplan.h"

namespace SubSeparator::DeepPlan {
using namespace MovementPlan;
inline bool deep(const Layout& rows) {
    return std::any_of(rows.begin(), rows.end(), [](const Entry& row) {
        return row.kind == Kind::Separator && row.depth > 1;
    });
}
inline bool belongs(const Owners& membership, int id, int ancestor) {
    for (int parent = membership.at(id); parent >= 0; parent = membership.at(parent))
        if (parent == ancestor) return true;
    return false;
}
inline int directMods(const Layout& rows, const Owners& membership, int parent) {
    return static_cast<int>(std::count_if(rows.begin(), rows.end(), [&](const Entry& row) {
        return row.kind == Kind::Mod && membership.at(row.id) == parent;
    }));
}
// A finite limit counts direct ordinary mods, not separator headers.
// Adjust only limits whose reconstructed ownership would otherwise differ.
inline bool fit(Layout& rows, const Owners& intended) {
    for (std::size_t pass = 0; pass <= Hierarchy::maximumDepth + 1; ++pass) {
        const auto observed = owners(rows);
        if (!observed) return false;
        if (*observed == intended) return true;
        std::set<int> repair;
        for (const auto& row : rows) {
            const int old = observed->at(row.id), desired = intended.at(row.id);
            if (old == desired) continue;
            if (row.kind != Kind::Mod) return false;
            if (old >= 0) repair.insert(old);
            if (desired >= 0) repair.insert(desired);
        }
        bool changed = false;
        for (auto& row : rows) {
            if (row.kind != Kind::Separator || row.depth == 0 || !repair.contains(row.id)) continue;
            const int limit = directMods(rows, intended, row.id);
            if (row.limit != limit) { row.limit = limit; changed = true; }
        }
        if (!changed) return false;
    }
    return false;
}
inline std::vector<int> branches(const Layout& rows, const std::vector<int>& headers) {
    const auto membership = owners(rows);
    if (!membership) return {};
    const std::set<int> heads(headers.begin(), headers.end());
    std::vector<int> result;
    for (const auto& row : rows) {
        bool moving = heads.contains(row.id);
        for (int parent = membership->at(row.id); !moving && parent >= 0; parent = membership->at(parent))
            moving = heads.contains(parent);
        if (moving) result.push_back(row.id);
    }
    return result;
}
// Verify the complete final permutation before exposing native priority calls.
// Only moving rows may be moved; every other row keeps its relative order.
inline std::optional<std::vector<Move>> orderMoves(const Layout& before, const Layout& after,
    const std::vector<int>& moving) {
    const std::set<int> selected(moving.begin(), moving.end());
    if (selected.size() != moving.size() || before.size() != after.size()) return std::nullopt;
    std::map<int, Kind> kinds;
    for (const auto& row : before) if (!kinds.emplace(row.id,row.kind).second) return std::nullopt;
    for (const auto& row : after)
        if (!kinds.contains(row.id) || kinds.at(row.id) != row.kind) return std::nullopt;
    for (int id : moving) if (!kinds.contains(id) || kinds.at(id) == Kind::Special) return std::nullopt;
    auto current = before;
    std::vector<Move> moves;
    for (int i = static_cast<int>(after.size()) - 1; i >= 0; --i) {
        if (!selected.contains(after[static_cast<std::size_t>(i)].id)) continue;
        if (i + 1 >= static_cast<int>(after.size())) return std::nullopt;
        int first = i;
        // Consolidate a contiguous moving run only when its original order
        // already matches. Native batches can then move a large branch once.
        while (first > 0 && selected.contains(after[static_cast<std::size_t>(first-1)].id) &&
            position(current,after[static_cast<std::size_t>(first-1)].id) <
            position(current,after[static_cast<std::size_t>(first)].id)) --first;
        const int anchor = after[static_cast<std::size_t>(i + 1)].id;
        Move step{{},anchor};
        for (int j=first; j<=i; ++j) step.ids.push_back(after[static_cast<std::size_t>(j)].id);
        auto next = moveBefore(current,step);
        if (!next) return std::nullopt;
        if (*next != current) {
            current = std::move(*next);
            moves.push_back(std::move(step));
        }
        i=first;
    }
    if (ids(current) != ids(after)) return std::nullopt;
    return moves;
}
// Explicit reparenting of complete branches or ordinary rows. The anchor
// is a direct child of the destination, or -1 for append before special tail.
inline std::optional<Layout> relocate(const Layout& before, const std::vector<int>& requested,
    int parent, int anchor, bool requireComplete) {
    const auto original = owners(before);
    const std::set<int> selected(requested.begin(),requested.end());
    if (!original || selected.empty() || selected.size()!=requested.size()) return std::nullopt;
    std::map<int,Entry> entries;
    std::map<int,std::vector<int>> children;
    for (const auto& row : before) {
        entries.emplace(row.id,row);
        children[original->at(row.id)].push_back(row.id);
    }
    if (parent >= 0 && (!entries.contains(parent) || entries.at(parent).kind!=Kind::Separator)) return std::nullopt;
    if (anchor >= 0 && (!entries.contains(anchor) || original->at(anchor)!=parent || selected.contains(anchor))) return std::nullopt;
    std::vector<int> roots;
    for (int id : selected) if (!entries.contains(id) || entries.at(id).kind==Kind::Special) return std::nullopt;
    for (const auto& row : before) {
        if (!selected.contains(row.id)) continue;
        bool child = false;
        for (int ancestor=original->at(row.id); ancestor>=0; ancestor=original->at(ancestor))
            if (selected.contains(ancestor)) { child=true; break; }
        if (!child) roots.push_back(row.id);
    }
    auto intended=*original;
    for (int root : roots) {
        if (root==parent || (parent>=0 && belongs(*original,parent,root))) return std::nullopt;
        if (anchor>=0 && belongs(*original,anchor,root)) return std::nullopt;
        if (requireComplete && entries.at(root).kind==Kind::Separator)
            for (const auto& row:before)
                if (belongs(*original,row.id,root) && !selected.contains(row.id)) return std::nullopt;
        std::erase(children[original->at(root)],root);
        intended[root]=parent;
    }
    auto& target=children[parent];
    auto at=anchor>=0?std::find(target.begin(),target.end(),anchor):
        std::find_if(target.begin(),target.end(),[&](int id){return entries.at(id).kind==Kind::Special;});
    if (anchor>=0 && at==target.end()) return std::nullopt;
    target.insert(at,roots.begin(),roots.end());
    Layout result;
    const auto flatten=[&](auto&& visit,int owner,int depth)->bool {
        for (int id:children[owner]) {
            auto row=entries.at(id);
            if (row.kind==Kind::Separator) {
                if (depth>static_cast<int>(Hierarchy::liveDepth)) return false;
                if (row.depth!=depth && (row.depth==0 || depth==0)) row.limit=-1;
                row.depth=depth;
            }
            result.push_back(row);
            if (row.kind==Kind::Separator && !visit(visit,id,depth+1)) return false;
        }
        return true;
    };
    if (!flatten(flatten,-1,0) || result.size()!=before.size()) return std::nullopt;
    // A reduced/expanded direct count must be installed before interpreting
    // the resulting path, including a child header after a finite prefix.
    for (auto& row:result) {
        if (row.kind!=Kind::Separator || row.depth==0) continue;
        const int desired=directMods(result,intended,row.id);
        if (desired!=directMods(before,*original,row.id)) row.limit=desired;
    }
    if (!fit(result,intended) || result==before) return std::nullopt;
    return result;
}
// Ordinary rows use the closest preceding sibling separator when adding;
// removing lifts one level and places them after their former owner.
inline std::optional<Layout> normalMods(const Layout& before,const std::vector<int>& requested,
    bool adding, bool above=false) {
    const auto membership=owners(before);
    if (!membership || requested.empty()) return std::nullopt;
    std::map<int,std::vector<int>> groups;
    const std::set<int> selected(requested.begin(),requested.end());
    if (selected.size()!=requested.size()) return std::nullopt;
    for (const auto& row:before) {
        if (!selected.contains(row.id)) continue;
        if (row.kind!=Kind::Mod) return std::nullopt;
        const int parent=membership->at(row.id);
        if (parent<0) continue;
        if (adding) {
            int candidate=-1;
            for (const auto& sibling:before) {
                if (sibling.id==row.id) break;
                if (sibling.kind==Kind::Separator && membership->at(sibling.id)==parent) candidate=sibling.id;
            }
            if (candidate>=0) groups[candidate].push_back(row.id);
        } else if (membership->at(parent)>=0) groups[parent].push_back(row.id);
    }
    if (groups.empty()) return std::nullopt;
    Layout current=before;
    // Resolve each destination from the current tree, never from stale indices.
    for (const auto& [owner,mods]:groups) {
        auto currentOwners=owners(current);
        if (!currentOwners) return std::nullopt;
        int parent=owner, anchor=-1;
        if (!adding) {
            parent=currentOwners->at(owner);
            bool sawChild=false;
            for (const auto& row:current) {
                if (currentOwners->at(row.id)!=parent) continue;
                if (row.kind==Kind::Separator) {
                    if (above) { anchor=row.id; break; }
                    sawChild=true;
                    anchor=-1;
                } else if (sawChild && anchor<0) anchor=row.id;
            }
        }
        auto placed=relocate(current,mods,parent,anchor,false);
        if (!placed) return std::nullopt;
        current=std::move(*placed);
    }
    return current;
}
} // namespace SubSeparator::DeepPlan
