// Texture-set discovery and the albedo/normal/surface/disp conversion job.
#pragma once

#include <string>
#include <vector>

#include "../core/job.h"
#include "../core/maps.h"

struct TextureSet
{
    std::wstring name;                       // "brick"
    std::wstring sourcePaths[kMapKindCount]; // empty = map not supplied
    std::wstring sourceDir;

    bool has(MapKind kind) const { return !sourcePaths[static_cast<int>(kind)].empty(); }
    const std::wstring& path(MapKind kind) const { return sourcePaths[static_cast<int>(kind)]; }
};

struct ConvertOptions
{
    std::wstring outputDir;
    bool includeDisplacement = false;
    bool overwrite = true;
    bool recursive = false;
    int  maxSize = 0;             // 0 = keep the source resolution
    bool forcePowerOfTwo = false;
    int  threadCount = 0;         // 0 = hardware concurrency

    // Substitutes for a missing surface channel: no occlusion, fully matte, dielectric.
    uint8_t defaultAO = 255;
    uint8_t defaultRoughness = 255;
    uint8_t defaultMetallic = 0;
};

// Groups every image in `folder` by base name. Incomplete sets are still returned so the
// caller can report exactly what was found and what is missing.
std::vector<TextureSet> ScanFolder(const std::wstring& folder, bool recursive, const JobSink& sink);

struct JobResult
{
    int setsProcessed = 0;
    int filesWritten = 0;
    int errors = 0;
    int warnings = 0;
};

JobResult RunConversion(const std::vector<TextureSet>& sets, const ConvertOptions& options, const JobSink& sink);
