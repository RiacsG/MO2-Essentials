#pragma once

#include "movementplan.h"
#include "deepplan.h"

// Addition-only history reconciliation. IDs in all arguments have already
// been re-resolved against exact native identities, not historical row numbers.
namespace SubSeparator::HistoryPlan {
using MovementPlan::Entry;
using MovementPlan::Kind;
using MovementPlan::Layout;
using MovementPlan::Owners;
inline bool belongs(const Owners& owners, int id, int parent) {
    if (id == parent) return false;
    auto found = owners.find(id);
    while (found != owners.end() && found->second >= 0) {
        if (found->second == parent) return true;
        found = owners.find(found->second);
    }
    return false;
}
inline int directCount(const Owners& owners, int parent) {
    return static_cast<int>(std::count_if(owners.begin(), owners.end(), [parent](const auto& pair) {
        return pair.second == parent;
    }));
}

inline bool compatible(const Layout& baseline, const Layout& live) {
    const auto oldOwners = MovementPlan::owners(baseline);
    const auto liveOwners = MovementPlan::owners(live);
    if (!oldOwners || !liveOwners || live.size() < baseline.size()) return false;
    const auto additions = static_cast<int>(live.size() - baseline.size());
    std::size_t i = 0;
    for (const auto& e : live) {
        if (!oldOwners->contains(e.id)) {
            if (e.kind == Kind::Special) return false;
            continue;
        }
        if (i >= baseline.size()) return false;
        const auto& old = baseline[i++];
        if (old.id != e.id || old.kind != e.kind || old.depth != e.depth ||
            oldOwners->at(e.id) != liveOwners->at(e.id)) return false;
        if (old.limit == e.limit) continue;
        // Native installation can lock an unlimited separator to its
        // existing number of children and increment a finite limit.
        // Do not treat arbitrary changes to ownership metadata as additions.
        if (additions == 0 || e.kind != Kind::Separator || e.limit < 0) return false;
        if (old.limit >= 0) {
            if (e.limit < old.limit || e.limit - old.limit > additions) return false;
        } else {
            const int oldDirect = e.depth > 0 && DeepPlan::deep(baseline) ?
                DeepPlan::directMods(baseline, *oldOwners, e.id) : directCount(*oldOwners, e.id);
            const int liveDirect = e.depth > 0 && DeepPlan::deep(live) ?
                DeepPlan::directMods(live, *liveOwners, e.id) : directCount(*liveOwners, e.id);
            if (e.limit < oldDirect || e.limit > liveDirect) return false;
        }
    }
    return i == baseline.size();
}

inline std::optional<Layout> extend(const Layout& baseline, const Layout& live, const Layout& target) {
    if (!compatible(baseline, live) || target.size() != baseline.size()) return std::nullopt;
    if (baseline == target) return live;
    const auto oldOwners = MovementPlan::owners(baseline);
    const auto liveOwners = MovementPlan::owners(live);
    const auto targetOwners = MovementPlan::owners(target);
    if (!oldOwners || !liveOwners || !targetOwners) return std::nullopt;
    std::map<int, Entry> oldEntries, liveEntries;
    for (const auto& e : baseline) oldEntries.emplace(e.id, e);
    for (const auto& e : live) liveEntries.emplace(e.id, e);
    Layout result = target;
    for (auto& e : result) {
        const auto found = oldEntries.find(e.id);
        if (found == oldEntries.end() || found->second.kind != e.kind) return std::nullopt;
        if (e.kind == Kind::Separator && found->second.depth == e.depth &&
            found->second.limit == e.limit) e.limit = liveEntries.at(e.id).limit;
    }
    Owners intended = *targetOwners;
    // Keep a new row near its original next old row in an unchanged group.
    // In a changed group append it at the group's ownership boundary. New
    // headers and their new children are handled in native priority order.
    const auto members = [&](const Layout& layout, const Owners& owners, int parent) {
        std::vector<int> ids;
        for (const auto& entry : layout)
            if (oldEntries.contains(entry.id) && belongs(owners, entry.id, parent)) ids.push_back(entry.id);
        return ids;
    };
    for (std::size_t li = 0; li < live.size(); ++li) {
        auto e = live[li];
        if (oldEntries.contains(e.id)) continue;
        const int parent = liveOwners->at(e.id);
        if (e.kind == Kind::Special) return std::nullopt;
        if (parent >= 0) {
            const int p = MovementPlan::position(result, parent);
            if (p < 0 || result[static_cast<std::size_t>(p)].kind != Kind::Separator) return std::nullopt;
            if (e.kind == Kind::Separator) {
                const int depth = result[static_cast<std::size_t>(p)].depth + 1;
                if (depth > static_cast<int>(Hierarchy::liveDepth) ||
                    (Hierarchy::liveDepth == 1 && e.depth != depth)) return std::nullopt;
                e.depth = depth;
            }
        } else if (e.kind == Kind::Separator && e.depth != 0) return std::nullopt;
        std::size_t at = result.size();
        for (std::size_t j = 0; j < result.size(); ++j)
            if (result[j].kind == Kind::Special) { at = j; break; }

        if (parent >= 0) {
            // Group-end in the desired layout (do not infer ownership from
            // temporarily unadjusted limits during insertion).
            const auto parentPos = static_cast<std::size_t>(MovementPlan::position(result, parent));
            at = parentPos + 1;
            while (at < result.size() && belongs(intended, result[at].id, parent)) ++at;
            if (oldEntries.contains(parent) &&
                members(baseline, *oldOwners, parent) == members(target, *targetOwners, parent)) {
                for (std::size_t j = li + 1; j < live.size(); ++j) {
                    const auto& next = live[j];
                    if (!belongs(*liveOwners, next.id, parent)) break;
                    if (!oldEntries.contains(next.id)) continue;
                    const auto pos = MovementPlan::position(result, next.id);
                    if (pos >= 0) at = static_cast<std::size_t>(pos);
                    break;
                }
            }
        } else if (e.kind == Kind::Mod) {
            // Unowned regular rows must stay before the first main group.
            at = 0;
            while (at < result.size() && result[at].kind == Kind::Mod &&
                   intended.at(result[at].id) < 0) ++at;
            for (std::size_t j = li + 1; j < live.size(); ++j) {
                const auto& next = live[j];
                if (next.kind != Kind::Mod || liveOwners->at(next.id) >= 0) break;
                if (!oldEntries.contains(next.id) || !intended.contains(next.id) || intended.at(next.id) >= 0) continue;
                const auto pos = MovementPlan::position(result, next.id);
                if (pos >= 0) at = static_cast<std::size_t>(pos);
                break;
            }
        } else {
            // Independent new main: retain its next old main anchor when that
            // anchor remains independent, otherwise append before special rows.
            for (std::size_t j = li + 1; j < live.size(); ++j) {
                const auto& next = live[j];
                if (next.kind != Kind::Separator || next.depth != 0 || !oldEntries.contains(next.id)) continue;
                const int pos = MovementPlan::position(result, next.id);
                if (pos >= 0 && result[static_cast<std::size_t>(pos)].depth == 0) {
                    at = static_cast<std::size_t>(pos); break;
                }
            }
        }
        intended.emplace(e.id, parent);
        result.insert(result.begin() + static_cast<Layout::difference_type>(at), e);
    }
    std::set<int> mains;
    for (const auto& e : result) if (e.kind == Kind::Separator && e.depth == 0) mains.insert(e.id);
    if (DeepPlan::deep(baseline) || DeepPlan::deep(live) || DeepPlan::deep(result)) {
        const auto observed = MovementPlan::owners(result);
        if (!observed || !DeepPlan::fit(result, intended)) return std::nullopt;
    } else if (!MovementPlan::fitLimits(result, intended, mains)) return std::nullopt;
    // Prove all pre-existing rows still follow the exact historical order,
    // and that no row (including new additions) changed its intended owner.
    Layout projected;
    for (const auto& e : result)
        if (oldEntries.contains(e.id)) projected.push_back(e);
    if (MovementPlan::ids(projected) != MovementPlan::ids(target) ||
        MovementPlan::owners(result) != std::optional<Owners>(intended)) return std::nullopt;
    return result;
}
} // namespace SubSeparator::HistoryPlan
