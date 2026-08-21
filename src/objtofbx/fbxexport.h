// Builds an FBX 7.4 document out of a parsed OBJ model.
#pragma once

#include <string>

#include "../core/job.h"
#include "objmodel.h"

struct FbxExportOptions
{
    // Off keeps the OBJ's polygons as they are (FBX supports n-gons and the engine's
    // importer triangulates on load); on writes a triangle fan per face.
    bool triangulate = false;

    // Emit Texture/Video objects for the maps referenced by the .mtl.
    bool includeTextures = true;

    // Overrides the mesh/model name; empty means "use the OBJ file name".
    std::wstring modelName;
};

struct FbxExportStats
{
    int vertices = 0;
    int polygons = 0;
    int triangles = 0;
    int materials = 0;
    int textures = 0;
    bool wroteNormals = false;
    bool wroteUvs = false;
    long long fileBytes = 0;
};

bool ExportObjToFbx(const ObjModel& model,
                    const std::wstring& outPath,
                    const FbxExportOptions& options,
                    const JobSink& sink,
                    FbxExportStats& stats,
                    std::wstring& error);
