#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

// Renderer-only geometry. One continuous visible traversal per main branch,
// with deliberate gaps only for real expand/collapse arrows.
namespace SubSeparator::GuidePlan {

inline int adaptiveOffset(int requested, int level, int capacity, int deepest) {
    if (deepest <= 1) return std::min(std::max(0, requested) * std::max(0, level), std::max(0, capacity));
    // Compress the spacing uniformly in a narrow column, instead of stacking
    // the deepest arrows at the same individually clamped offset.
    const int step = std::min(std::max(0, requested), std::max(0, capacity) / deepest);
    return step * std::clamp(level, 0, deepest);
}

enum class Shape { Vertical, Step, Bevel, Curve };
struct Segment {
    double fromX = 0, fromY = 0, toX = 0, toY = 0;
    Shape shape = Shape::Vertical;
};
struct Row {
    std::array<Segment, 3> segments{};
    std::size_t count = 0;
};

inline Row row(double previousX, double currentX, double height, bool arrow, int transition) {
    Row result;
    if (height <= 0) return result;
    const auto add = [&](double aX, double aY, double bX, double bY, Shape shape) {
        if (bY > aY) result.segments[result.count++] = {aX, aY, bX, bY, shape};
    };
    const double middle = height / 2.0;
    const double gap = arrow ? std::clamp(middle - 1.0, 0.0, 5.0) : 0.0;
    const double beforeArrow = arrow ? middle-gap : height;
    if (previousX != currentX) {
        const double run = std::min(beforeArrow, std::max(1.0, std::abs(currentX-previousX)));
        const auto shape = transition == 2 ? Shape::Curve : transition == 1 ? Shape::Bevel : Shape::Step;
        add(previousX, 0, currentX, run, shape);
        add(currentX, run, currentX, beforeArrow, Shape::Vertical);
    } else {
        add(currentX, 0, currentX, beforeArrow, Shape::Vertical);
    }
    if (arrow) add(currentX, middle+gap, currentX, height, Shape::Vertical);
    return result;
}

} // namespace SubSeparator::GuidePlan
