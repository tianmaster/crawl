#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace ui
{
// Distribute a constrained extent without making zero-sized tracks visible,
// overflowing the parent, or requiring at least one pixel for every child.
inline std::vector<int> shrink_to_fit(const std::vector<int>& minima, int extent)
{
    std::vector<int> sizes(minima.size(), 0);
    int64_t total = 0;
    for (int value : minima)
        total += std::max(0, value);
    if (total == 0 || extent <= 0)
        return sizes;

    int64_t cumulative = 0;
    int allocated = 0;
    for (size_t i = 0; i < minima.size(); ++i)
    {
        cumulative += std::max(0, minima[i]);
        const int end = cumulative * extent / total;
        sizes[i] = end - allocated;
        allocated = end;
    }
    return sizes;
}
}
