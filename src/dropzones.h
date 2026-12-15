#pragma once

#include <optional>

namespace SubSeparator::DropZones {
// A real edge pixel is required so Qt's native drop classifier and its
// insertion indicator see exactly the same placement. Small/clipped rows
// are handled by the caller's unchanged native path.
constexpr std::optional<int> snappedOffset(int offset, int height, bool canNest) {
    if (height < 6 || offset < 0 || offset >= height) return std::nullopt;
    if (!canNest) return offset < height / 2 + height % 2 ? 0 : height - 1;
    const int edge = height / 3;
    if (offset < edge) return 0;
    if (offset >= height - edge) return height - 1;
    return height / 2;
}
} // namespace SubSeparator::DropZones
