// Straight image -> DDS conversion, one file at a time or a whole queue.
#pragma once

#include <string>
#include <vector>

#include "../core/job.h"

// Sizes used by "Create pack", largest first. Each is a limit on the longest side, so a
// non-square texture keeps its aspect ratio: 512x256 becomes 256x128, then 128x64.
extern const int kPackSizes[3];

struct SimpleOptions
{
    std::wstring outputDir;
    int  size = 0;               // 0 = keep the source resolution, else longest-side limit
    bool createPack = false;     // write one copy per kPackSizes entry into named subfolders
    bool detectMapType = true;   // pick mip filtering from the file name suffix
    bool overwrite = true;
    int  threadCount = 0;        // 0 = hardware concurrency
};

struct SimpleResult
{
    int filesRead = 0;
    int filesWritten = 0;
    int errors = 0;
    int warnings = 0;
};

// Every supported image directly inside `folder` (optionally including subfolders).
std::vector<std::wstring> ListImages(const std::wstring& folder, bool recursive);

SimpleResult RunSimpleConversion(const std::vector<std::wstring>& files,
                                 const SimpleOptions& options,
                                 const JobSink& sink);
