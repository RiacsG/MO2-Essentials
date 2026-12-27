#pragma once

#include <array>
#include <cstddef>
#if __has_include("mo2_essentials_diagnostic_config.h")
#include "mo2_essentials_diagnostic_config.h"
#endif

// Shared by the native priority tree and the offline movement planner.
// A frame represents one open separator. Depth zero is a main separator.
// No model indexes, metadata writes or state survive a traversal.
namespace SubSeparator::Hierarchy {
inline constexpr std::size_t maximumDepth = 5;
// Both editions must read the same saved tree. The user preference only
// limits new nesting, never the depth that can be represented or restored.
inline constexpr std::size_t liveDepth = maximumDepth;

template<class Node, std::size_t MaxDepth = liveDepth>
class Path {
    static_assert(MaxDepth <= maximumDepth);
    struct Frame {
        Node header{};
        std::size_t directMods = 0;
    };
    std::array<Frame, MaxDepth + 1> frames_{};
    std::size_t used_ = 0;
    Node root_;
public:
    explicit Path(Node root) : root_(root) {}

    bool accepts(int depth) const {
        return depth >= 0 && static_cast<std::size_t>(depth) <= MaxDepth &&
            static_cast<std::size_t>(depth) <= used_;
    }

    // Native display tolerates stale depth metadata as in .2tjr.2a.
    // Transaction planning must check accepts() first and reject invalid input.
    Node separator(Node header, int requestedDepth) {
        const auto depth = accepts(requestedDepth)
            ? static_cast<std::size_t>(requestedDepth)
            : (requestedDepth <= 0 ? std::size_t{0} : (used_ < MaxDepth ? used_ : MaxDepth));
        const Node parent = depth == 0 ? root_ : frames_[depth - 1].header;
        frames_[depth] = {header, 0};
        used_ = depth + 1;
        return parent;
    }

    // A finite allowance covers direct ordinary mods. A closed child
    // cannot claim later mods. Resume at the nearest eligible ancestor.
    template<class ReadLimit>
    Node ordinaryMod(ReadLimit readLimit) {
        while (used_ > 1) {
            auto& frame = frames_[used_ - 1];
            const int limit = readLimit(frame.header);
            if (limit < 0 || frame.directMods < static_cast<std::size_t>(limit)) {
                ++frame.directMods;
                return frame.header;
            }
            --used_;
        }
        return used_ == 0 ? root_ : frames_[0].header;
    }
};
} // namespace SubSeparator::Hierarchy
