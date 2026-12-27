#pragma once
#include "branchplan.h"

// Interpret a manual selection without changing it. Eligibility is specific
// to the requested operation; an ignored header can still be a receiver.
namespace SubSeparator::SelectionPlan {
enum class Operation { Nest, Detach };
struct Resolved {
    std::vector<int> headers;
    std::vector<int> effectiveRows;
    std::vector<int> ignoredRows;
    MovementPlan::Layout expected;
};

// This resolver is deliberately pure. A whole selection is rejected when a
// missing ID, special entry, unrelated ordinary mod or unrepresentable
// ownership prevents a safe plan. Only intrinsically ineligible headers and
// redundant descendants of explicitly selected branches are ignored.
template<std::size_t Depth = Hierarchy::liveDepth>
std::optional<Resolved> resolve(const MovementPlan::Layout& layout,
                                const std::vector<int>& requested,
                                Operation operation, int admissionDepth = static_cast<int>(Depth)) {
    if (admissionDepth < 1 || admissionDepth > static_cast<int>(Depth)) return std::nullopt;
    using MovementPlan::Kind;
    const auto originalOwners = BranchPlan::readOwners<Depth>(layout);
    const std::set<int> requestedIds(requested.begin(), requested.end());
    if (!originalOwners || requestedIds.empty() || requestedIds.size() != requested.size())
        return std::nullopt;
    std::set<int> requestedHeaders;
    std::map<int, int> branchHeight;
    for (const auto& entry : layout) {
        if (entry.kind == Kind::Separator) {
            branchHeight.emplace(entry.id, entry.depth);
            for (int ancestorId = originalOwners->at(entry.id); ancestorId >= 0;
                 ancestorId = originalOwners->at(ancestorId))
                branchHeight.at(ancestorId) = std::max(branchHeight.at(ancestorId), entry.depth);
        }
        if (!requestedIds.contains(entry.id)) continue;
        if (entry.kind == Kind::Special) return std::nullopt;
        if (entry.kind == Kind::Separator) requestedHeaders.insert(entry.id);
    }
    if (requestedHeaders.empty()) return std::nullopt;
    const auto selectedAncestor = [&](int rowId, const std::set<int>& headers) {
        for (; rowId >= 0; rowId = originalOwners->at(rowId))
            if (headers.contains(rowId)) return true;
        return false;
    };
    for (int rowId : requestedIds) {
        if (!originalOwners->contains(rowId) || !selectedAncestor(rowId, requestedHeaders))
            return std::nullopt;
    }
    Resolved result;
    std::set<int> eligibleHeaders;
    std::map<int, int> precedingReceiver;
    // Parent rows always come first. Only the highest eligible selected
    // branch is operated on; its selected children cannot move twice.
    for (const auto& entry : layout) {
        if (entry.kind != Kind::Separator) continue;
        const int parentId = originalOwners->at(entry.id);
        if (selectedAncestor(parentId, eligibleHeaders)) continue;
        if (requestedHeaders.contains(entry.id)) {
            const bool allowed = operation == Operation::Detach
                ? parentId >= 0
                : branchHeight.at(entry.id) < admissionDepth &&
                  precedingReceiver.contains(parentId);
            if (allowed) {
                eligibleHeaders.insert(entry.id);
                result.headers.push_back(entry.id);
                continue;
            }
        }
        // Includes an ineligible selected sibling: it stays where it was
        // and can serve as receiver for later compatible siblings.
        precedingReceiver[parentId] = entry.id;
    }
    if (result.headers.empty()) return std::nullopt;
    for (int rowId : requestedIds) {
        (selectedAncestor(rowId, eligibleHeaders) ? result.effectiveRows : result.ignoredRows).push_back(rowId);
    }
    const auto action = operation == Operation::Nest ? BranchPlan::Action::Nest : BranchPlan::Action::Detach;
    auto expected = BranchPlan::plan<Depth>(layout, result.headers, action);
    if (!expected) return std::nullopt;
    result.expected = std::move(*expected);
    return result;
}
} // namespace SubSeparator::SelectionPlan
