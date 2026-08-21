#include "objjob.h"

#include <algorithm>
#include <filesystem>

#include "../core/strutil.h"
#include "objmodel.h"

namespace fs = std::filesystem;

namespace {

bool EnsureDirectory(const std::wstring& dir)
{
    std::error_code ec;
    if (fs::exists(dir, ec)) return true;
    fs::create_directories(dir, ec);
    return !ec;
}

}  // namespace

bool IsObjFile(const std::wstring& path)
{
    return FileExtension(path) == L".obj";
}

std::vector<std::wstring> ListObjFiles(const std::wstring& folder, bool recursive)
{
    std::vector<std::wstring> files;
    std::error_code ec;
    if (!fs::exists(folder, ec) || !fs::is_directory(folder, ec)) return files;

    auto collect = [&](const fs::directory_entry& entry) {
        if (entry.is_regular_file() && IsObjFile(entry.path().wstring()))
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

ObjJobResult RunObjConversion(const std::vector<std::wstring>& files,
                              const ObjJobOptions& options,
                              const JobSink& sink)
{
    ObjJobResult result;

    ObjJobOptions opts = options;
    opts.outputDir = Trim(opts.outputDir);

    if (files.empty())
    {
        sink.say(LogLevel::Warning, L"Nothing to convert - the file list is empty.");
        return result;
    }
    if (opts.outputDir.empty())
    {
        sink.say(LogLevel::Error, L"No export folder specified.");
        ++result.errors;
        return result;
    }
    if (!EnsureDirectory(opts.outputDir))
    {
        sink.say(LogLevel::Error, L"Cannot create export folder: " + opts.outputDir);
        ++result.errors;
        return result;
    }

    sink.say(LogLevel::Info, L"Export folder: " + opts.outputDir);
    sink.say(LogLevel::Info, opts.exportOptions.triangulate
                                 ? L"Faces: triangulated"
                                 : L"Faces: kept as they are in the OBJ");
    sink.say(LogLevel::Info, L"");

    for (size_t i = 0; i < files.size(); ++i)
    {
        if (sink.cancelled())
        {
            sink.say(LogLevel::Warning, L"Cancelled by user.");
            break;
        }

        const std::wstring& path = files[i];
        sink.say(LogLevel::Info, FileName(path));

        const std::wstring outPath = JoinPath(opts.outputDir, FileStem(path) + L".fbx");
        if (!opts.overwrite)
        {
            std::error_code ec;
            if (fs::exists(outPath, ec))
            {
                sink.say(LogLevel::Info, L"    skipped, file already exists");
                sink.step(static_cast<int>(i + 1), static_cast<int>(files.size()));
                continue;
            }
        }

        ObjModel model;
        if (!LoadObj(path, model, sink))
        {
            ++result.errors;
            sink.step(static_cast<int>(i + 1), static_cast<int>(files.size()));
            sink.say(LogLevel::Info, L"");
            continue;
        }
        ++result.filesRead;

        FbxExportOptions exportOptions = opts.exportOptions;
        exportOptions.modelName = FileStem(path);

        FbxExportStats stats;
        std::wstring error;
        if (!ExportObjToFbx(model, outPath, exportOptions, sink, stats, error))
        {
            sink.say(LogLevel::Error, L"    " + error);
            ++result.errors;
        }
        else
        {
            sink.say(LogLevel::Good,
                     Format(L"    %s  %d vertices, %d polygons (%d triangles), %d materials",
                            FileName(outPath).c_str(), stats.vertices, stats.polygons,
                            stats.triangles, stats.materials));
            std::wstring detail = L"    ";
            detail += stats.wroteNormals ? L"normals: yes" : L"normals: no";
            detail += stats.wroteUvs ? L", UVs: yes" : L", UVs: no";
            detail += Format(L", textures: %d, size: %.0f KB", stats.textures,
                             static_cast<double>(stats.fileBytes) / 1024.0);
            sink.say(LogLevel::Info, detail);
            ++result.filesWritten;
        }

        sink.step(static_cast<int>(i + 1), static_cast<int>(files.size()));
        sink.say(LogLevel::Info, L"");
    }

    return result;
}
