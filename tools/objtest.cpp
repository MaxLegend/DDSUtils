// Verifies the OBJ -> FBX exporter against the engine's own loader.
//
// The reference model resources/models/buildings/aeroflot.fbx was exported by Blender from
// res1w.obj, which still sits next to it. So this converts the same OBJ with our exporter,
// loads both files through the very same ufbx build and load options the game uses, and
// compares what the engine would actually see: mesh counts, triangle counts, material names,
// bounding box in metres and UV range.
//
// Usage: objtest.exe <res1w.obj> <reference.fbx> <work-dir>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#define UFBX_REAL_TYPE float
#include "ufbx.h"
#include "ufbx.c"

#include "../src/core/job.h"
#include "../src/objtofbx/fbxexport.h"
#include "../src/objtofbx/objmodel.h"

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool condition, const std::string& what, const std::string& detail = std::string())
{
    std::printf("  [%s] %s%s%s\n", condition ? " ok " : "FAIL", what.c_str(),
                detail.empty() ? "" : " - ", detail.c_str());
    if (!condition) ++g_failures;
}

std::string Narrow(const std::wstring& text)
{
    std::string out;
    out.reserve(text.size());
    for (wchar_t c : text) out.push_back(c < 128 ? static_cast<char>(c) : '?');
    return out;
}

struct SceneSummary
{
    bool ok = false;
    size_t meshes = 0;
    size_t vertices = 0;      // unique FBX control points
    size_t triangles = 0;
    std::vector<std::string> materialNames;
    double bboxMin[3] = { 1e30, 1e30, 1e30 };
    double bboxMax[3] = { -1e30, -1e30, -1e30 };
    double uvMin[2] = { 1e30, 1e30 };
    double uvMax[2] = { -1e30, -1e30 };
    double area = 0.0;   // total triangulated surface area, in square metres
    std::string error;
};

// Mirrors fbx_loader::ImportModel_FBX so the numbers below are the numbers the game sees.
SceneSummary Summarise(const std::string& path)
{
    SceneSummary summary;

    ufbx_load_opts opts = {};
    opts.target_unit_meters = 1.0f;
    opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    opts.generate_missing_normals = true;

    ufbx_error error = {};
    ufbx_scene* scene = ufbx_load_file(path.c_str(), &opts, &error);
    if (!scene)
    {
        summary.error = error.description.data ? error.description.data : "unknown error";
        return summary;
    }

    summary.meshes = scene->meshes.count;
    for (size_t m = 0; m < scene->meshes.count; ++m)
    {
        const ufbx_mesh* mesh = scene->meshes.data[m];
        summary.vertices += mesh->num_vertices;

        for (size_t f = 0; f < mesh->num_faces; ++f)
            summary.triangles += mesh->faces.data[f].num_indices - 2;

        // Positions come back in the node's world space after ufbx bakes the unit and axis
        // conversion into the geometry.
        for (size_t n = 0; n < mesh->instances.count; ++n)
        {
            const ufbx_node* node = mesh->instances.data[n];
            for (size_t i = 0; i < mesh->num_vertices; ++i)
            {
                const ufbx_vec3 local = mesh->vertices.data[i];
                const ufbx_vec3 world = ufbx_transform_position(&node->geometry_to_world, local);
                const double p[3] = { world.x, world.y, world.z };
                for (int k = 0; k < 3; ++k)
                {
                    summary.bboxMin[k] = std::min(summary.bboxMin[k], p[k]);
                    summary.bboxMax[k] = std::max(summary.bboxMax[k], p[k]);
                }
            }
        }

        // Triangulating through ufbx and summing the areas catches a wrong triangulation:
        // overlapping or flipped triangles do not add up to the same surface.
        if (mesh->instances.count > 0)
        {
            const ufbx_node* node = mesh->instances.data[0];
            std::vector<uint32_t> tri(mesh->max_face_triangles * 3);
            for (size_t f = 0; f < mesh->num_faces; ++f)
            {
                const ufbx_face face = mesh->faces.data[f];
                const uint32_t count = ufbx_triangulate_face(tri.data(), tri.size(), mesh, face);
                for (uint32_t t = 0; t < count; ++t)
                {
                    ufbx_vec3 p[3];
                    for (int k = 0; k < 3; ++k)
                    {
                        const ufbx_vec3 local = ufbx_get_vertex_vec3(&mesh->vertex_position, tri[t * 3 + k]);
                        p[k] = ufbx_transform_position(&node->geometry_to_world, local);
                    }
                    const double ux = p[1].x - p[0].x, uy = p[1].y - p[0].y, uz = p[1].z - p[0].z;
                    const double vx = p[2].x - p[0].x, vy = p[2].y - p[0].y, vz = p[2].z - p[0].z;
                    const double cx = uy * vz - uz * vy;
                    const double cy = uz * vx - ux * vz;
                    const double cz = ux * vy - uy * vx;
                    summary.area += 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
                }
            }
        }

        if (mesh->vertex_uv.exists)
        {
            for (size_t i = 0; i < mesh->vertex_uv.values.count; ++i)
            {
                const ufbx_vec2 uv = mesh->vertex_uv.values.data[i];
                summary.uvMin[0] = std::min(summary.uvMin[0], (double)uv.x);
                summary.uvMin[1] = std::min(summary.uvMin[1], (double)uv.y);
                summary.uvMax[0] = std::max(summary.uvMax[0], (double)uv.x);
                summary.uvMax[1] = std::max(summary.uvMax[1], (double)uv.y);
            }
        }
    }

    for (size_t i = 0; i < scene->materials.count; ++i)
        summary.materialNames.push_back(scene->materials.data[i]->name.data);
    std::sort(summary.materialNames.begin(), summary.materialNames.end());

    ufbx_free_scene(scene);
    summary.ok = true;
    return summary;
}

void PrintSummary(const char* label, const SceneSummary& s)
{
    std::printf("  %-10s meshes=%zu vertices=%zu triangles=%zu materials=%zu\n",
                label, s.meshes, s.vertices, s.triangles, s.materialNames.size());
    std::printf("  %-10s bbox  x[%.4f .. %.4f] y[%.4f .. %.4f] z[%.4f .. %.4f]\n",
                "", s.bboxMin[0], s.bboxMax[0], s.bboxMin[1], s.bboxMax[1], s.bboxMin[2], s.bboxMax[2]);
    std::printf("  %-10s uv    u[%.4f .. %.4f] v[%.4f .. %.4f]\n",
                "", s.uvMin[0], s.uvMax[0], s.uvMin[1], s.uvMax[1]);
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 4)
    {
        std::printf("usage: objtest.exe <source.obj> <reference.fbx> <work-dir>\n");
        return 2;
    }

    const std::wstring objPath = argv[1];
    const std::string referencePath = Narrow(argv[2]);
    const std::wstring work = argv[3];

    std::error_code ec;
    fs::create_directories(work, ec);
    const std::wstring outPath = work + L"\\converted.fbx";

    JobSink sink;
    sink.log = [](LogLevel level, const std::wstring& text) {
        const char* tag = level == LogLevel::Error ? "ERR " : (level == LogLevel::Warning ? "WARN" : "    ");
        std::printf("    %s %ls\n", tag, text.c_str());
    };

    std::printf("Parsing %ls\n", objPath.c_str());
    ObjModel model;
    if (!LoadObj(objPath, model, sink))
    {
        std::printf("  [FAIL] could not read the OBJ\n");
        return 1;
    }
    std::printf("  vertices=%zu uvs=%zu normals=%zu faces=%zu materials=%zu\n",
                model.positionCount(), model.uvCount(), model.normalCount(),
                model.faces.size(), model.materials.size());

    std::printf("\nExporting\n");
    FbxExportOptions options;
    FbxExportStats stats;
    std::wstring error;
    if (!ExportObjToFbx(model, outPath, options, sink, stats, error))
    {
        std::printf("  [FAIL] export failed: %ls\n", error.c_str());
        return 1;
    }
    std::printf("  wrote %lld bytes, %d polygons, %d triangles, %d materials, %d textures\n",
                stats.fileBytes, stats.polygons, stats.triangles, stats.materials, stats.textures);

    std::printf("\nLoading both files through the engine's ufbx\n");
    const SceneSummary mine = Summarise(Narrow(outPath));
    const SceneSummary reference = Summarise(referencePath);

    Check(mine.ok, "our FBX loads with ufbx", mine.ok ? "" : mine.error);
    Check(reference.ok, "reference FBX loads with ufbx", reference.ok ? "" : reference.error);
    if (!mine.ok || !reference.ok) return 1;

    PrintSummary("ours", mine);
    PrintSummary("reference", reference);

    std::printf("\nComparing\n");
    Check(mine.meshes == 1, "exactly one mesh", "got " + std::to_string(mine.meshes));
    Check(mine.meshes == reference.meshes, "same mesh count as the reference");
    // n-2 triangles per face is the arithmetic the source data implies; Blender's exporter
    // collapses a handful of degenerate slivers inside the big SketchUp n-gons, so a small
    // difference here is expected rather than a defect.
    {
        const double drift = std::fabs((double)mine.triangles - (double)reference.triangles) /
                             (double)reference.triangles;
        char detail[128];
        std::snprintf(detail, sizeof(detail), "%zu vs %zu (%.2f%%)", mine.triangles,
                      reference.triangles, drift * 100.0);
        Check(drift < 0.01, "triangle count within 1% of the reference", detail);
    }

    {
        const double drift = std::fabs(mine.area - reference.area) / reference.area;
        char detail[128];
        std::snprintf(detail, sizeof(detail), "%.4f vs %.4f m2 (%.4f%%)", mine.area,
                      reference.area, drift * 100.0);
        Check(drift < 0.001, "same total surface area as the reference", detail);
    }

    Check(mine.materialNames == reference.materialNames, "identical material names");
    if (mine.materialNames != reference.materialNames)
    {
        std::printf("    ours     :");
        for (const std::string& n : mine.materialNames) std::printf(" %s", n.c_str());
        std::printf("\n    reference:");
        for (const std::string& n : reference.materialNames) std::printf(" %s", n.c_str());
        std::printf("\n");
    }

    // A millimetre of slack covers the float round-trip through the FBX and ufbx.
    bool bboxMatches = true;
    double worst = 0.0;
    for (int k = 0; k < 3; ++k)
    {
        worst = std::max(worst, std::fabs(mine.bboxMin[k] - reference.bboxMin[k]));
        worst = std::max(worst, std::fabs(mine.bboxMax[k] - reference.bboxMax[k]));
    }
    bboxMatches = worst < 0.001;
    char detail[128];
    std::snprintf(detail, sizeof(detail), "largest difference %.6f m", worst);
    Check(bboxMatches, "bounding box matches the reference, in metres", detail);

    // The model is a residential building: a sane height rules out a 100x unit mistake.
    const double height = mine.bboxMax[1] - mine.bboxMin[1];
    std::snprintf(detail, sizeof(detail), "%.2f m tall", height);
    Check(height > 5.0 && height < 100.0, "model has a believable real-world size", detail);

    double uvSpan = 0.0;
    for (int k = 0; k < 2; ++k)
        uvSpan = std::max(uvSpan, std::fabs(mine.uvMax[k] - mine.uvMin[k]));
    Check(uvSpan > 0.5, "UVs are present and span a real range",
          std::to_string(uvSpan));

    // Triangulating up front must not change what the engine ends up with.
    std::printf("\nTriangulated output\n");
    {
        const std::wstring triPath = work + L"\\converted_tri.fbx";
        FbxExportOptions triOptions;
        triOptions.triangulate = true;
        FbxExportStats triStats;
        std::wstring triError;
        if (ExportObjToFbx(model, triPath, triOptions, sink, triStats, triError))
        {
            const SceneSummary tri = Summarise(Narrow(triPath));
            Check(tri.ok, "triangulated FBX loads with ufbx", tri.ok ? "" : tri.error);
            if (tri.ok)
            {
                Check(tri.triangles == mine.triangles, "same triangle count as the n-gon version",
                      std::to_string(tri.triangles) + " vs " + std::to_string(mine.triangles));
                Check(tri.materialNames == mine.materialNames, "same materials");
                double triWorst = 0.0;
                for (int k = 0; k < 3; ++k)
                {
                    triWorst = std::max(triWorst, std::fabs(tri.bboxMin[k] - mine.bboxMin[k]));
                    triWorst = std::max(triWorst, std::fabs(tri.bboxMax[k] - mine.bboxMax[k]));
                }
                std::snprintf(detail, sizeof(detail), "largest difference %.6f m", triWorst);
                Check(triWorst < 0.001, "same bounding box", detail);

                // The real test of the ear clipper: a fan over a concave SketchUp n-gon would
                // overlap itself and change the surface area.
                const double areaDrift = std::fabs(tri.area - mine.area) / mine.area;
                std::snprintf(detail, sizeof(detail), "%.4f vs %.4f m2 (%.4f%%)",
                              tri.area, mine.area, areaDrift * 100.0);
                Check(areaDrift < 0.0001, "ear-clipped surface area matches the n-gon version", detail);
            }
        }
        else
        {
            Check(false, "triangulated export", Narrow(triError));
        }
    }

    std::printf("\n%s\n", g_failures == 0 ? "ALL CHECKS PASSED" : "FAILURES PRESENT");
    return g_failures == 0 ? 0 : 1;
}
