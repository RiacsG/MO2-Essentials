#pragma once
#include "deepplan.h"

// Profile-local suspension is an identity-based, metadata-only reconciliation.
// The live list is authoritative: no new order is ever generated here.
namespace SubSeparator::SuspensionPlan {
using namespace MovementPlan;
struct Result {
    Layout layout;
    int restored = 0;
    int flattened = 0;
    int changedBlocks = 0;
};

inline Layout flat(Layout rows) {
    for (auto& row : rows) if (row.kind == Kind::Separator) {
        row.depth = 0; row.limit = -1;
    }
    return rows;
}

// Both sequences use the same stable identity space (not native mod indexes).
// A missing or renamed separator is not silently reidentified by its position.
inline std::optional<Result> reconcile(const Layout& saved, const Layout& current) {
    const auto oldOwners = owners(saved);
    const auto oldFlat = owners(flat(saved));
    const auto nowFlat = owners(current);
    if (!oldOwners || !oldFlat || !nowFlat || current != flat(current)) return std::nullopt;
    // No native edits. Preserve even empty groups and finite ownership
    // bounds exactly, independently of the currently selected depth cap.
    if (flat(saved)==current) {
        Result exact{saved};
        for (const auto& row:saved)
            if (row.kind==Kind::Separator && row.depth>0) ++exact.restored;
        return exact;
    }
    std::map<int, Entry> old;
    std::map<int, int> oldPosition, oldRoot;
    std::map<int, int> oldDirect, resumedDirect;
    std::map<int, std::vector<int>> oldBlocks, newBlocks;
    int ordinal = 0;
    for (const auto& row : saved) {
        old.emplace(row.id, row);
        if (row.kind == Kind::Separator) {
            oldPosition[row.id] = ordinal++;
            const int p = oldOwners->at(row.id);
            oldRoot[row.id] = p < 0 ? row.id : oldRoot.at(p);
        } else if (row.kind == Kind::Mod) {
            oldBlocks[oldFlat->at(row.id)].push_back(row.id);
            ++oldDirect[oldOwners->at(row.id)];
        }
    }
    for (const auto& row : current) {
        if (old.contains(row.id) && old.at(row.id).kind != row.kind) return std::nullopt;
        if (row.kind == Kind::Mod) newBlocks[nowFlat->at(row.id)].push_back(row.id);
    }
    // Exact reordering among previously related headers is ambiguous. Do not
    // guess which separator the user dragged; leave conflicting headers main.
    std::map<int, std::vector<int>> currentRoots;
    std::set<int> ambiguous;
    for (const auto& row : current)
        if (row.kind == Kind::Separator && oldRoot.contains(row.id)) currentRoots[oldRoot.at(row.id)].push_back(row.id);
    for (const auto& [root, headers] : currentRoots) {
        (void)root;
        // Mark both ends of every inversion without comparing every pair.
        int highest=-1, lowest=ordinal;
        for (int id:headers) {
            const int pos=oldPosition.at(id);
            if (pos<highest) ambiguous.insert(id);
            highest=std::max(highest,pos);
        }
        for (auto it=headers.rbegin();it!=headers.rend();++it) {
            const int pos=oldPosition.at(*it);
            if (pos>lowest) ambiguous.insert(*it);
            lowest=std::min(lowest,pos);
        }
    }
    Result result{current};
    Owners intended = *nowFlat;
    std::vector<int> ancestry;
    std::map<int, int> restoredDepth;
    for (auto& row : result.layout) {
        if (row.kind == Kind::Separator) {
            int parent = -1;
            const auto previous = old.find(row.id);
            if (previous != old.end()) {
                const int p = oldOwners->at(row.id);
                const auto found = std::find(ancestry.begin(), ancestry.end(), p);
                if (p >= 0 && found != ancestry.end() && !ambiguous.contains(row.id) && !ambiguous.contains(p)) {
                    parent = p;
                    ancestry.erase(found + 1, ancestry.end());
                    row.depth = restoredDepth.at(parent) + 1;
                    row.limit = previous->second.limit;
                } else if (previous->second.depth == 0) row.limit = previous->second.limit;
            }
            if (parent < 0) ancestry.clear();
            ancestry.push_back(row.id);
            intended[row.id] = parent;
            restoredDepth[row.id] = row.depth;
        } else if (row.kind == Kind::Mod) {
            const int native = nowFlat->at(row.id);
            // If any membership/order in this flat block changed, native
            // ownership wins for that whole ambiguous block. Adjacent untouched
            // blocks still recover their exact old ownership if representable.
            if (old.contains(row.id) && oldFlat->at(row.id) == native &&
                oldBlocks[native] == newBlocks[native]) {
                const int p = oldOwners->at(row.id);
                if (p == native || (p >= 0 && std::find(ancestry.begin(), ancestry.end(), p) != ancestry.end()))
                    intended[row.id] = p;
            }
            ++resumedDirect[intended.at(row.id)];
        }
    }
    // Solve bounds independently per main branch. If a finite prefix cannot
    // encode both saved and native ownership without reordering, keep that
    // branch flat. Other proven branches are unaffected.
    for (std::size_t first = 0; first < result.layout.size();) {
        std::size_t last = first + 1;
        while (last < result.layout.size() &&
            !(result.layout[last].kind == Kind::Separator && result.layout[last].depth == 0) &&
            result.layout[last].kind != Kind::Special) ++last;
        Layout block(result.layout.begin() + static_cast<Layout::difference_type>(first),
                     result.layout.begin() + static_cast<Layout::difference_type>(last));
        Owners desired;
        for (const auto& row : block) desired.emplace(row.id, intended.at(row.id));
        // A stale finite limit can close a parent before its next child,
        // making even the first ownership walk in fit() fail. Count direct
        // mods by proven owner, including returns from deeper groups.
        for (auto& row : block) {
            if (row.kind != Kind::Separator || row.depth == 0 || row.limit < 0) continue;
            const int resumedModCount = resumedDirect[row.id];
            if (resumedModCount != oldDirect[row.id]) row.limit = resumedModCount;
        }
        if (!DeepPlan::fit(block, desired)) {
            block = flat(block);
            for (const auto& row : block) intended[row.id] = nowFlat->at(row.id);
        }
        std::copy(block.begin(), block.end(), result.layout.begin() + static_cast<Layout::difference_type>(first));
        first = last;
    }
    const auto finalOwners = owners(result.layout);
    if (!finalOwners || *finalOwners != intended || ids(result.layout) != ids(current)) return std::nullopt;
    for (const auto& row : result.layout) if (row.kind == Kind::Separator) {
        if (row.depth > 0) ++result.restored;
        else if (old.contains(row.id) && old.at(row.id).depth > 0) ++result.flattened;
        if (oldBlocks[row.id] != newBlocks[row.id]) ++result.changedBlocks;
    }
    return result;
}
} // namespace SubSeparator::SuspensionPlan
