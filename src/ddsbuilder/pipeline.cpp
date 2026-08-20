#include "pipeline.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>

#include "../core/bc3.h"
#include "../core/dds.h"
#include "../core/image.h"
#include "../core/sizing.h"
#include "../core/strutil.h"

namespace fs = std::filesystem;

namespace {

// Reads one scalar map. These are grayscale by convention, so the red channel is the
// value; taking a luminance here would only add rounding noise.
bool LoadScalarMap(const std::wstring& path, Image& out, const JobSink& sink, const wchar_t* what)
{
    std::wstring error;
    if (!LoadImageFile(path, out, error))
    {
        sink.say(LogLevel::Error, Format(L"      %s: cannot load (%s)", what, error.c_str()));
        return false;
    }
    return true;
}

PixelSize ResolveTargetSize(int width, int height, const ConvertOptions& options)
{
    PixelSize size = FitLongestSide(width, height, options.maxSize);
    if (options.forcePowerOfTwo)
        size = SnapToPowerOfTwo(size, options.maxSize);
    return size;
}

bool EnsureDirectory(const std::wstring& dir)
{
    std::error_code ec;
    if (fs::exists(dir, ec)) return true;
    fs::create_directories(dir, ec);
    return !ec;
}

// Compresses one finished RGBA image into a .dds.
bool EmitDds(Image image,
             MapDomain domain,
             bool perceptual,
             const std::wstring& outPath,
             const ConvertOptions& options,
             const JobSink& sink,
             const wchar_t* label,
             JobResult& result)
{
    if (!options.overwrite)
    {
        std::error_code ec;
        if (fs::exists(outPath, ec))
        {
            sink.say(LogLevel::Info, Format(L"      %s: skipped, file already exists", label));
            return true;
        }
    }

    const PixelSize target = ResolveTargetSize(image.width, image.height, options);
    if (target.width != image.width || target.height != image.height)
    {
        sink.say(LogLevel::Info, Format(L"      %s: resizing %dx%d -> %dx%d",
                                        label, image.width, image.height, target.width, target.height));
        image = Resample(image, target.width, target.height, domain);
    }
    else if (!IsPowerOfTwo(image.width) || !IsPowerOfTwo(image.height))
    {
        sink.say(LogLevel::Warning, Format(L"      %s: %dx%d is not a power of two",
                                           label, image.width, image.height));
        ++result.warnings;
    }

    const int width = image.width;
    const int height = image.height;
    const std::vector<Image> mips = BuildMipChain(std::move(image), domain);

    BcOptions bc;
    bc.perceptual = perceptual;

    std::wstring error;
    if (!WriteDdsBc3(outPath, mips, bc, options.threadCount, error))
    {
        sink.say(LogLevel::Error, Format(L"      %s: %s", label, error.c_str()));
        ++result.errors;
        return false;
    }

    sink.say(LogLevel::Good, Format(L"      %s -> %s  (%dx%d, DXT5, %d mips)",
                                    label, FileName(outPath).c_str(), width, height,
                                    static_cast<int>(mips.size())));
    ++result.filesWritten;
    return true;
}

// Loads a single-map output (albedo / normal / disp) and writes it.
void EmitSimpleMap(const TextureSet& set,
                   MapKind kind,
                   const wchar_t* label,
                   const wchar_t* suffix,
                   bool forceOpaque,
                   const ConvertOptions& options,
                   const JobSink& sink,
                   JobResult& result)
{
    if (!set.has(kind))
    {
        sink.say(LogLevel::Warning, Format(L"      %s: map not found, file not created", label));
        ++result.warnings;
        return;
    }

    Image image;
    std::wstring error;
    if (!LoadImageFile(set.path(kind), image, error))
    {
        sink.say(LogLevel::Error, Format(L"      %s: cannot load (%s)", label, error.c_str()));
        ++result.errors;
        return;
    }

    if (forceOpaque)
    {
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x)
                image.at(x, y)[3] = 255;
    }

    EmitDds(std::move(image), DomainForMapKind(kind), PerceptualForMapKind(kind),
            JoinPath(options.outputDir, set.name + suffix), options, sink, label, result);
}

// R = ambient occlusion, G = roughness, B = metallic.
void EmitSurfaceMap(const TextureSet& set, const ConvertOptions& options, const JobSink& sink, JobResult& result)
{
    Image ao, roughness, metallic;
    const bool haveAO = set.has(MapKind::AO) && LoadScalarMap(set.path(MapKind::AO), ao, sink, L"ao");
    const bool haveRough = set.has(MapKind::Roughness) &&
                           LoadScalarMap(set.path(MapKind::Roughness), roughness, sink, L"roughness");
    const bool haveMetal = set.has(MapKind::Metallic) &&
                           LoadScalarMap(set.path(MapKind::Metallic), metallic, sink, L"metallic");

    if (!haveAO && !haveRough && !haveMetal)
    {
        sink.say(LogLevel::Warning, L"      surface: no ao/roughness/metallic map at all, file not created");
        ++result.warnings;
        return;
    }

    int width = 0;
    int height = 0;
    if (haveAO)    { width = std::max(width, ao.width);        height = std::max(height, ao.height); }
    if (haveRough) { width = std::max(width, roughness.width); height = std::max(height, roughness.height); }
    if (haveMetal) { width = std::max(width, metallic.width);  height = std::max(height, metallic.height); }

    // Scalar PBR data: resample linearly, never through the sRGB curve.
    if (haveAO && (ao.width != width || ao.height != height))
        ao = Resample(ao, width, height, MapDomain::LinearData);
    if (haveRough && (roughness.width != width || roughness.height != height))
        roughness = Resample(roughness, width, height, MapDomain::LinearData);
    if (haveMetal && (metallic.width != width || metallic.height != height))
        metallic = Resample(metallic, width, height, MapDomain::LinearData);

    if (!haveAO)
    {
        sink.say(LogLevel::Warning, Format(L"      surface: no ao, red channel filled with constant %d",
                                           static_cast<int>(options.defaultAO)));
        ++result.warnings;
    }
    if (!haveRough)
    {
        sink.say(LogLevel::Warning, Format(L"      surface: no roughness, green channel filled with constant %d",
                                           static_cast<int>(options.defaultRoughness)));
        ++result.warnings;
    }
    if (!haveMetal)
    {
        sink.say(LogLevel::Warning, Format(L"      surface: no metallic, blue channel filled with constant %d",
                                           static_cast<int>(options.defaultMetallic)));
        ++result.warnings;
    }

    Image surface;
    surface.allocate(width, height);
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            uint8_t* d = surface.at(x, y);
            d[0] = haveAO ? ao.at(x, y)[0] : options.defaultAO;
            d[1] = haveRough ? roughness.at(x, y)[0] : options.defaultRoughness;
            d[2] = haveMetal ? metallic.at(x, y)[0] : options.defaultMetallic;
            d[3] = 255;
        }
    }

    EmitDds(std::move(surface), MapDomain::LinearData, /*perceptual=*/false,
            JoinPath(options.outputDir, set.name + L"_surface.dds"), options, sink, L"surface", result);
}

void ProcessSet(const TextureSet& set, const ConvertOptions& options, const JobSink& sink, JobResult& result)
{
    sink.say(LogLevel::Info, Format(L"[ %s ]", set.name.c_str()));

    EmitSimpleMap(set, MapKind::Albedo, L"albedo", L"_albedo.dds", /*forceOpaque=*/false,
                  options, sink, result);
    if (sink.cancelled()) return;

    // Normals are vectors: no perceptual weighting, no gamma-space mip averaging, and
    // every mip renormalised so the map does not flatten out at a distance.
    EmitSimpleMap(set, MapKind::Normal, L"normal", L"_normal.dds", /*forceOpaque=*/true,
                  options, sink, result);
    if (sink.cancelled()) return;

    EmitSurfaceMap(set, options, sink, result);
    if (sink.cancelled()) return;

    if (options.includeDisplacement)
    {
        EmitSimpleMap(set, MapKind::Displacement, L"disp", L"_disp.dds", /*forceOpaque=*/true,
                      options, sink, result);
    }
}

}  // namespace

std::vector<TextureSet> ScanFolder(const std::wstring& folder, bool recursive, const JobSink& sink)
{
    std::vector<TextureSet> sets;
    std::error_code ec;

    if (!fs::exists(folder, ec) || !fs::is_directory(folder, ec))
    {
        sink.say(LogLevel::Error, L"Folder not found: " + folder);
        return sets;
    }

    // Keyed by lowercase "dir|name" so identically named sets in different folders stay
    // separate when scanning recursively.
    std::map<std::wstring, size_t> index;
    std::vector<fs::path> files;

    auto collect = [&](const fs::directory_entry& entry) {
        if (!entry.is_regular_file()) return;
        if (IsSupportedImageExtension(ToLower(entry.path().extension().wstring())))
            files.push_back(entry.path());
    };

    if (recursive)
    {
        for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec))
        {
            if (ec) break;
            collect(*it);
        }
    }
    else
    {
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec))
        {
            if (ec) break;
            collect(*it);
        }
    }

    std::sort(files.begin(), files.end());

    for (const fs::path& file : files)
    {
        MapKind kind = MapKind::Count;
        const std::wstring base = BaseNameFromFile(file.wstring(), &kind);
        if (kind == MapKind::Count)
        {
            sink.say(LogLevel::Info, L"  skipped (no known suffix): " + file.filename().wstring());
            continue;
        }

        const std::wstring key = ToLower(file.parent_path().wstring() + L"|" + base);
        auto found = index.find(key);
        if (found == index.end())
        {
            TextureSet set;
            set.name = base;
            set.sourceDir = file.parent_path().wstring();
            index.emplace(key, sets.size());
            sets.push_back(std::move(set));
            found = index.find(key);
        }

        std::wstring& slot = sets[found->second].sourcePaths[static_cast<int>(kind)];
        if (!slot.empty())
        {
            sink.say(LogLevel::Warning,
                     Format(L"  set \"%s\" has several files for %s, keeping: %s",
                            sets[found->second].name.c_str(), MapKindLabel(kind), FileName(slot).c_str()));
            continue;
        }
        slot = file.wstring();
    }

    return sets;
}

JobResult RunConversion(const std::vector<TextureSet>& sets, const ConvertOptions& options, const JobSink& sink)
{
    JobResult result;

    // WIC lives on COM; the worker thread needs its own apartment.
    const HRESULT coInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(coInit);

    ConvertOptions opts = options;
    if (opts.threadCount <= 0)
        opts.threadCount = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    opts.outputDir = Trim(opts.outputDir);

    if (opts.outputDir.empty())
    {
        sink.say(LogLevel::Error, L"No export folder specified.");
        ++result.errors;
    }
    else if (!EnsureDirectory(opts.outputDir))
    {
        sink.say(LogLevel::Error, L"Cannot create export folder: " + opts.outputDir);
        ++result.errors;
    }
    else
    {
        sink.say(LogLevel::Info, Format(L"Export folder: %s", opts.outputDir.c_str()));
        sink.say(LogLevel::Info, Format(L"Compression threads: %d", opts.threadCount));
        sink.say(LogLevel::Info, L"");

        for (size_t i = 0; i < sets.size(); ++i)
        {
            if (sink.cancelled())
            {
                sink.say(LogLevel::Warning, L"Cancelled by user.");
                break;
            }

            ProcessSet(sets[i], opts, sink, result);
            ++result.setsProcessed;
            sink.step(static_cast<int>(i + 1), static_cast<int>(sets.size()));
            sink.say(LogLevel::Info, L"");
        }
    }

    if (needUninit) ::CoUninitialize();
    return result;
}
