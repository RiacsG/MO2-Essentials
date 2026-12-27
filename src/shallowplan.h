#pragma once
#include "deepplan.h"

namespace SubSeparator::ShallowPlan {
using namespace MovementPlan;

struct Drop {
    Layout expected;
    int anchor;
};

// Preserve the native between-row insertion anchor, rather than rebuilding the
// list from a different tree traversal. Only explicitly selected rows move.
// Independent headers use the qualified shallow depth policy: a positional
// cross-main drop detaches; only an explicit on-header drop nests.
inline std::optional<Drop> plan(const Layout& before, const std::vector<int>& moving,
    int parent, int anchor, bool onHeader, bool automaticAdoption) {
    const auto original = owners(before);
    const std::set<int> selected(moving.begin(), moving.end());
    if (!original || DeepPlan::deep(before) || selected.empty() ||
        selected.size() != moving.size() || selected.contains(parent)) return std::nullopt;
    std::map<int, Entry> entries;
    int firstSpecial = -1;
    for (const auto& e : before) {
        entries.emplace(e.id, e);
        if (e.kind == Kind::Special && firstSpecial < 0) firstSpecial = e.id;
        if (firstSpecial >= 0 && e.kind != Kind::Special) return std::nullopt;
    }
    if (parent >= 0 && (!entries.contains(parent) || entries.at(parent).kind != Kind::Separator))
        return std::nullopt;
    if (onHeader && parent < 0) return std::nullopt;
    for (int id : moving)
        if (!entries.contains(id) || entries.at(id).kind == Kind::Special) return std::nullopt;
    if (anchor < 0) anchor = firstSpecial; // Native end sentinel; before protected tail.
    if (!entries.contains(anchor) ||
        (entries.at(anchor).kind == Kind::Special && anchor != firstSpecial))
        return std::nullopt;
    if (selected.contains(anchor)) {
        // An explicit drop onto a main appends at its subtree boundary. If
        // the next main is exactly the selected complete leaf group, the
        // native insertion anchor is its OWN header. Nesting that adjacent
        // group needs metadata only, not a priority move. Do not normalize
        // ordinary between-row drops, partial groups, or interior anchors.
        if (!onHeader || parent < 0 || entries.at(parent).depth != 0 ||
            anchor != moving.front() || entries.at(anchor).kind != Kind::Separator ||
            entries.at(anchor).depth != 0 ||
            DeepPlan::branches(before, {anchor}) != moving ||
            std::any_of(moving.begin() + 1, moving.end(), [&](int id) {
                return entries.at(id).kind != Kind::Mod;
            })) return std::nullopt;
        const auto targetBranch = DeepPlan::branches(before, {parent});
        const auto targetStart = position(before, parent);
        const auto sourceStart = position(before, anchor);
        if (targetStart < 0 || sourceStart < 0 ||
            static_cast<std::size_t>(targetStart) + targetBranch.size() !=
                static_cast<std::size_t>(sourceStart)) return std::nullopt;
        const auto sourceEnd = static_cast<std::size_t>(sourceStart) + moving.size();
        if (sourceEnd >= before.size()) return std::nullopt;
        for (std::size_t i = 0; i < moving.size(); ++i)
            if (before[static_cast<std::size_t>(sourceStart) + i].id != moving[i])
                return std::nullopt;
        // The first unselected row after the entire group is a stable
        // anchor for the existing moveBefore model; this is a no-op order.
        anchor = before[sourceEnd].id;
        if (selected.contains(anchor) ||
            (entries.at(anchor).kind == Kind::Special && anchor != firstSpecial))
            return std::nullopt;
    }
    auto proposed = moveBefore(before, Move{moving, anchor});
    if (!proposed) return std::nullopt;

    const auto mainOf = [&](int id) {
        if (id < 0) return -1;
        while (original->at(id) >= 0) id = original->at(id);
        return entries.at(id).kind == Kind::Separator ? id : -1;
    };
    const int targetMain = mainOf(parent);
    auto intended = *original;
    int currentMain = -1;
    // Only a single, complete main group can use the existing positional
    // main-adoption behavior. No header or sub-owned mod is implicitly adopted.
    int adoptingMain = -1;
    if (automaticAdoption && !onHeader) {
        const auto& first = entries.at(moving.front());
        if (first.kind == Kind::Separator && first.depth == 0 &&
            DeepPlan::branches(before, {first.id}) == moving)
            adoptingMain = first.id;
    }
    for (auto& e : *proposed) {
        if (e.kind == Kind::Separator) {
            if (selected.contains(e.id)) {
                const int oldOwner = original->at(e.id);
                if (oldOwner < 0 || !selected.contains(oldOwner)) {
                    const int depth = onHeader ? 1 :
                        (mainOf(e.id) == targetMain ? e.depth : 0);
                    if (onHeader && entries.at(parent).depth != 0) return std::nullopt;
                    intended[e.id] = depth == 0 ? -1 : (onHeader ? parent : oldOwner);
                    if (e.depth != depth) { e.depth = depth; e.limit = -1; }
                }
            }
            if (e.depth == 0) currentMain = e.id;
        } else if (e.kind == Kind::Mod && selected.contains(e.id) &&
            !selected.contains(original->at(e.id))) {
            // A native root-level insertion between main headers belongs
            // to the preceding main, not to an artificially loose root mod.
            intended[e.id] = parent < 0 ? currentMain : parent;
        }
    }
    // In Preserve membership, every unselected row's direct owner must
    // survive. In Automatic adoption, retain only the bounded historical
    // exception for ordinary direct mods of the destination main.
    const auto positional = owners(*proposed);
    if (!positional) return std::nullopt;
    if (adoptingMain >= 0 && targetMain >= 0 && targetMain != adoptingMain) {
        for (const auto& e : *proposed)
            if (e.kind == Kind::Mod && !selected.contains(e.id) &&
                original->at(e.id) == targetMain && positional->at(e.id) == adoptingMain)
                intended[e.id] = adoptingMain;
    }
    // A finite prefix must also track a deliberate direct-membership change
    // when there is currently no following loose row to expose a stale count.
    std::map<int, int> oldCounts, newCounts;
    for (const auto& e : before) if (e.kind == Kind::Mod) ++oldCounts[original->at(e.id)];
    for (const auto& e : *proposed) if (e.kind == Kind::Mod) ++newCounts[intended.at(e.id)];
    for (auto& e : *proposed)
        if (e.kind == Kind::Separator && e.depth > 0 &&
            (oldCounts[e.id] != newCounts[e.id] || entries.at(e.id).depth != e.depth))
            e.limit = newCounts[e.id];

    // Shared recursive limit solver changes only metadata needed to prove
    // exact ownership. If the requested native order cannot represent that
    // membership (e.g. a main inserted into another branch), refuse the drop.
    if (!DeepPlan::fit(*proposed, intended)) return std::nullopt;
    return Drop{std::move(*proposed), anchor};
}
} // namespace SubSeparator::ShallowPlan
