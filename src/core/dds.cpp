#include "dds.h"

#include <cstdio>
#include <cstring>

namespace {

#pragma pack(push, 1)
struct DdsPixelFormat
{
    uint32_t size;
    uint32_t flags;
    uint32_t fourCC;
    uint32_t rgbBitCount;
    uint32_t rBitMask;
    uint32_t gBitMask;
    uint32_t bBitMask;
    uint32_t aBitMask;
};

struct DdsHeader
{
    uint32_t size;
    uint32_t flags;
    uint32_t height;
    uint32_t width;
    uint32_t pitchOrLinearSize;
    uint32_t depth;
    uint32_t mipMapCount;
    uint32_t reserved1[11];
    DdsPixelFormat ddspf;
    uint32_t caps;
    uint32_t caps2;
    uint32_t caps3;
    uint32_t caps4;
    uint32_t reserved2;
};
#pragma pack(pop)

static_assert(sizeof(DdsHeader) == 124, "DDS header must be 124 bytes");
static_assert(sizeof(DdsPixelFormat) == 32, "DDS pixel format must be 32 bytes");

constexpr uint32_t kDdsdCaps        = 0x00000001;
constexpr uint32_t kDdsdHeight      = 0x00000002;
constexpr uint32_t kDdsdWidth       = 0x00000004;
constexpr uint32_t kDdsdPixelFormat = 0x00001000;
constexpr uint32_t kDdsdMipMapCount = 0x00020000;
constexpr uint32_t kDdsdLinearSize  = 0x00080000;

constexpr uint32_t kDdpfFourCC = 0x00000004;

constexpr uint32_t kCapsComplex = 0x00000008;
constexpr uint32_t kCapsTexture = 0x00001000;
constexpr uint32_t kCapsMipMap  = 0x00400000;

constexpr uint32_t kFourCcDxt5 = 0x35545844;  // 'DXT5'

}  // namespace

bool WriteDdsBc3(const std::wstring& path,
                 const std::vector<Image>& mips,
                 const BcOptions& options,
                 int threadCount,
                 std::wstring& error)
{
    if (mips.empty() || !mips.front().valid())
    {
        error = L"nothing to write";
        return false;
    }

    const Image& base = mips.front();

    DdsHeader header = {};
    header.size = sizeof(DdsHeader);
    header.flags = kDdsdCaps | kDdsdHeight | kDdsdWidth | kDdsdPixelFormat | kDdsdLinearSize;
    header.height = static_cast<uint32_t>(base.height);
    header.width = static_cast<uint32_t>(base.width);
    header.pitchOrLinearSize = static_cast<uint32_t>(Bc3SizeBytes(base.width, base.height));
    header.depth = 1;
    header.mipMapCount = static_cast<uint32_t>(mips.size());
    header.ddspf.size = sizeof(DdsPixelFormat);
    header.ddspf.flags = kDdpfFourCC;
    header.ddspf.fourCC = kFourCcDxt5;
    header.caps = kCapsTexture;

    if (mips.size() > 1)
    {
        header.flags |= kDdsdMipMapCount;
        header.caps |= kCapsComplex | kCapsMipMap;
    }

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f)
    {
        error = L"cannot create file";
        return false;
    }

    const uint32_t magic = 0x20534444;  // 'DDS '
    bool ok = std::fwrite(&magic, 1, sizeof(magic), f) == sizeof(magic) &&
              std::fwrite(&header, 1, sizeof(header), f) == sizeof(header);

    std::vector<uint8_t> blocks;
    for (size_t level = 0; ok && level < mips.size(); ++level)
    {
        CompressBC3(mips[level], options, blocks, threadCount);
        ok = std::fwrite(blocks.data(), 1, blocks.size(), f) == blocks.size();
    }

    if (std::fclose(f) != 0) ok = false;

    if (!ok)
    {
        error = L"disk write failed";
        ::_wremove(path.c_str());
        return false;
    }
    return true;
}
