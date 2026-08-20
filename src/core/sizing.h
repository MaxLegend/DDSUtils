// Resolution rules shared by both applications.
#pragma once

struct PixelSize
{
    int width = 0;
    int height = 0;

    bool operator==(const PixelSize& other) const
    {
        return width == other.width && height == other.height;
    }
};

// Scales an image down so its longest side is at most `limit`, keeping the aspect ratio
// intact: 512x256 becomes 256x128 at limit 256, and 128x64 at limit 128. A source that
// already fits is returned untouched - the converter never upscales, since inventing
// pixels only costs disk space.
PixelSize FitLongestSide(int width, int height, int limit);

// Rounds both sides to the nearest power of two, then halves until the limit is met.
PixelSize SnapToPowerOfTwo(PixelSize size, int limit);
