#pragma once
#include "movementplan.h"
namespace SubSeparator::RestoreGuard {
using namespace MovementPlan;
// Only an independently verified pair permits a recovery preview.
// Unrepresentable saved depth alone cannot identify the intended parent.
inline int notice(const Layout& live,bool exactPair) {
    if (live.empty()) return 0;
    if (exactPair) return 1;
    return owners(live) ? 0 : 2;
}
// All layouts have already been mapped to the same live identity space.
// Native restore can leave the current depth sequence structurally invalid.
inline bool matches(const Layout& before, const Layout& after, const Layout& current) {
    if (before.empty() || before.size()!=after.size() || before.size()!=current.size() ||
        !owners(before) || !owners(after) || ids(before)==ids(after) || before==current)
        return false;
    std::map<int,Entry> moved;
    for (const auto& row: after) moved.emplace(row.id,row);
    for (size_t i=0; i<current.size(); ++i) {
        const auto& row=current[i];
        const auto& old=before[i];
        auto found=moved.find(row.id);
        if (row.id!=old.id || row.kind!=old.kind || found==moved.end() ||
            row!=found->second || (row.kind!=Kind::Separator && row!=old))
            return false;
    }
    return true;
}
}
