#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>

namespace Tui {
struct ButtonPosition {
    std::size_t x, y, width;
};

// Coordinates are relative to the dialog's padded client area. Allow a
// shadow column between buttons and a shadow row between wrapped lines.
inline std::vector<ButtonPosition> buttonLayout(std::size_t dialogWidth,
                                                const std::vector<std::size_t> &labels,
                                                bool alignLast)
{
    const auto available = dialogWidth > 4 ? dialogWidth - 4 : 1;
    std::vector<ButtonPosition> positions;
    std::size_t used = 0, y = 0;
    for (const auto label : labels) {
        const auto width = std::min(available, label + 2);
        if (used && used + width > available) {
            used = 0;
            y += 2;
        }
        positions.push_back({2 + used, y, width});
        used += width + 1;
    }
    if (alignLast && !positions.empty())
        positions.back().x = 2 + available - positions.back().width;
    return positions;
}
}
