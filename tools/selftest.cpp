// Console self-test for the conversion core. Not shipped with the GUI - it links the
// same image/bc3/dds sources and checks the things that silently go wrong in a DDS
// pipeline: block-encoder quality, constant-alpha byte layout, header compatibility
// with the game's own textures, mip-chain gamma drift and normal-map renormalisation.
//
// Usage: selftest.exe [path-to-reference.dds]

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/core/bc3.h"
#include "../src/core/dds.h"
#include "../src/core/image.h"

namespace {

int g_failures = 0;

void Check(bool condition, const char* what, const std::string& detail = std::string())
{
    std::printf("  [%s] %s%s%s\n", condition ? " ok " : "FAIL", what,
                detail.empty() ? "" : " - ", detail.c_str());
    if (!condition) ++g_failures;
}

uint32_t Rng(uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

// Gradients + blotches + noise: exercises smooth ramps, hard edges and dithered areas.
Image MakeTestImage(int size)
{
    Image img;
    img.allocate(size, size);
    uint32_t rng = 12345;
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            uint8_t* p = img.at(x, y);
            const int blotch = ((x / 37) + (y / 23)) % 3;
            p[0] = static_cast<uint8_t>((x * 255 / (size - 1)) ^ (blotch == 0 ? 0x20 : 0));
            p[1] = static_cast<uint8_t>((y * 255 / (size - 1)));
            p[2] = static_cast<uint8_t>(((x + y) * 255 / (2 * size - 2)) + (blotch == 2 ? 30 : 0));
            p[3] = 255;
            const int noise = static_cast<int>(Rng(rng) % 9) - 4;
            for (int c = 0; c < 3; ++c)
            {
                const int v = p[c] + noise;
                p[c] = static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
            }
        }
    }
    return img;
}

Image MakeNormalMap(int size)
{
    Image img;
    img.allocate(size, size);
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            // Bumpy surface: strong high-frequency slope so mip averaging really shortens
            // the vectors unless they are renormalised.
            const float nx = std::sin(x * 0.7f) * 0.6f;
            const float ny = std::cos(y * 0.7f) * 0.6f;
            const float nz = std::sqrt(std::max(0.05f, 1.0f - nx * nx - ny * ny));
            uint8_t* p = img.at(x, y);
            p[0] = static_cast<uint8_t>((nx + 1.0f) * 127.5f);
            p[1] = static_cast<uint8_t>((ny + 1.0f) * 127.5f);
            p[2] = static_cast<uint8_t>((nz + 1.0f) * 127.5f);
            p[3] = 255;
        }
    }
    return img;
}

double Psnr(const Image& a, const Image& b, int channels)
{
    double mse = 0.0;
    size_t count = 0;
    for (int y = 0; y < a.height; ++y)
    {
        for (int x = 0; x < a.width; ++x)
        {
            const uint8_t* pa = a.at(x, y);
            const uint8_t* pb = b.at(x, y);
            for (int c = 0; c < channels; ++c)
            {
                const double d = static_cast<double>(pa[c]) - pb[c];
                mse += d * d;
                ++count;
            }
        }
    }
    if (count == 0) return 0.0;
    mse /= static_cast<double>(count);
    if (mse <= 0.0) return 99.0;
    return 10.0 * std::log10(255.0 * 255.0 / mse);
}

double MeanValue(const Image& img)
{
    double sum = 0.0;
    for (int y = 0; y < img.height; ++y)
        for (int x = 0; x < img.width; ++x)
            for (int c = 0; c < 3; ++c)
                sum += img.at(x, y)[c];
    return sum / (static_cast<double>(img.width) * img.height * 3.0);
}

double MeanVectorLength(const Image& img)
{
    double sum = 0.0;
    for (int y = 0; y < img.height; ++y)
    {
        for (int x = 0; x < img.width; ++x)
        {
            const uint8_t* p = img.at(x, y);
            const double vx = p[0] / 127.5 - 1.0;
            const double vy = p[1] / 127.5 - 1.0;
            const double vz = p[2] / 127.5 - 1.0;
            sum += std::sqrt(vx * vx + vy * vy + vz * vz);
        }
    }
    return sum / (static_cast<double>(img.width) * img.height);
}

std::vector<uint8_t> ReadFile(const std::wstring& path)
{
    std::vector<uint8_t> data;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return data;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size > 0)
    {
        data.resize(static_cast<size_t>(size));
        if (std::fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
    }
    std::fclose(f);
    return data;
}

uint32_t ReadU32(const std::vector<uint8_t>& data, size_t offset)
{
    return static_cast<uint32_t>(data[offset]) | (static_cast<uint32_t>(data[offset + 1]) << 8) |
           (static_cast<uint32_t>(data[offset + 2]) << 16) | (static_cast<uint32_t>(data[offset + 3]) << 24);
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    std::printf("BC3 encoder\n");
    {
        const Image src = MakeTestImage(256);
        std::vector<uint8_t> blocks;
        BcOptions options;
        CompressBC3(src, options, blocks, 4);

        Image decoded;
        DecompressBC3(blocks.data(), src.width, src.height, decoded);

        const double psnr = Psnr(src, decoded, 3);
        Check(psnr > 34.0, "RGB PSNR after round-trip", "PSNR = " + std::to_string(psnr) + " dB");
        Check(blocks.size() == Bc3SizeBytes(256, 256), "compressed size is 16 bytes per block");

        // Single-thread and multi-thread must agree bit for bit.
        std::vector<uint8_t> single;
        CompressBC3(src, options, single, 1);
        Check(single == blocks, "multithreaded output matches single-threaded");
    }

    std::printf("\nConstant alpha block layout\n");
    {
        Image flat;
        flat.allocate(8, 8);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
            {
                uint8_t* p = flat.at(x, y);
                p[0] = 128; p[1] = 128; p[2] = 255; p[3] = 255;
            }

        std::vector<uint8_t> blocks;
        BcOptions options;
        options.perceptual = false;
        CompressBC3(flat, options, blocks, 1);

        bool layoutOk = blocks[0] == 255 && blocks[1] == 255;
        for (int i = 2; i < 8; ++i) layoutOk = layoutOk && blocks[i] == 0;
        Check(layoutOk, "opaque block encodes as ff ff 00 00 00 00 00 00 (same as game textures)");
    }

    std::printf("\nAlpha gradient fidelity\n");
    {
        Image img;
        img.allocate(64, 64);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
            {
                uint8_t* p = img.at(x, y);
                p[0] = p[1] = p[2] = 200;
                p[3] = static_cast<uint8_t>(x * 4);
            }

        std::vector<uint8_t> blocks;
        BcOptions options;
        CompressBC3(img, options, blocks, 1);
        Image decoded;
        DecompressBC3(blocks.data(), 64, 64, decoded);

        double maxErr = 0.0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                maxErr = (std::max)(maxErr, std::fabs(static_cast<double>(img.at(x, y)[3]) - decoded.at(x, y)[3]));
        Check(maxErr <= 2.0, "alpha ramp reproduced within 2/255", "max error = " + std::to_string(maxErr));
    }

    std::printf("\nMip chain\n");
    {
        // Linear data (roughness/metallic/surface): the mean must not drift, which is what
        // gamma-space averaging would cause.
        Image data;
        data.allocate(256, 256);
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x)
            {
                uint8_t* p = data.at(x, y);
                const uint8_t v = static_cast<uint8_t>(((x / 2 + y / 2) % 2) ? 40 : 200);
                p[0] = p[1] = p[2] = v;
                p[3] = 255;
            }

        const double baseMean = MeanValue(data);
        const std::vector<Image> mips = BuildMipChain(data, MapDomain::LinearData);
        Check(mips.size() == 9, "256x256 produces 9 mip levels", "got " + std::to_string(mips.size()));

        double worstDrift = 0.0;
        for (size_t i = 1; i < mips.size(); ++i)
            worstDrift = (std::max)(worstDrift, std::fabs(MeanValue(mips[i]) - baseMean));
        Check(worstDrift < 3.0, "linear data keeps its mean down the chain",
              "max drift = " + std::to_string(worstDrift));

        // sRGB colour must be averaged in linear light: a 0/255 checkerboard averages to
        // ~188 in sRGB, not to 128.
        Image color;
        color.allocate(64, 64);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
            {
                uint8_t* p = color.at(x, y);
                const uint8_t v = ((x + y) % 2) ? 255 : 0;
                p[0] = p[1] = p[2] = v;
                p[3] = 255;
            }
        const std::vector<Image> colorMips = BuildMipChain(color, MapDomain::SrgbColor);
        const double mean1 = MeanValue(colorMips[1]);
        Check(mean1 > 180.0 && mean1 < 195.0, "sRGB mips are averaged in linear light",
              "mip1 mean = " + std::to_string(mean1));

        // Normal maps must stay unit length at every level.
        const std::vector<Image> normalMips = BuildMipChain(MakeNormalMap(256), MapDomain::NormalMap);
        double worstLength = 1.0;
        for (const Image& mip : normalMips)
        {
            const double length = MeanVectorLength(mip);
            if (std::fabs(length - 1.0) > std::fabs(worstLength - 1.0)) worstLength = length;
        }
        Check(std::fabs(worstLength - 1.0) < 0.02, "normal mips stay unit length",
              "worst mean length = " + std::to_string(worstLength));
    }

    std::printf("\nDDS output\n");
    {
        const std::wstring path = L"selftest_out.dds";
        const std::vector<Image> mips = BuildMipChain(MakeTestImage(512), MapDomain::SrgbColor);
        BcOptions options;
        std::wstring error;
        const bool written = WriteDdsBc3(path, mips, options, 4, error);
        Check(written, "512x512 DDS written");

        const std::vector<uint8_t> file = ReadFile(path);
        Check(file.size() == 349680, "file size matches a 512x512 DXT5 texture with full mips",
              "size = " + std::to_string(file.size()));

        if (file.size() >= 128)
        {
            Check(ReadU32(file, 0) == 0x20534444, "magic 'DDS '");
            Check(ReadU32(file, 4) == 124, "header size 124");
            Check(ReadU32(file, 8) == 0x000A1007, "header flags 0x000A1007");
            Check(ReadU32(file, 12) == 512 && ReadU32(file, 16) == 512, "512 x 512");
            Check(ReadU32(file, 20) == 262144, "linear size 262144");
            Check(ReadU32(file, 28) == 10, "10 mip levels");
            Check(ReadU32(file, 84) == 0x35545844, "FourCC 'DXT5'");
            Check(ReadU32(file, 108) == 0x00401008, "caps 0x00401008");
        }

        if (argc > 1)
        {
            const std::vector<uint8_t> reference = ReadFile(argv[1]);
            if (reference.size() >= 128)
            {
                bool same = true;
                // Compare everything except dwReserved1 (offsets 32..75), which only carries
                // the writing tool's signature.
                for (size_t i = 0; i < 128; ++i)
                {
                    if (i >= 32 && i < 76) continue;
                    if (file[i] != reference[i]) { same = false; break; }
                }
                Check(same, "header matches the game's reference texture byte for byte");
                Check(file.size() == reference.size(), "same total file size as the reference");
            }
            else
            {
                std::printf("  [skip] reference file could not be read\n");
            }
        }
        ::_wremove(path.c_str());
    }

    std::printf("\n%s\n", g_failures == 0 ? "ALL CHECKS PASSED" : "FAILURES PRESENT");
    return g_failures == 0 ? 0 : 1;
}
