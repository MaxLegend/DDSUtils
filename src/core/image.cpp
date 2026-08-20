#include "image.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

// ---------------------------------------------------------------- sRGB tables

namespace {

struct SrgbTables
{
    float toLinear[256];
    // 4096-entry reverse LUT is accurate to well under half an 8-bit step.
    uint8_t toSrgb[4096];

    SrgbTables()
    {
        for (int i = 0; i < 256; ++i)
        {
            const double c = i / 255.0;
            toLinear[i] = static_cast<float>(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
        }
        for (int i = 0; i < 4096; ++i)
        {
            const double l = i / 4095.0;
            const double s = l <= 0.0031308 ? l * 12.92 : 1.055 * std::pow(l, 1.0 / 2.4) - 0.055;
            toSrgb[i] = static_cast<uint8_t>(std::lround(std::min(1.0, std::max(0.0, s)) * 255.0));
        }
    }
};

const SrgbTables& Tables()
{
    static const SrgbTables t;
    return t;
}

inline float SrgbToLinear(uint8_t v) { return Tables().toLinear[v]; }

inline uint8_t LinearToSrgb(float v)
{
    const int idx = static_cast<int>(std::lround(std::min(1.0f, std::max(0.0f, v)) * 4095.0f));
    return Tables().toSrgb[idx];
}

inline uint8_t ClampToByte(float v)
{
    return static_cast<uint8_t>(std::lround(std::min(255.0f, std::max(0.0f, v))));
}

std::wstring ToLower(std::wstring s)
{
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring ExtensionOf(const std::wstring& path)
{
    const size_t dot = path.find_last_of(L'.');
    const size_t sep = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (sep != std::wstring::npos && dot < sep)) return L"";
    return ToLower(path.substr(dot));
}

// ------------------------------------------------------------------ TGA input

// Minimal TGA reader: 24/32-bit uncompressed (type 2) and RLE (type 10), plus
// 8-bit grayscale (types 3/11). Substance/Quixel exports commonly land here and
// WIC ships no TGA codec.
bool LoadTga(const std::wstring& path, Image& out, std::wstring& error)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f)
    {
        error = L"cannot open file";
        return false;
    }

    uint8_t header[18] = {};
    if (std::fread(header, 1, sizeof(header), f) != sizeof(header))
    {
        std::fclose(f);
        error = L"damaged TGA (header too short)";
        return false;
    }

    const uint8_t idLength     = header[0];
    const uint8_t colorMapType = header[1];
    const uint8_t imageType    = header[2];
    const int width  = header[12] | (header[13] << 8);
    const int height = header[14] | (header[15] << 8);
    const uint8_t bpp        = header[16];
    const uint8_t descriptor = header[17];

    const bool rle       = (imageType == 10 || imageType == 11);
    const bool grayscale = (imageType == 3 || imageType == 11);

    if (colorMapType != 0 || (imageType != 2 && imageType != 3 && imageType != 10 && imageType != 11) ||
        width <= 0 || height <= 0 || (bpp != 8 && bpp != 24 && bpp != 32))
    {
        std::fclose(f);
        error = L"unsupported TGA variant (need 8/24/32 bit, no palette)";
        return false;
    }

    std::fseek(f, idLength, SEEK_CUR);

    const int channels = bpp / 8;
    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<uint8_t> raw(pixelCount * static_cast<size_t>(channels));

    bool ok = true;
    if (!rle)
    {
        ok = std::fread(raw.data(), 1, raw.size(), f) == raw.size();
    }
    else
    {
        size_t written = 0;
        uint8_t chunk[4] = {};
        while (written < pixelCount && ok)
        {
            const int packet = std::fgetc(f);
            if (packet == EOF) { ok = false; break; }
            const size_t count = static_cast<size_t>(packet & 0x7F) + 1;
            if (written + count > pixelCount) { ok = false; break; }

            if (packet & 0x80)
            {
                if (std::fread(chunk, 1, static_cast<size_t>(channels), f) != static_cast<size_t>(channels)) { ok = false; break; }
                for (size_t i = 0; i < count; ++i)
                    std::memcpy(&raw[(written + i) * static_cast<size_t>(channels)], chunk, static_cast<size_t>(channels));
            }
            else
            {
                const size_t bytes = count * static_cast<size_t>(channels);
                if (std::fread(&raw[written * static_cast<size_t>(channels)], 1, bytes, f) != bytes) { ok = false; break; }
            }
            written += count;
        }
    }
    std::fclose(f);

    if (!ok)
    {
        error = L"damaged TGA pixel data";
        return false;
    }

    out.allocate(width, height);
    const bool topDown = (descriptor & 0x20) != 0;

    for (int y = 0; y < height; ++y)
    {
        const int srcRow = topDown ? y : (height - 1 - y);
        for (int x = 0; x < width; ++x)
        {
            const uint8_t* s = &raw[(static_cast<size_t>(srcRow) * static_cast<size_t>(width) + static_cast<size_t>(x)) *
                                    static_cast<size_t>(channels)];
            uint8_t* d = out.at(x, y);
            if (grayscale)
            {
                d[0] = d[1] = d[2] = s[0];
                d[3] = 255;
            }
            else
            {
                d[0] = s[2];  // TGA stores BGR(A)
                d[1] = s[1];
                d[2] = s[0];
                d[3] = (channels == 4) ? s[3] : 255;
            }
        }
    }
    return true;
}

// ------------------------------------------------------------------ WIC input

template <typename T>
struct ComRef
{
    T* p = nullptr;
    ~ComRef() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    T* get() const { return p; }
};

bool LoadViaWic(const std::wstring& path, Image& out, std::wstring& error)
{
    ComRef<IWICImagingFactory> factory;
    HRESULT hr = ::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr))
    {
        error = L"WIC is not available";
        return false;
    }

    ComRef<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr))
    {
        error = L"unrecognised format (WIC could not open the file)";
        return false;
    }

    ComRef<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr))
    {
        error = L"cannot read image frame";
        return false;
    }

    ComRef<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr))
    {
        error = L"cannot create pixel converter";
        return false;
    }

    hr = converter->Initialize(frame.get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr))
    {
        error = L"cannot convert image to RGBA8";
        return false;
    }

    UINT w = 0, h = 0;
    converter->GetSize(&w, &h);
    if (w == 0 || h == 0)
    {
        error = L"image has zero size";
        return false;
    }

    out.allocate(static_cast<int>(w), static_cast<int>(h));
    hr = converter->CopyPixels(nullptr, w * 4u, static_cast<UINT>(out.pixels.size()), out.pixels.data());
    if (FAILED(hr))
    {
        error = L"cannot copy pixels";
        return false;
    }
    return true;
}

// ------------------------------------------------------------- resample core

struct AxisWeights
{
    int start = 0;
    int count = 0;
    std::vector<float> w;
};

std::vector<AxisWeights> BuildWeights(int srcSize, int dstSize)
{
    std::vector<AxisWeights> table(static_cast<size_t>(dstSize));
    const double scale = static_cast<double>(dstSize) / static_cast<double>(srcSize);
    const double filterScale = (scale < 1.0) ? scale : 1.0;  // widen the kernel when shrinking
    const double support = 1.0 / filterScale;

    for (int i = 0; i < dstSize; ++i)
    {
        const double center = (i + 0.5) / scale;
        int first = static_cast<int>(std::floor(center - support));
        int last  = static_cast<int>(std::ceil(center + support));
        first = std::max(first, 0);
        last  = std::min(last, srcSize - 1);

        AxisWeights& aw = table[static_cast<size_t>(i)];
        aw.start = first;
        aw.count = last - first + 1;
        aw.w.resize(static_cast<size_t>(aw.count));

        double sum = 0.0;
        for (int j = 0; j < aw.count; ++j)
        {
            const double d = std::fabs((first + j + 0.5) - center) * filterScale;
            const double weight = std::max(0.0, 1.0 - d);  // triangle kernel
            aw.w[static_cast<size_t>(j)] = static_cast<float>(weight);
            sum += weight;
        }
        if (sum <= 0.0)
        {
            aw.w.assign(static_cast<size_t>(aw.count), 0.0f);
            aw.w[0] = 1.0f;
        }
        else
        {
            for (float& weight : aw.w) weight = static_cast<float>(weight / sum);
        }
    }
    return table;
}

Image BoxHalve(const Image& src, MapDomain domain)
{
    const bool gamma = (domain == MapDomain::SrgbColor);
    Image dst;
    dst.allocate(std::max(1, src.width / 2), std::max(1, src.height / 2));

    for (int y = 0; y < dst.height; ++y)
    {
        for (int x = 0; x < dst.width; ++x)
        {
            const uint8_t* s00 = src.at(x * 2, y * 2);
            const uint8_t* s10 = src.at(x * 2 + 1, y * 2);
            const uint8_t* s01 = src.at(x * 2, y * 2 + 1);
            const uint8_t* s11 = src.at(x * 2 + 1, y * 2 + 1);
            uint8_t* d = dst.at(x, y);

            for (int c = 0; c < 3; ++c)
            {
                if (gamma)
                {
                    const float acc = SrgbToLinear(s00[c]) + SrgbToLinear(s10[c]) +
                                      SrgbToLinear(s01[c]) + SrgbToLinear(s11[c]);
                    d[c] = LinearToSrgb(acc * 0.25f);
                }
                else
                {
                    d[c] = static_cast<uint8_t>((static_cast<int>(s00[c]) + s10[c] + s01[c] + s11[c] + 2) / 4);
                }
            }
            d[3] = static_cast<uint8_t>((static_cast<int>(s00[3]) + s10[3] + s01[3] + s11[3] + 2) / 4);
        }
    }
    return dst;
}

}  // namespace

// ------------------------------------------------------------------ public API

bool IsSupportedImageExtension(const std::wstring& ext)
{
    static const wchar_t* kExts[] = { L".png", L".tga", L".jpg", L".jpeg", L".bmp",
                                      L".tif", L".tiff", L".jxr", L".hdp", L".wdp" };
    for (const wchar_t* e : kExts)
        if (ext == e) return true;
    return false;
}

bool LoadImageFile(const std::wstring& path, Image& out, std::wstring& error)
{
    const std::wstring ext = ExtensionOf(path);
    if (ext == L".tga")
        return LoadTga(path, out, error);
    return LoadViaWic(path, out, error);
}

Image Resample(const Image& src, int dstW, int dstH, MapDomain domain)
{
    dstW = std::max(1, dstW);
    dstH = std::max(1, dstH);

    if (dstW == src.width && dstH == src.height)
        return src;

    if (dstW * 2 == src.width && dstH * 2 == src.height)
    {
        Image halved = BoxHalve(src, domain);
        if (domain == MapDomain::NormalMap)
            RenormalizeNormalMap(halved);
        return halved;
    }

    const bool gamma = (domain == MapDomain::SrgbColor);
    const std::vector<AxisWeights> wx = BuildWeights(src.width, dstW);
    const std::vector<AxisWeights> wy = BuildWeights(src.height, dstH);

    // Horizontal pass into a float scratch buffer (linear light when gamma-correcting).
    std::vector<float> tmp(static_cast<size_t>(dstW) * static_cast<size_t>(src.height) * 4u);
    for (int y = 0; y < src.height; ++y)
    {
        for (int x = 0; x < dstW; ++x)
        {
            const AxisWeights& aw = wx[static_cast<size_t>(x)];
            float acc[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            for (int k = 0; k < aw.count; ++k)
            {
                const uint8_t* s = src.at(aw.start + k, y);
                const float weight = aw.w[static_cast<size_t>(k)];
                if (gamma)
                {
                    acc[0] += SrgbToLinear(s[0]) * weight;
                    acc[1] += SrgbToLinear(s[1]) * weight;
                    acc[2] += SrgbToLinear(s[2]) * weight;
                }
                else
                {
                    acc[0] += s[0] * weight;
                    acc[1] += s[1] * weight;
                    acc[2] += s[2] * weight;
                }
                acc[3] += s[3] * weight;
            }
            float* d = &tmp[(static_cast<size_t>(y) * static_cast<size_t>(dstW) + static_cast<size_t>(x)) * 4u];
            std::memcpy(d, acc, sizeof(acc));
        }
    }

    // Vertical pass.
    Image dst;
    dst.allocate(dstW, dstH);
    for (int y = 0; y < dstH; ++y)
    {
        const AxisWeights& aw = wy[static_cast<size_t>(y)];
        for (int x = 0; x < dstW; ++x)
        {
            float acc[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            for (int k = 0; k < aw.count; ++k)
            {
                const float* s = &tmp[(static_cast<size_t>(aw.start + k) * static_cast<size_t>(dstW) +
                                       static_cast<size_t>(x)) * 4u];
                const float weight = aw.w[static_cast<size_t>(k)];
                acc[0] += s[0] * weight;
                acc[1] += s[1] * weight;
                acc[2] += s[2] * weight;
                acc[3] += s[3] * weight;
            }
            uint8_t* d = dst.at(x, y);
            if (gamma)
            {
                d[0] = LinearToSrgb(acc[0]);
                d[1] = LinearToSrgb(acc[1]);
                d[2] = LinearToSrgb(acc[2]);
            }
            else
            {
                d[0] = ClampToByte(acc[0]);
                d[1] = ClampToByte(acc[1]);
                d[2] = ClampToByte(acc[2]);
            }
            d[3] = ClampToByte(acc[3]);
        }
    }

    if (domain == MapDomain::NormalMap)
        RenormalizeNormalMap(dst);

    return dst;
}

void RenormalizeNormalMap(Image& img)
{
    for (int y = 0; y < img.height; ++y)
    {
        for (int x = 0; x < img.width; ++x)
        {
            uint8_t* p = img.at(x, y);
            float v[3];
            for (int c = 0; c < 3; ++c) v[c] = p[c] / 127.5f - 1.0f;

            const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (len < 1e-4f)
            {
                p[0] = 128; p[1] = 128; p[2] = 255;
                continue;
            }
            for (int c = 0; c < 3; ++c)
                p[c] = ClampToByte((v[c] / len + 1.0f) * 127.5f);
        }
    }
}

std::vector<Image> BuildMipChain(Image base, MapDomain domain)
{
    std::vector<Image> mips;
    if (!base.valid()) return mips;

    if (domain == MapDomain::NormalMap)
        RenormalizeNormalMap(base);

    mips.push_back(std::move(base));
    while (mips.back().width > 1 || mips.back().height > 1)
    {
        const Image& prev = mips.back();
        Image next = Resample(prev, std::max(1, prev.width / 2), std::max(1, prev.height / 2), domain);
        mips.push_back(std::move(next));
    }
    return mips;
}

bool IsPowerOfTwo(int v)
{
    return v > 0 && (v & (v - 1)) == 0;
}

int NearestPowerOfTwo(int v)
{
    if (v < 1) return 1;
    int lower = 1;
    while (lower * 2 <= v) lower *= 2;
    const int upper = lower * 2;
    return (v - lower <= upper - v) ? lower : upper;
}
