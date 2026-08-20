// End-to-end test: generates a source folder of PBR maps (real PNGs via WIC, plus one
// TGA), runs the same scan + convert code the GUI runs, then decodes the results back
// and checks that each channel ended up where it belongs.
//
// Usage: pipetest.exe <work-dir>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../src/core/bc3.h"
#include "../src/core/dds.h"
#include "../src/core/image.h"
#include "../src/core/maps.h"
#include "../src/core/sizing.h"
#include "../src/ddsbuilder/pipeline.h"
#include "../src/pngtodds/convert.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool condition, const std::string& what, const std::string& detail = std::string())
{
    std::printf("  [%s] %s%s%s\n", condition ? " ok " : "FAIL", what.c_str(),
                detail.empty() ? "" : " - ", detail.c_str());
    if (!condition) ++g_failures;
}

// Note: WritePixels with a hand-picked pixel format is a trap here - the PNG encoder
// only accepts BGRA at 8 bits per channel, SetPixelFormat silently substitutes it, and
// an RGBA buffer then lands on disk with red and blue swapped. Wrapping the pixels in an
// IWICBitmap and letting WriteSource convert is the version that actually round-trips.
bool SavePng(const Image& img, const std::wstring& path)
{
    IWICImagingFactory* factory = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return false;

    IWICBitmap* source = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool ok = false;

    if (SUCCEEDED(factory->CreateBitmapFromMemory(static_cast<UINT>(img.width), static_cast<UINT>(img.height),
                                                  GUID_WICPixelFormat32bppRGBA,
                                                  static_cast<UINT>(img.width) * 4,
                                                  static_cast<UINT>(img.pixels.size()),
                                                  const_cast<BYTE*>(img.pixels.data()), &source)) &&
        SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
        SUCCEEDED(frame->Initialize(nullptr)))
    {
        frame->SetSize(static_cast<UINT>(img.width), static_cast<UINT>(img.height));
        if (SUCCEEDED(frame->WriteSource(source, nullptr)) &&
            SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()))
        {
            ok = true;
        }
    }

    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (source) source->Release();
    factory->Release();
    return ok;
}

bool SaveTga32(const Image& img, const std::wstring& path)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;

    uint8_t header[18] = {};
    header[2] = 2;  // uncompressed true colour
    header[12] = static_cast<uint8_t>(img.width & 0xFF);
    header[13] = static_cast<uint8_t>((img.width >> 8) & 0xFF);
    header[14] = static_cast<uint8_t>(img.height & 0xFF);
    header[15] = static_cast<uint8_t>((img.height >> 8) & 0xFF);
    header[16] = 32;
    header[17] = 0x20;  // top-down
    std::fwrite(header, 1, sizeof(header), f);

    std::vector<uint8_t> row(static_cast<size_t>(img.width) * 4u);
    for (int y = 0; y < img.height; ++y)
    {
        for (int x = 0; x < img.width; ++x)
        {
            const uint8_t* s = img.at(x, y);
            uint8_t* d = &row[static_cast<size_t>(x) * 4u];
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3];
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
    return true;
}

Image MakeSolid(int size, uint8_t r, uint8_t g, uint8_t b)
{
    Image img;
    img.allocate(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
        {
            uint8_t* p = img.at(x, y);
            p[0] = r; p[1] = g; p[2] = b; p[3] = 255;
        }
    return img;
}

// Grayscale ramp along X or Y - lets the surface test prove which channel came from
// which source file.
Image MakeRamp(int size, bool horizontal)
{
    Image img;
    img.allocate(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
        {
            const uint8_t v = static_cast<uint8_t>(((horizontal ? x : y) * 255) / (size - 1));
            uint8_t* p = img.at(x, y);
            p[0] = p[1] = p[2] = v; p[3] = 255;
        }
    return img;
}

Image MakeSolidRect(int width, int height, uint8_t r, uint8_t g, uint8_t b)
{
    Image img;
    img.allocate(width, height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            uint8_t* p = img.at(x, y);
            p[0] = r; p[1] = g; p[2] = b; p[3] = 255;
        }
    return img;
}

Image MakeFlatNormal(int size)
{
    Image img;
    img.allocate(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
        {
            uint8_t* p = img.at(x, y);
            p[0] = 128; p[1] = 128; p[2] = 255; p[3] = 255;
        }
    return img;
}

// Minimal DDS reader: header sanity + mip0 decoded back to RGBA.
struct DdsInfo
{
    bool ok = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mipCount = 0;
    uint32_t fourCC = 0;
    size_t fileSize = 0;
    Image mip0;
};

DdsInfo ReadDds(const std::wstring& path)
{
    DdsInfo info;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return info;

    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> data(static_cast<size_t>(size > 0 ? size : 0));
    if (!data.empty() && std::fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
    std::fclose(f);

    if (data.size() < 128) return info;

    auto u32 = [&](size_t offset) {
        return static_cast<uint32_t>(data[offset]) | (static_cast<uint32_t>(data[offset + 1]) << 8) |
               (static_cast<uint32_t>(data[offset + 2]) << 16) | (static_cast<uint32_t>(data[offset + 3]) << 24);
    };

    info.fileSize = data.size();
    info.height = u32(12);
    info.width = u32(16);
    info.mipCount = u32(28);
    info.fourCC = u32(84);

    const size_t mip0Bytes = Bc3SizeBytes(static_cast<int>(info.width), static_cast<int>(info.height));
    if (data.size() < 128 + mip0Bytes) return info;

    DecompressBC3(data.data() + 128, static_cast<int>(info.width), static_cast<int>(info.height), info.mip0);
    info.ok = true;
    return info;
}

int Sample(const DdsInfo& dds, int x, int y, int channel)
{
    return dds.mip0.at(x, y)[channel];
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    const std::wstring work = (argc > 1) ? argv[1] : L"pipetest_work";
    const std::wstring src = work + L"\\src";
    const std::wstring out = work + L"\\src\\export";

    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(src, ec);

    const int size = 128;
    std::printf("Generating source maps in %ls\n", src.c_str());

    // Full set. AO ramps along X, roughness ramps along Y, metallic is a flat 200 -
    // any channel mix-up in the surface packer becomes obvious.
    Check(SavePng(MakeSolid(size, 200, 60, 40), src + L"\\brick-basecolor.png"), "brick-basecolor.png written");
    Check(SavePng(MakeFlatNormal(size), src + L"\\brick-normal.png"), "brick-normal.png written");
    Check(SavePng(MakeRamp(size, true), src + L"\\brick-ao.png"), "brick-ao.png written");
    Check(SavePng(MakeRamp(size, false), src + L"\\brick-roughness.png"), "brick-roughness.png written");
    Check(SavePng(MakeSolid(size, 200, 200, 200), src + L"\\brick-metallic.png"), "brick-metallic.png written");
    Check(SavePng(MakeSolid(size, 90, 90, 90), src + L"\\brick-displacement.png"), "brick-displacement.png written");

    // Partial set in TGA, with a different suffix spelling and no metallic map.
    Check(SaveTga32(MakeSolid(size, 30, 120, 200), src + L"\\stone_basecolor.tga"), "stone_basecolor.tga written");
    Check(SaveTga32(MakeFlatNormal(size), src + L"\\stone_normal.tga"), "stone_normal.tga written");
    Check(SaveTga32(MakeSolid(size, 111, 111, 111), src + L"\\stone_roughness.tga"), "stone_roughness.tga written");

    // Noise file that must be ignored by the scanner.
    Check(SavePng(MakeSolid(size, 1, 2, 3), src + L"\\readme_preview.png"), "unrelated file written");

    // Channel order, checked at the loader level before any compression is involved:
    // PNG goes through WIC, TGA through our own reader, and both must land as RGBA.
    std::printf("\nLoader channel order\n");
    {
        struct LoaderCase { const wchar_t* file; const char* what; };
        const LoaderCase loaderCases[] = {
            { L"\\brick-basecolor.png", "PNG loads as RGBA (200,60,40)" },
            { L"\\stone_basecolor.tga", "TGA loads as RGBA (30,120,200)" },
        };
        const int expected[2][3] = { { 200, 60, 40 }, { 30, 120, 200 } };

        for (int i = 0; i < 2; ++i)
        {
            Image loaded;
            std::wstring error;
            if (!LoadImageFile(src + loaderCases[i].file, loaded, error))
            {
                Check(false, loaderCases[i].what, "load failed");
                continue;
            }
            const uint8_t* p = loaded.at(8, 8);
            const bool match = p[0] == expected[i][0] && p[1] == expected[i][1] && p[2] == expected[i][2];
            Check(match, loaderCases[i].what,
                  "got " + std::to_string(p[0]) + "," + std::to_string(p[1]) + "," + std::to_string(p[2]));
        }
    }

    std::printf("\nScanning\n");
    JobSink sink;
    sink.log = [](LogLevel level, const std::wstring& text) {
        const char* tag = level == LogLevel::Error ? "ERR " : (level == LogLevel::Warning ? "WARN" : "    ");
        std::printf("    %s %ls\n", tag, text.c_str());
    };

    const std::vector<TextureSet> sets = ScanFolder(src, false, sink);
    Check(sets.size() == 2, "two sets discovered", "got " + std::to_string(sets.size()));

    bool namesOk = false;
    for (const TextureSet& set : sets)
        if (set.name == L"brick") namesOk = true;
    Check(namesOk, "set name extracted from 'brick-basecolor.png' as 'brick'");

    std::printf("\nConverting\n");
    ConvertOptions options;
    options.outputDir = out;
    options.includeDisplacement = true;
    options.overwrite = true;
    const JobResult result = RunConversion(sets, options, sink);

    Check(result.errors == 0, "no errors reported", "errors = " + std::to_string(result.errors));
    Check(result.filesWritten == 7, "7 files written (brick: 4, stone: 3)",
          "written = " + std::to_string(result.filesWritten));

    std::printf("\nVerifying output\n");
    const DdsInfo albedo = ReadDds(out + L"\\brick_albedo.dds");
    Check(albedo.ok, "brick_albedo.dds readable");
    if (albedo.ok)
    {
        Check(albedo.fourCC == 0x35545844, "albedo is DXT5");
        Check(albedo.width == 128 && albedo.height == 128, "albedo is 128x128");
        Check(albedo.mipCount == 8, "albedo has 8 mips", "got " + std::to_string(albedo.mipCount));
        const int r = Sample(albedo, 64, 64, 0);
        const int g = Sample(albedo, 64, 64, 1);
        const int b = Sample(albedo, 64, 64, 2);
        Check(std::abs(r - 200) <= 6 && std::abs(g - 60) <= 6 && std::abs(b - 40) <= 6,
              "albedo colour preserved",
              "got " + std::to_string(r) + "," + std::to_string(g) + "," + std::to_string(b));
    }

    const DdsInfo surface = ReadDds(out + L"\\brick_surface.dds");
    Check(surface.ok, "brick_surface.dds readable");
    if (surface.ok)
    {
        // R must follow the AO ramp (varies with x), G the roughness ramp (varies with y),
        // B must stay at the flat metallic value.
        const int rLeft = Sample(surface, 4, 64, 0);
        const int rRight = Sample(surface, 123, 64, 0);
        const int gTop = Sample(surface, 64, 4, 1);
        const int gBottom = Sample(surface, 64, 123, 1);
        const int bAny = Sample(surface, 64, 64, 2);

        Check(rLeft < 30 && rRight > 225, "red channel carries the AO ramp along X",
              "left " + std::to_string(rLeft) + " -> right " + std::to_string(rRight));
        Check(gTop < 30 && gBottom > 225, "green channel carries the roughness ramp along Y",
              "top " + std::to_string(gTop) + " -> bottom " + std::to_string(gBottom));
        Check(std::abs(bAny - 200) <= 6, "blue channel carries the flat metallic value",
              "got " + std::to_string(bAny));
        Check(Sample(surface, 64, 64, 3) == 255, "surface alpha is opaque");
    }

    const DdsInfo normal = ReadDds(out + L"\\brick_normal.dds");
    Check(normal.ok && normal.fourCC == 0x35545844, "brick_normal.dds is DXT5");

    const DdsInfo disp = ReadDds(out + L"\\brick_disp.dds");
    Check(disp.ok, "brick_disp.dds written when displacement is enabled");

    // The stone set has no metallic and no displacement map.
    Check(fs::exists(out + L"\\stone_albedo.dds"), "stone_albedo.dds written (from TGA source)");
    Check(fs::exists(out + L"\\stone_surface.dds"), "stone_surface.dds written despite missing metallic");
    Check(!fs::exists(out + L"\\stone_disp.dds"), "stone_disp.dds not written - no source map");

    const DdsInfo stoneSurface = ReadDds(out + L"\\stone_surface.dds");
    if (stoneSurface.ok)
    {
        Check(std::abs(Sample(stoneSurface, 64, 64, 0) - 255) <= 6,
              "missing AO falls back to 255", "got " + std::to_string(Sample(stoneSurface, 64, 64, 0)));
        Check(std::abs(Sample(stoneSurface, 64, 64, 1) - 111) <= 6,
              "roughness read from the TGA source", "got " + std::to_string(Sample(stoneSurface, 64, 64, 1)));
        Check(Sample(stoneSurface, 64, 64, 2) <= 6,
              "missing metallic falls back to 0", "got " + std::to_string(Sample(stoneSurface, 64, 64, 2)));
    }

    std::printf("\nName parsing\n");
    struct NameCase { const wchar_t* file; const wchar_t* expected; MapKind kind; };
    const NameCase cases[] = {
        { L"C:\\t\\brick-basecolor.png",    L"brick",        MapKind::Albedo },
        { L"C:\\t\\brick_wall-roughness.png", L"brick_wall", MapKind::Roughness },
        { L"C:\\t\\wood-ao.png",            L"wood",         MapKind::AO },
        { L"C:\\t\\wood_metallic.png",      L"wood",         MapKind::Metallic },
        { L"C:\\t\\panel-displacement.png", L"panel",        MapKind::Displacement },
        { L"C:\\t\\rust.normal.png",        L"rust",         MapKind::Normal },
    };
    for (const NameCase& c : cases)
    {
        MapKind kind = MapKind::Count;
        const std::wstring base = BaseNameFromFile(c.file, &kind);
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer), "%ls -> %ls", c.file, base.c_str());
        Check(base == c.expected && kind == c.kind, buffer);
    }

    // ---- PNGtoDDS Converter: proportional decimation and the 512/256/128 pack --------
    std::printf("\nProportional sizing\n");
    {
        struct SizeCase { int w, h, limit, wantW, wantH; };
        const SizeCase sizeCases[] = {
            { 512, 256, 512, 512, 256 },   // already fits
            { 512, 256, 256, 256, 128 },   // halved, aspect kept
            { 512, 256, 128, 128,  64 },   // quartered
            { 1024, 1024, 256, 256, 256 },
            { 256, 512, 128,  64, 128 },   // portrait
            { 200, 100, 512, 200, 100 },   // never upscaled
            { 512, 256,   0, 512, 256 },   // 0 = original
        };
        for (const SizeCase& c : sizeCases)
        {
            const PixelSize got = FitLongestSide(c.w, c.h, c.limit);
            char buffer[160];
            std::snprintf(buffer, sizeof(buffer), "%dx%d limited to %d -> %dx%d",
                          c.w, c.h, c.limit, got.width, got.height);
            Check(got.width == c.wantW && got.height == c.wantH, buffer);
        }
    }

    std::printf("\nCreate pack\n");
    {
        const std::wstring packSrc = work + L"\\pack";
        const std::wstring packOut = work + L"\\pack\\export";
        fs::create_directories(packSrc, ec);

        // Deliberately non-square, so a wrong implementation would produce square output.
        Check(SavePng(MakeSolidRect(512, 256, 180, 90, 60), packSrc + L"\\wall.png"),
              "non-square 512x256 source written");

        SimpleOptions packOptions;
        packOptions.outputDir = packOut;
        packOptions.createPack = true;
        packOptions.overwrite = true;

        const SimpleResult packResult = RunSimpleConversion({ packSrc + L"\\wall.png" }, packOptions, sink);
        Check(packResult.errors == 0, "pack conversion reported no errors");
        Check(packResult.filesWritten == 3, "three files written",
              "written = " + std::to_string(packResult.filesWritten));

        struct PackCase { const wchar_t* folder; int w, h; };
        const PackCase packCases[] = {
            { L"512", 512, 256 },
            { L"256", 256, 128 },
            { L"128", 128,  64 },
        };
        for (const PackCase& c : packCases)
        {
            const std::wstring path = packOut + L"\\" + c.folder + L"\\wall.dds";
            const DdsInfo dds = ReadDds(path);
            char buffer[160];
            std::snprintf(buffer, sizeof(buffer), "subfolder %ls holds %dx%d", c.folder, c.w, c.h);
            Check(dds.ok && static_cast<int>(dds.width) == c.w && static_cast<int>(dds.height) == c.h,
                  buffer,
                  dds.ok ? std::to_string(dds.width) + "x" + std::to_string(dds.height) : "not readable");
        }

        // Single-size mode drops the file straight into the export folder.
        SimpleOptions single;
        single.outputDir = packOut;
        single.size = 256;
        single.overwrite = true;
        const SimpleResult singleResult = RunSimpleConversion({ packSrc + L"\\wall.png" }, single, sink);
        Check(singleResult.filesWritten == 1, "single-size mode writes one file");
        const DdsInfo flat = ReadDds(packOut + L"\\wall.dds");
        Check(flat.ok && flat.width == 256 && flat.height == 128,
              "single-size 256 keeps the aspect ratio",
              flat.ok ? std::to_string(flat.width) + "x" + std::to_string(flat.height) : "not readable");
    }

    if (argc <= 2) fs::remove_all(work, ec);  // pass a second argument to keep the work dir
    std::printf("\n%s\n", g_failures == 0 ? "ALL CHECKS PASSED" : "FAILURES PRESENT");
    ::CoUninitialize();
    return g_failures == 0 ? 0 : 1;
}
