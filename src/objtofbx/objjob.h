// Batch driver: turns a queue of .obj files into .fbx files.
#pragma once

#include <string>
#include <vector>

#include "../core/job.h"
#include "fbxexport.h"

struct ObjJobOptions
{
    std::wstring outputDir;
    FbxExportOptions exportOptions;
    bool overwrite = true;
};

struct ObjJobResult
{
    int filesRead = 0;
    int filesWritten = 0;
    int errors = 0;
    int warnings = 0;
};

// Every .obj directly inside `folder` (optionally including subfolders).
std::vector<std::wstring> ListObjFiles(const std::wstring& folder, bool recursive);

bool IsObjFile(const std::wstring& path);

ObjJobResult RunObjConversion(const std::vector<std::wstring>& files,
                              const ObjJobOptions& options,
                              const JobSink& sink);
