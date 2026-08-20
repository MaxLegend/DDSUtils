#include "sizing.h"

#include <algorithm>
#include <cmath>

#include "image.h"

PixelSize FitLongestSide(int width, int height, int limit)
{
    PixelSize size{ std::max(1, width), std::max(1, height) };
    if (limit <= 0) return size;

    const int longest = std::max(size.width, size.height);
    if (longest <= limit) return size;

    const double factor = static_cast<double>(limit) / static_cast<double>(longest);
    size.width = std::max(1, static_cast<int>(std::lround(size.width * factor)));
    size.height = std::max(1, static_cast<int>(std::lround(size.height * factor)));
    return size;
}

PixelSize SnapToPowerOfTwo(PixelSize size, int limit)
{
    size.width = NearestPowerOfTwo(size.width);
    size.height = NearestPowerOfTwo(size.height);

    if (limit > 0)
    {
        while (size.width > limit && size.width > 1) size.width /= 2;
        while (size.height > limit && size.height > 1) size.height /= 2;
    }
    return size;
}
