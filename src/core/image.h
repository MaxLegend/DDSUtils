// Image container + loading/resampling/mip generation.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Always RGBA8, tightly packed, top-down.
struct Image
{
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;

    bool valid() const
    {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    }

    uint8_t* at(int x, int y)
    {
        return &pixels[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4u];
    }

    const uint8_t* at(int x, int y) const
    {
        return &pixels[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4u];
    }

    void allocate(int w, int h)
    {
        width = w;
        height = h;
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
    }
};

// How a map's values are to be interpreted while filtering.
//   SrgbColor  - perceptual color, mips must be averaged in linear light (what nvcompress does by default)
//   LinearData - PBR scalar data (AO/roughness/metallic/height); averaging must stay in linear 8-bit,
//                otherwise the map drifts brighter with every mip level
//   NormalMap  - linear vectors; averaged linearly, then renormalized so |xyz| stays 1.0 down the chain
enum class MapDomain
{
    SrgbColor,
    LinearData,
    NormalMap
};

// WIC handles png/jpg/bmp/tif/...; .tga is decoded by our own loader (WIC has no TGA codec).
bool LoadImageFile(const std::wstring& path, Image& out, std::wstring& error);

bool IsSupportedImageExtension(const std::wstring& extLowerWithDot);

// Separable triangle-filter resample. Exact 2x downscales take a box-filter fast path
// (same as the reference pipeline's mip filter).
Image Resample(const Image& src, int dstW, int dstH, MapDomain domain);

// mips[0] is the (possibly already resized) base level; chain runs down to 1x1.
std::vector<Image> BuildMipChain(Image base, MapDomain domain);

void RenormalizeNormalMap(Image& img);

int  NearestPowerOfTwo(int v);
bool IsPowerOfTwo(int v);
