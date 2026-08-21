// Wavefront OBJ + MTL reader.
#pragma once

#include <string>
#include <vector>

#include "../core/job.h"

struct ObjMaterial
{
    std::wstring name;
    double diffuse[3]  = { 0.8, 0.8, 0.8 };
    double ambient[3]  = { 0.0, 0.0, 0.0 };
    double specular[3] = { 0.2, 0.2, 0.2 };
    double emissive[3] = { 0.0, 0.0, 0.0 };
    double shininess = 20.0;   // Ns
    double opacity = 1.0;      // d  (Tr is stored inverted)
    std::wstring diffuseTexture;
    std::wstring specularTexture;
    std::wstring normalTexture;

    bool hasAnyTexture() const
    {
        return !diffuseTexture.empty() || !specularTexture.empty() || !normalTexture.empty();
    }
};

// One polygon corner: indices into the model's shared arrays, -1 when absent.
struct ObjCorner
{
    int position = -1;
    int uv = -1;
    int normal = -1;
};

struct ObjFace
{
    int firstCorner = 0;
    int cornerCount = 0;
    int material = -1;   // index into ObjModel::materials
};

struct ObjModel
{
    std::wstring name;              // taken from the file name
    std::wstring sourceDir;
    std::wstring mtlLib;

    std::vector<double> positions;  // xyz triples
    std::vector<double> uvs;        // uv pairs
    std::vector<double> normals;    // xyz triples
    std::vector<ObjCorner> corners;
    std::vector<ObjFace> faces;
    std::vector<ObjMaterial> materials;

    size_t positionCount() const { return positions.size() / 3; }
    size_t uvCount() const { return uvs.size() / 2; }
    size_t normalCount() const { return normals.size() / 3; }

    bool hasNormals() const { return !normals.empty(); }
    bool hasUvs() const { return !uvs.empty(); }
};

// Reads the OBJ and, when referenced, its .mtl companion. Problems that do not stop the
// conversion (a missing .mtl, an unknown material) are reported through the sink.
bool LoadObj(const std::wstring& path, ObjModel& out, const JobSink& sink);
