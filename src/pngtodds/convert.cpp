#include "convert.h"

#include <algorithm>
#include <filesystem>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>

#include "../core/bc3.h"
#include "../core/dds.h"
#include "../core/image.h"
#include "../core/maps.h"
#include "../core/sizing.h"
#include "../core/strutil.h"

namespace fs = std::filesystem;

const int kPackSizes[3] = { 512, 256, 128 };

namespace {

bool EnsureDirectory(const std::wstring& dir)
{
    std::error_code ec;
    if (fs::exists(dir, ec)) return true;
    fs::create_directories(dir, ec);
    return !ec;
}

struct MapTreatment
{
    MapDomain domain = MapDomain::SrgbColor;
    bool perceptual = true;
    const wchar_t* description = L"colour (sRGB)";
};

// A normal or roughness map filtered as if it were colour picks up exactly the defects
// the mip rules exist to avoid, so the file name is worth reading when it says so.
MapTreatment TreatmentFor(const std::wstring& path, bool detect)
{
    MapTreatment treatment;
    if (!detect) return treatment;

    MapKind kind = MapKind::Count;
    BaseNameFromFile(path, &kind);
    if (kind == MapKind::Count) return treatment;

    treatment.domain = DomainForMapKind(kind);
    treatment.perceptual = PerceptualForMapKind(kind);
    treatment.description = MapKindLabel(kind);
    return treatment;
}

// Writes one resolution of one source image.
bool EmitOne(const Image& source,
             const MapTreatment& treatment,
             int limit,
             const std::wstring& outDir,
             const std::wstring& stem,
             const SimpleOptions& options,
             const JobSink& sink,
             SimpleResult& result)
{
    if (!EnsureDirectory(outDir))
    {
        sink.say(LogLevel::Error, L"    cannot create folder: " + outDir);
        ++result.errors;
        return false;
    }

    const std::wstring outPath = JoinPath(outDir, stem + L".dds");

    if (!options.overwrite)
    {
        std::error_code ec;
        if (fs::exists(outPath, ec))
        {
            sink.say(LogLevel::Info, L"    skipped, file already exists: " + FileName(outPath));
            return true;
        }
    }

    const PixelSize target = FitLongestSide(source.width, source.height, limit);

    Image image = (target.width == source.width && target.height == source.height)
                      ? source
                      : Resample(source, target.width, target.height, treatment.domain);

    const std::vector<Image> mips = BuildMipChain(std::move(image), treatment.domain);

    BcOptions bc;
    bc.perceptual = treatment.perceptual;

    std::wstring error;
    if (!WriteDdsBc3(outPath, mips, bc, options.threadCount, error))
    {
        sink.say(LogLevel::Error, L"    " + FileName(outPath) + L": " + error);
        ++result.errors;
        return false;
    }

    sink.say(LogLevel::Good, Format(L"    %s  %dx%d, DXT5, %d mips",
                                    FileName(outPath).c_str(), target.width, target.height,
                                    static_cast<int>(mips.size())));
    ++result.filesWritten;
    return true;
}

void ProcessFile(const std::wstring& path, const SimpleOptions& options, const JobSink& sink, SimpleResult& result)
{
    Image source;
    std::wstring error;
    if (!LoadImageFile(path, source, error))
    {
        sink.say(LogLevel::Error, FileName(path) + L": cannot load (" + error + L")");
        ++result.errors;
        return;
    }
    ++result.filesRead;

    const MapTreatment treatment = TreatmentFor(path, options.detectMapType);
    const std::wstring stem = FileStem(path);

    sink.say(LogLevel::Info, Format(L"%s  (%dx%d, treated as %s)",
                                    FileName(path).c_str(), source.width, source.height,
                                    treatment.description));

    if (!IsPowerOfTwo(source.width) || !IsPowerOfTwo(source.height))
    {
        sink.say(LogLevel::Warning, Format(L"    source %dx%d is not a power of two",
                                           source.width, source.height));
        ++result.warnings;
    }

    if (!options.createPack)
    {
        // Every level is resampled from the original, never from an already reduced copy.
        EmitOne(source, treatment, options.size, options.outputDir, stem, options, sink, result);
        return;
    }

    for (const int bucket : kPackSizes)
    {
        if (sink.cancelled()) return;

        const PixelSize target = FitLongestSide(source.width, source.height, bucket);
        if (std::max(source.width, source.height) < bucket)
        {
            sink.say(LogLevel::Warning,
                     Format(L"    %d: source is smaller, kept at %dx%d (never upscaled)",
                            bucket, target.width, target.height));
            ++result.warnings;
        }
        EmitOne(source, treatment, bucket, JoinPath(options.outputDir, std::to_wstring(bucket)),
                stem, options, sink, result);
    }
}

}  // namespace

std::vector<std::wstring> ListImages(const std::wstring& folder, bool recursive)
{
    std::vector<std::wstring> files;
    std::error_code ec;
    if (!fs::exists(folder, ec) || !fs::is_directory(folder, ec)) return files;

    auto collect = [&](const fs::directory_entry& entry) {
        if (!entry.is_regular_file()) return;
        if (IsSupportedImageExtension(ToLower(entry.path().extension().wstring())))
            files.push_back(entry.path().wstring());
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
    return files;
}

SimpleResult RunSimpleConversion(const std::vector<std::wstring>& files,
                                 const SimpleOptions& options,
                                 const JobSink& sink)
{
    SimpleResult result;

    // WIC lives on COM; the worker thread needs its own apartment.
    const HRESULT coInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(coInit);

    SimpleOptions opts = options;
    if (opts.threadCount <= 0)
        opts.threadCount = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    opts.outputDir = Trim(opts.outputDir);

    if (files.empty())
    {
        sink.say(LogLevel::Warning, L"Nothing to convert - the file list is empty.");
    }
    else if (opts.outputDir.empty())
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
        sink.say(LogLevel::Info, L"Export folder: " + opts.outputDir);
        if (opts.createPack)
            sink.say(LogLevel::Info, L"Creating a pack: subfolders 512, 256, 128");
        else if (opts.size > 0)
            sink.say(LogLevel::Info, Format(L"Target size: longest side up to %d", opts.size));
        else
            sink.say(LogLevel::Info, L"Target size: original");
        sink.say(LogLevel::Info, Format(L"Compression threads: %d", opts.threadCount));
        sink.say(LogLevel::Info, L"");

        for (size_t i = 0; i < files.size(); ++i)
        {
            if (sink.cancelled())
            {
                sink.say(LogLevel::Warning, L"Cancelled by user.");
                break;
            }
            ProcessFile(files[i], opts, sink, result);
            sink.step(static_cast<int>(i + 1), static_cast<int>(files.size()));
            sink.say(LogLevel::Info, L"");
        }
    }

    if (needUninit) ::CoUninitialize();
    return result;
}
