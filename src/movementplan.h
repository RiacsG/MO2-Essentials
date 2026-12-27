#pragma once
#include "hierarchy.h"

// Pure, deterministic planning. No Qt, profile writes, or native calls.
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <vector>
#include <cstddef>
#include <utility>

namespace SubSeparator::MovementPlan {
enum class Kind { Mod, Separator, Special };
struct Entry {
    int id;
    Kind kind;
    int depth = 0;
    int limit = -1;
    bool operator==(const Entry&) const = default;
};
using Layout = std::vector<Entry>;
using Owners = std::map<int, int>;
struct Move { std::vector<int> ids; int anchor; };
struct Detachment { Layout expected; std::vector<Move> moves; };

inline std::vector<int> ids(const Layout& layout) {
    std::vector<int> result;
    for (const auto& entry : layout) result.push_back(entry.id);
    return result;
}
inline int position(const Layout& layout, int id) {
    const auto it = std::find_if(layout.begin(), layout.end(), [id](const auto& e) { return e.id == id; });
    return it == layout.end() ? -1 : static_cast<int>(it - layout.begin());
}
// Keep all movement transactions on the qualified depth until their
// selection, ownership and replay logic supports larger trees.
inline std::optional<Owners> owners(const Layout& layout) {
    Owners result;
    Hierarchy::Path<const Entry*> path(nullptr);
    for (const auto& e : layout) {
        if (e.id < 0 || result.contains(e.id)) return std::nullopt;
        const Entry* parent = nullptr;
        if (e.kind == Kind::Separator) {
            if (!path.accepts(e.depth) || (e.depth > 0 && e.limit < -1)) return std::nullopt;
            parent = path.separator(&e, e.depth);
        } else if (e.kind != Kind::Special) {
            parent = path.ordinaryMod([](const Entry* header) { return header->limit; });
        }
        result.emplace(e.id, parent ? parent->id : -1);
    }
    return result;
}
// Admission only: never reinterpret existing deeper metadata when lowering
// the preference. Historical replay is deliberately outside this gate.
inline bool respectsDepthAdmission(const Layout& before, const Layout& after, int cap) {
    if (cap < 1 || cap > static_cast<int>(Hierarchy::liveDepth)) return false;
    std::map<int, int> previousDepth;
    for (const auto& e : before)
        if (e.kind == Kind::Separator) previousDepth.emplace(e.id, e.depth);
    for (const auto& e : after) {
        if (e.kind != Kind::Separator || e.depth <= cap) continue;
        const auto old = previousDepth.find(e.id);
        if (old == previousDepth.end() || e.depth > old->second) return false;
    }
    return true;
}
inline std::optional<Layout> moveBefore(const Layout& layout, const Move& move) {
    const std::set<int> selected(move.ids.begin(), move.ids.end());
    if (selected.empty() || selected.size() != move.ids.size() || selected.contains(move.anchor)) return std::nullopt;
    Layout remaining, moving;
    for (const auto& entry : layout) {
        if (selected.contains(entry.id)) {
            if (entry.kind == Kind::Special) return std::nullopt;
            moving.push_back(entry);
        } else remaining.push_back(entry);
    }
    if (ids(moving) != move.ids) return std::nullopt;
    const auto anchor = std::find_if(remaining.begin(), remaining.end(), [&](const auto& e) { return e.id == move.anchor; });
    if (anchor == remaining.end()) return std::nullopt;
    remaining.insert(anchor, moving.begin(), moving.end());
    return remaining;
}
// Set only the explicit limits needed to reproduce the intended ownership.
// Reject any layout where membership cannot be represented as a contiguous prefix.
inline bool fitLimits(Layout& layout, const Owners& intended, const std::set<int>& affectedParents) {
    const auto initial = owners(layout);
    if (!initial) return false;
    int main = -1;
    for (std::size_t i = 0; i < layout.size(); ++i) {
        auto& e = layout[i];
        if (e.kind != Kind::Separator) continue;
        if (e.depth == 0) { main = e.id; continue; }
        if (!affectedParents.contains(main)) continue;
        int expectedCount = 0, actualCount = 0;
        bool ended = false;
        for (std::size_t j = i + 1; j < layout.size(); ++j) {
            const auto& child = layout[j];
            if (child.kind == Kind::Separator) break;
            if (child.kind == Kind::Special) continue;
            if (intended.at(child.id) == e.id) {
                if (ended) return false;
                ++expectedCount;
            } else ended = true;
            if (initial->at(child.id) == e.id) ++actualCount;
        }
        if (actualCount != expectedCount) e.limit = expectedCount;
    }
    const auto actual = owners(layout);
    return actual && *actual == intended;
}
inline std::optional<Detachment> detach(const Layout& before, const std::vector<int>& headers) {
    const auto original = owners(before);
    if (!original || headers.empty()) return std::nullopt;
    const std::set<int> selected(headers.begin(), headers.end());
    if (selected.size() != headers.size()) return std::nullopt;
    std::map<int, std::vector<int>> blocks;
    std::set<int> parents;
    Owners intended = *original;
    for (const auto& e : before) {
        if (selected.contains(e.id)) {
            if (e.kind != Kind::Separator || e.depth != 1) return std::nullopt;
            const int parent = original->at(e.id);
            if (parent < 0) return std::nullopt;
            parents.insert(parent);
            blocks[parent].push_back(e.id);
            intended[e.id] = -1;
        } else if (selected.contains(original->at(e.id))) {
            if (e.kind != Kind::Mod) return std::nullopt;
            const int parent = original->at(original->at(e.id));
            blocks[parent].push_back(e.id);
        }
    }
    for (int id : headers) if (!original->contains(id)) return std::nullopt;
    Detachment plan{before, {}};
    // Walk original main headers in priority order. The next main or first
    // automatic tail entry is a stable anchor, never a selected sub-separator.
    for (std::size_t i = 0; i < before.size(); ++i) {
        const auto& main = before[i];
        if (!parents.contains(main.id)) continue;
        int anchor = -1;
        for (std::size_t j = i + 1; j < before.size(); ++j) {
            if (before[j].kind == Kind::Special || (before[j].kind == Kind::Separator && before[j].depth == 0)) {
                anchor = before[j].id; break;
            }
        }
        if (anchor < 0) return std::nullopt; // Real MO2 has an Overwrite tail anchor.
        Move move{blocks.at(main.id), anchor};
        const int target = position(plan.expected, anchor);
        for (int id : move.ids) {
            const int pos = position(plan.expected, id);
            if (pos < 0 || pos >= target) return std::nullopt;
        }
        auto next = moveBefore(plan.expected, move);
        if (!next) return std::nullopt;
        plan.moves.push_back(std::move(move));
        plan.expected = std::move(*next);
    }
    for (auto& e : plan.expected) if (selected.contains(e.id)) { e.depth = 0; e.limit = -1; }
    if (!fitLimits(plan.expected, intended, parents)) return std::nullopt;
    return plan;
}
// Nest multiple existing main groups in place. Each selected run becomes
// siblings under its nearest preceding unselected main. No priorities move.
// Reject the entire selection if any group contains a nested header, lacks a
// parent, or includes a selected row outside the selected groups.
inline std::optional<Layout> nestBatch(const Layout& before, const std::vector<int>& selection) {
    const auto original = owners(before);
    const std::set<int> selected(selection.begin(), selection.end());
    if (!original || selected.size() != selection.size()) return std::nullopt;
    std::set<int> headers;
    for (const auto& entry : before) {
        if (!selected.contains(entry.id)) continue;
        if (entry.kind == Kind::Special) return std::nullopt;
        if (entry.kind == Kind::Separator) {
            if (entry.depth != 0) return std::nullopt;
            headers.insert(entry.id);
        }
    }
    if (headers.size() < 2) return std::nullopt;
    for (int id : selected) {
        if (!original->contains(id) || (!headers.contains(id) && !headers.contains(original->at(id))))
            return std::nullopt;
    }
    for (const auto& entry : before)
        if (entry.kind == Kind::Separator && headers.contains(original->at(entry.id)))
            return std::nullopt;
    auto expected = before;
    auto intended = *original;
    int parent = -1;
    for (auto& entry : expected) {
        if (entry.kind != Kind::Separator || entry.depth != 0) continue;
        if (!headers.contains(entry.id)) { parent = entry.id; continue; }
        if (parent < 0) return std::nullopt;
        intended[entry.id] = parent;
        entry.depth = 1;
        entry.limit = -1; // Match the established single-separator nest action.
    }
    const auto actual = owners(expected);
    if (!actual || *actual != intended) return std::nullopt;
    return expected;
}

// Full, single nested group moved between rows within its existing main parent.
// The destination's displaced suffix is adopted; only newly crossed loose main
// mods are included beyond a split donor. Unrelated main mods remain untouched.
inline std::optional<Layout> adopt(const Layout& before, const std::vector<int>& moving, int anchor, int parent) {
    const auto original = owners(before);
    if (!original || moving.empty()) return std::nullopt;
    const int start = position(before, moving.front()), target = position(before, anchor);
    if (start < 0 || target < 0 || !original->contains(parent)) return std::nullopt;
    const auto& header = before[static_cast<std::size_t>(start)];
    if (header.kind != Kind::Separator || header.depth != 1 || original->at(header.id) != parent) return std::nullopt;
    const int end = start + static_cast<int>(moving.size());
    if (end > static_cast<int>(before.size()) || (target >= start && target <= end)) return std::nullopt;
    std::vector<int> group{header.id};
    for (const auto& e : before) if (original->at(e.id) == header.id) group.push_back(e.id);
    if (group != moving) return std::nullopt;
    for (std::size_t i = 0; i < moving.size(); ++i)
        if (before[static_cast<std::size_t>(start) + i].id != moving[i]) return std::nullopt;
    const auto& destination = before[static_cast<std::size_t>(target)];
    const int donor = original->at(anchor);
    // The resolved anchor must be in the same main, or the next top-level
    // header/automatic tail at the very end of that main's range.
    const int mainPosition = position(before, parent);
    int mainEnd = static_cast<int>(before.size());
    for (int i = mainPosition + 1; i < static_cast<int>(before.size()); ++i) {
        const auto& e = before[static_cast<std::size_t>(i)];
        if (e.kind == Kind::Special || (e.kind == Kind::Separator && e.depth == 0)) { mainEnd = i; break; }
    }
    if (target <= mainPosition || target > mainEnd) return std::nullopt;
    auto next = moveBefore(before, Move{moving, anchor});
    if (!next || *next == before) return std::nullopt;
    Owners intended = *original;
    const int newStart = position(*next, header.id);
    int adopted = 0;
    if (destination.kind == Kind::Mod) {
        for (int i = newStart + static_cast<int>(moving.size()); i < static_cast<int>(next->size()); ++i) {
            const auto& e = (*next)[static_cast<std::size_t>(i)];
            if (e.kind != Kind::Mod) break;
            const int oldOwner = original->at(e.id), oldPos = position(before, e.id);
            const bool donorTail = donor != parent && oldOwner == donor;
            const bool crossedMain = oldOwner == parent && target < start && oldPos >= target && oldPos < start;
            const bool directMainRun = donor == parent && oldOwner == parent;
            if (!(donorTail || crossedMain || directMainRun)) break;
            intended[e.id] = header.id;
            ++adopted;
        }
    }
    (*next)[static_cast<std::size_t>(newStart)].limit = static_cast<int>(moving.size()) - 1 + adopted;
    if (donor != parent && donor >= 0 && adopted > 0) {
        const int donorPos = position(*next, donor);
        if (donorPos >= 0 && (*next)[static_cast<std::size_t>(donorPos)].kind == Kind::Separator &&
            (*next)[static_cast<std::size_t>(donorPos)].depth == 1) {
            int retained = 0;
            for (const auto& e : *next) if (intended.at(e.id) == donor) ++retained;
            (*next)[static_cast<std::size_t>(donorPos)].limit = retained;
        }
    }
    if (!fitLimits(*next, intended, {parent})) return std::nullopt;
    return next;
}
// Selection continuation is derived only from a committed, complete group.
// It does not change the movement plan, priorities, or ownership metadata.
inline std::optional<std::vector<int>> adoptedSelection(const Layout& expected,
    const std::vector<int>& originalGroup) {
    if (originalGroup.empty()) return std::nullopt;
    const auto membership = owners(expected);
    const int headerPos = position(expected, originalGroup.front());
    if (!membership || headerPos < 0) return std::nullopt;
    const auto& header = expected[static_cast<std::size_t>(headerPos)];
    if (header.kind != Kind::Separator || header.depth != 1) return std::nullopt;
    std::vector<int> group{header.id};
    for (const auto& entry : expected) {
        if (membership->at(entry.id) != header.id) continue;
        if (entry.kind != Kind::Mod) return std::nullopt;
        group.push_back(entry.id);
    }
    if (group.size() <= originalGroup.size() ||
        !std::equal(originalGroup.begin(), originalGroup.end(), group.begin())) return std::nullopt;
    return group;
}
inline bool selectionMayContinue(const std::vector<int>& group, const std::vector<int>& observed) {
    const std::set<int> allowed(group.begin(), group.end());
    return std::all_of(observed.begin(), observed.end(), [&](int id) { return allowed.contains(id); });
}
// History selection is attached only to a verified adoption that grows a group.
struct SelectionTransition {
    std::vector<int> before, after;
};
inline bool exactSelection(const std::vector<int>& expected, const std::vector<int>& observed) {
    return expected.size() == observed.size() &&
        std::set<int>(expected.begin(), expected.end()) == std::set<int>(observed.begin(), observed.end());
}
inline bool historySelectionMayFollow(const SelectionTransition& transition, bool redo,
    const std::vector<int>& observed) {
    return exactSelection(redo ? transition.before : transition.after, observed);
}
// During adoption Undo, a selected receiving header retains its group context.
// Remove only members displaced by this transition, not independently selected
// outside IDs or manually deselected rows. Without the header, preserve the
// explicit mod-only selection. Redo and full-group reconciliation are unchanged.
inline std::vector<int> undoPartialAdoptionSelection(const SelectionTransition& transition,
    const std::vector<int>& observed) {
    if (transition.before.empty() || transition.after.size() <= transition.before.size() ||
        !std::equal(transition.before.begin(), transition.before.end(), transition.after.begin()) ||
        std::find(observed.begin(), observed.end(), transition.before.front()) == observed.end())
        return observed;
    const std::set<int> retained(transition.before.begin(), transition.before.end());
    const std::set<int> expanded(transition.after.begin(), transition.after.end());
    auto desired = observed;
    std::erase_if(desired, [&](int id) { return expanded.contains(id) && !retained.contains(id); });
    return desired;
}
// Capture only a successfully reconciled partial adoption Undo. This also
// records the case where all adopted mods were manually deselected beforehand.
inline std::optional<SelectionTransition> partialRedoSelection(const SelectionTransition& adoption,
    const std::vector<int>& beforeUndo, const std::vector<int>& afterUndo) {
    if (adoption.before.empty() || adoption.after.size() <= adoption.before.size() ||
        !std::equal(adoption.before.begin(), adoption.before.end(), adoption.after.begin()) ||
        exactSelection(adoption.after, beforeUndo) ||
        std::find(beforeUndo.begin(), beforeUndo.end(), adoption.before.front()) == beforeUndo.end() ||
        !exactSelection(undoPartialAdoptionSelection(adoption, beforeUndo), afterUndo)) return std::nullopt;
    return SelectionTransition{afterUndo, beforeUndo};
}
inline std::optional<std::vector<int>> redoPartialAdoptionSelection(
    const std::optional<SelectionTransition>& remembered, const std::vector<int>& observed) {
    if (!remembered || !exactSelection(remembered->before, observed)) return std::nullopt;
    return remembered->after;
}
// Resolve a complete main group including nested headers and their mods.
inline std::optional<std::vector<int>> mainSelectionGroup(const Layout& layout, int headerId) {
    const auto membership = owners(layout);
    const int headerPos = position(layout, headerId);
    if (!membership || headerPos < 0) return std::nullopt;
    const auto& header = layout[static_cast<std::size_t>(headerPos)];
    if (header.kind != Kind::Separator || header.depth != 0) return std::nullopt;
    std::vector<int> group{headerId};
    for (std::size_t i = static_cast<std::size_t>(headerPos)+1; i < layout.size(); ++i) {
        const auto& entry = layout[i];
        if (entry.kind == Kind::Special || (entry.kind == Kind::Separator && entry.depth == 0)) break;
        group.push_back(entry.id);
    }
    return group;
}
// Expand only a verified full main group that acquired a suffix of ordinary
// mods, without changing the existing descendants' direct ownership.
inline std::optional<std::vector<int>> mainAdoptedSelection(const Layout& before,
    const Layout& after, const std::vector<int>& originalGroup) {
    if (originalGroup.empty()) return std::nullopt;
    const auto oldGroup = mainSelectionGroup(before, originalGroup.front());
    const auto newGroup = mainSelectionGroup(after, originalGroup.front());
    if (!oldGroup || *oldGroup != originalGroup || !newGroup ||
        newGroup->size() <= originalGroup.size() ||
        !std::equal(originalGroup.begin(), originalGroup.end(), newGroup->begin())) return std::nullopt;
    const auto oldOwners = owners(before), newOwners = owners(after);
    if (!oldOwners || !newOwners || oldOwners->size() != newOwners->size()) return std::nullopt;
    for (int id : originalGroup) {
        if (oldOwners->at(id) != newOwners->at(id)) return std::nullopt;
    }
    for (std::size_t i = originalGroup.size(); i < newGroup->size(); ++i) {
        const int id = (*newGroup)[i];
        const int oldPos = position(before,id), newPos = position(after,id);
        if (oldPos < 0 || newPos < 0 || before[static_cast<std::size_t>(oldPos)].kind != Kind::Mod ||
            after[static_cast<std::size_t>(newPos)].kind != Kind::Mod || newOwners->at(id) != originalGroup.front())
            return std::nullopt;
    }
    return newGroup;
}
inline bool historyGroupMatches(const Layout& layout, const std::vector<int>& group) {
    if (group.empty()) return false;
    const auto membership = owners(layout);
    const int headerPos = position(layout, group.front());
    if (!membership || headerPos < 0) return false;
    const auto& header = layout[static_cast<std::size_t>(headerPos)];
    if (header.kind != Kind::Separator) return false;
    if (header.depth == 0) return mainSelectionGroup(layout, header.id) == group;
    if (header.depth < 1 || header.depth > static_cast<int>(Hierarchy::liveDepth)) return false;
    std::vector<int> actual{header.id};
    for (const auto& entry : layout) {
        for (int parent = membership->at(entry.id); parent >= 0; parent = membership->at(parent)) {
            if (parent != header.id) continue;
            actual.push_back(entry.id);
            break;
        }
    }
    return actual == group;
}
// Derive a single reversible block movement from the verified history orders.
// The original drag group, not its enlarged selection, is the moving block.
// Only accept an exact full-order match, with a real successor as anchor.
inline std::optional<Move> historyBlockMove(const std::vector<int>& from,
    const std::vector<int>& to, const std::vector<int>& group) {
    if (from.size() != to.size() || group.size() < 2 || from == to ||
        std::set<int>(from.begin(), from.end()).size() != from.size() ||
        std::set<int>(to.begin(), to.end()).size() != to.size()) return std::nullopt;
    const auto first = std::search(from.begin(), from.end(), group.begin(), group.end());
    const auto destination = std::search(to.begin(), to.end(), group.begin(), group.end());
    if (first == from.end() || destination == to.end()) return std::nullopt;
    const auto successor = destination + static_cast<std::ptrdiff_t>(group.size());
    if (successor == to.end()) return std::nullopt;
    const int anchor = *successor;
    const auto anchorFrom = std::find(from.begin(), from.end(), anchor);
    if (anchorFrom == from.end() ||
        (anchorFrom >= first && anchorFrom <= first + static_cast<std::ptrdiff_t>(group.size())))
        return std::nullopt;
    auto predicted = from;
    const auto offset = first - from.begin();
    predicted.erase(predicted.begin() + offset,
        predicted.begin() + offset + static_cast<std::ptrdiff_t>(group.size()));
    const auto insertAt = std::find(predicted.begin(), predicted.end(), anchor);
    if (insertAt == predicted.end()) return std::nullopt;
    predicted.insert(insertAt, group.begin(), group.end());
    if (predicted != to) return std::nullopt;
    return Move{group, anchor};
}
// A recorded group can end directly before Overwrite. Rotate the
// displaced contiguous block upwards instead of targeting the special row.
// Prove both descriptions of the permutation before exposing a native move.
inline std::optional<Move> historyTailRotation(const std::vector<int>& from,
    const std::vector<int>& to, const std::vector<int>& group, int overwriteId) {
    if (overwriteId < 0 || from.empty() || from.back() != overwriteId ||
        to.empty() || to.back() != overwriteId) return std::nullopt;
    const auto direct = historyBlockMove(from, to, group);
    if (!direct || direct->anchor != overwriteId) return std::nullopt;
    const auto first = std::find(from.begin(), from.end(), group.front());
    const auto begin = first + static_cast<std::ptrdiff_t>(group.size());
    if (from.end() - begin < 3) return std::nullopt;
    const std::vector<int> displaced(begin, from.end() - 1);
    if (displaced.size() > group.size()) return std::nullopt;
    const auto inverse = historyBlockMove(from, to, displaced);
    if (!inverse || inverse->anchor != group.front()) return std::nullopt;
    return inverse;
}
// A batch detachment (one or several parents) may be one reversible block.
// Reuse the established block history path only when one recorded block
// proves the complete permutation in both directions. Noncontiguous and
// genuinely multi-block permutations retain the established fallback.
inline std::vector<int> historyDetachBlock(const std::vector<int>& before,
    const std::vector<int>& after, const std::vector<Move>& recordedMoves) {
    if (recordedMoves.empty()) return {};
    for (const auto& recorded : recordedMoves) {
        if (historyBlockMove(before, after, recorded.ids) &&
            historyBlockMove(after, before, recorded.ids)) return recorded.ids;
    }
    return {};
}
// Only recorded, disjoint, contiguous blocks may use this path. Move them
// right-to-left in target order, proving every intermediate permutation.
inline std::optional<std::vector<Move>> historyDetachSequence(
    const std::vector<int>& from, const std::vector<int>& to,
    const std::vector<Move>& recorded) {
    if (recorded.size() < 2 || recorded.size() > 8 || from.size() != to.size() || from == to)
        return std::nullopt;
    const std::set<int> sourceIds(from.begin(), from.end()), targetIds(to.begin(), to.end());
    if (sourceIds.size() != from.size() || sourceIds != targetIds) return std::nullopt;
    std::set<int> seen;
    std::vector<std::pair<std::size_t, const Move*>> ordered;
    for (const auto& block : recorded) {
        if (block.ids.size() < 2) return std::nullopt;
        for (int id : block.ids) if (!seen.insert(id).second) return std::nullopt;
        const auto start = std::search(from.begin(), from.end(), block.ids.begin(), block.ids.end());
        const auto dest = std::search(to.begin(), to.end(), block.ids.begin(), block.ids.end());
        if (start == from.end() || dest == to.end() ||
            dest + static_cast<std::ptrdiff_t>(block.ids.size()) == to.end()) return std::nullopt;
        ordered.emplace_back(static_cast<std::size_t>(dest - to.begin()), &block);
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    auto current = from;
    std::vector<Move> result;
    for (const auto& [offset, block] : ordered) {
        const int anchor = to[offset + block->ids.size()];
        const auto first = std::search(current.begin(), current.end(), block->ids.begin(), block->ids.end());
        if (first == current.end()) return std::nullopt;
        if (first + static_cast<std::ptrdiff_t>(block->ids.size()) != current.end() &&
            *(first + static_cast<std::ptrdiff_t>(block->ids.size())) == anchor) continue;
        auto next = current;
        const auto index = first - current.begin();
        next.erase(next.begin() + index, next.begin() + index + static_cast<std::ptrdiff_t>(block->ids.size()));
        const auto insertAt = std::find(next.begin(), next.end(), anchor);
        if (insertAt == next.end()) return std::nullopt;
        next.insert(insertAt, block->ids.begin(), block->ids.end());
        auto verified = historyBlockMove(current, next, block->ids);
        if (!verified || verified->anchor != anchor) return std::nullopt;
        result.push_back(std::move(*verified));
        current = std::move(next);
    }
    if (current != to || result.size() < 2) return std::nullopt;
    return result;
}
} // namespace SubSeparator::MovementPlan
