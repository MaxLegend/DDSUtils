#include "fbxexport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "../core/strutil.h"
#include "fbxwriter.h"

namespace {

std::string Narrow(const std::wstring& text)
{
    if (text.empty()) return std::string();
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                             nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                          &result[0], needed, nullptr, nullptr);
    return result;
}

std::wstring ToBackslashes(std::wstring path)
{
    for (wchar_t& c : path)
        if (c == L'/') c = L'\\';
    return path;
}

// Hands out the unique int64 ids that Connections refer to.
class IdSource
{
public:
    int64_t next() { return ++current_; }

private:
    int64_t current_ = 1000000;
};

// --------------------------------------------------------------- root records
// Each of these fills a node that becomes a top-level record of the document.

void FillHeaderExtension(fbx::Node& ext, const std::string& creator)
{
    ext.Child("FBXHeaderVersion").Int32(1003);
    ext.Child("FBXVersion").Int32(7400);
    ext.Child("EncryptionType").Int32(0);

    fbx::Node& stamp = ext.Child("CreationTimeStamp");
    stamp.Child("Version").Int32(1000);
    stamp.Child("Year").Int32(1970);
    stamp.Child("Month").Int32(1);
    stamp.Child("Day").Int32(1);
    stamp.Child("Hour").Int32(0);
    stamp.Child("Minute").Int32(0);
    stamp.Child("Second").Int32(0);
    stamp.Child("Millisecond").Int32(0);

    ext.Child("Creator").String(creator);
}

// Y up, Z front, X right, one unit = one centimetre. This matches the reference models, so
// the mesh node's scale of 100 turns metre-sized geometry into centimetres exactly as the
// engine's importer expects.
void FillGlobalSettings(fbx::Node& settings)
{
    settings.Child("Version").Int32(1000);
    fbx::Node& props = settings.Child("Properties70");
    props.PropInt("UpAxis", "int", "Integer", "", 1);
    props.PropInt("UpAxisSign", "int", "Integer", "", 1);
    props.PropInt("FrontAxis", "int", "Integer", "", 2);
    props.PropInt("FrontAxisSign", "int", "Integer", "", 1);
    props.PropInt("CoordAxis", "int", "Integer", "", 0);
    props.PropInt("CoordAxisSign", "int", "Integer", "", 1);
    props.PropInt("OriginalUpAxis", "int", "Integer", "", 1);
    props.PropInt("OriginalUpAxisSign", "int", "Integer", "", 1);
    props.PropDouble("UnitScaleFactor", "double", "Number", "", 1.0);
    props.PropDouble("OriginalUnitScaleFactor", "double", "Number", "", 1.0);
    props.PropVector("AmbientColor", "ColorRGB", "Color", "", 0.0, 0.0, 0.0);
    props.PropString("DefaultCamera", "KString", "", "", "Producer Perspective");
    props.PropInt("TimeMode", "enum", "", "", 11);
    props.PropTime("TimeSpanStart", 0);
    props.PropTime("TimeSpanStop", 46186158000LL);
    props.PropDouble("CustomFrameRate", "double", "Number", "", 24.0);
}

void FillDocuments(fbx::Node& docs, int64_t sceneId)
{
    docs.Child("Count").Int32(1);
    fbx::Node& doc = docs.Child("Document");
    doc.Int64(sceneId).String("Scene").String("Scene");
    fbx::Node& props = doc.Child("Properties70");
    props.PropString("SourceObject", "object", "", "", "");
    props.PropString("ActiveAnimStackName", "KString", "", "", "");
    doc.Child("RootNode").Int64(0);
}

void FillDefinitions(fbx::Node& defs, int materialCount, int textureCount)
{
    defs.Child("Version").Int32(100);
    defs.Child("Count").Int32(3 + materialCount + textureCount * 2);

    defs.Child("ObjectType").String("GlobalSettings").Child("Count").Int32(1);

    {
        fbx::Node& type = defs.Child("ObjectType");
        type.String("Geometry");
        type.Child("Count").Int32(1);
        fbx::Node& tmpl = type.Child("PropertyTemplate");
        tmpl.String("FbxMesh");
        fbx::Node& props = tmpl.Child("Properties70");
        props.PropVector("Color", "ColorRGB", "Color", "", 0.8, 0.8, 0.8);
        props.PropVector("BBoxMin", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropVector("BBoxMax", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropBool("Primary Visibility", "bool", "", "", true);
        props.PropBool("Casts Shadows", "bool", "", "", true);
        props.PropBool("Receive Shadows", "bool", "", "", true);
    }

    {
        fbx::Node& type = defs.Child("ObjectType");
        type.String("Model");
        type.Child("Count").Int32(1);
        fbx::Node& tmpl = type.Child("PropertyTemplate");
        tmpl.String("FbxNode");
        fbx::Node& props = tmpl.Child("Properties70");
        props.PropInt("QuaternionInterpolate", "enum", "", "", 0);
        props.PropVector("RotationOffset", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropVector("RotationPivot", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropVector("ScalingOffset", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropVector("ScalingPivot", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropInt("RotationOrder", "enum", "", "", 0);
        props.PropVector("PreRotation", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropVector("PostRotation", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropInt("InheritType", "enum", "", "", 0);
        props.PropVector("GeometricTranslation", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropVector("GeometricRotation", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
        props.PropVector("GeometricScaling", "Vector3D", "Vector", "", 1.0, 1.0, 1.0);
        props.PropBool("Show", "bool", "", "", true);
        props.PropInt("DefaultAttributeIndex", "int", "Integer", "", -1);
        props.PropVector("Lcl Translation", "Lcl Translation", "", "A", 0.0, 0.0, 0.0);
        props.PropVector("Lcl Rotation", "Lcl Rotation", "", "A", 0.0, 0.0, 0.0);
        props.PropVector("Lcl Scaling", "Lcl Scaling", "", "A", 1.0, 1.0, 1.0);
        props.PropDouble("Visibility", "Visibility", "", "A", 1.0);
        props.PropInt("Visibility Inheritance", "Visibility Inheritance", "", "", 1);
    }

    {
        fbx::Node& type = defs.Child("ObjectType");
        type.String("Material");
        type.Child("Count").Int32(materialCount);
        fbx::Node& tmpl = type.Child("PropertyTemplate");
        tmpl.String("FbxSurfacePhong");
        fbx::Node& props = tmpl.Child("Properties70");
        props.PropString("ShadingModel", "KString", "", "", "Phong");
        props.PropBool("MultiLayer", "bool", "", "", false);
        props.PropVector("EmissiveColor", "Color", "", "A", 0.0, 0.0, 0.0);
        props.PropDouble("EmissiveFactor", "Number", "", "A", 1.0);
        props.PropVector("AmbientColor", "Color", "", "A", 0.2, 0.2, 0.2);
        props.PropDouble("AmbientFactor", "Number", "", "A", 1.0);
        props.PropVector("DiffuseColor", "Color", "", "A", 0.8, 0.8, 0.8);
        props.PropDouble("DiffuseFactor", "Number", "", "A", 1.0);
        props.PropVector("TransparentColor", "Color", "", "A", 0.0, 0.0, 0.0);
        props.PropDouble("TransparencyFactor", "Number", "", "A", 0.0);
        props.PropDouble("Opacity", "Number", "", "A", 1.0);
        props.PropVector("SpecularColor", "Color", "", "A", 0.2, 0.2, 0.2);
        props.PropDouble("SpecularFactor", "Number", "", "A", 1.0);
        props.PropDouble("Shininess", "Number", "", "A", 20.0);
        props.PropDouble("ShininessExponent", "Number", "", "A", 20.0);
        props.PropVector("ReflectionColor", "Color", "", "A", 0.0, 0.0, 0.0);
        props.PropDouble("ReflectionFactor", "Number", "", "A", 1.0);
    }

    if (textureCount > 0)
    {
        {
            fbx::Node& type = defs.Child("ObjectType");
            type.String("Texture");
            type.Child("Count").Int32(textureCount);
            fbx::Node& tmpl = type.Child("PropertyTemplate");
            tmpl.String("FbxFileTexture");
            fbx::Node& props = tmpl.Child("Properties70");
            props.PropInt("TextureTypeUse", "enum", "", "", 0);
            props.PropInt("AlphaSource", "enum", "", "", 2);
            props.PropDouble("Texture alpha", "double", "Number", "", 1.0);
            props.PropInt("CurrentTextureBlendMode", "enum", "", "", 1);
            props.PropString("UVSet", "KString", "", "", "default");
            props.PropInt("WrapModeU", "enum", "", "", 0);
            props.PropInt("WrapModeV", "enum", "", "", 0);
            props.PropBool("UVSwap", "bool", "", "", false);
            props.PropVector("Translation", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
            props.PropVector("Rotation", "Vector3D", "Vector", "", 0.0, 0.0, 0.0);
            props.PropVector("Scaling", "Vector3D", "Vector", "", 1.0, 1.0, 1.0);
            props.PropBool("UseMaterial", "bool", "", "", false);
            props.PropBool("UseMipMap", "bool", "", "", false);
        }
        {
            fbx::Node& type = defs.Child("ObjectType");
            type.String("Video");
            type.Child("Count").Int32(textureCount);
            fbx::Node& tmpl = type.Child("PropertyTemplate");
            tmpl.String("FbxVideo");
            fbx::Node& props = tmpl.Child("Properties70");
            props.PropInt("Width", "int", "Integer", "", 0);
            props.PropInt("Height", "int", "Integer", "", 0);
            props.PropString("Path", "KString", "Url", "", "");
            props.PropInt("AccessMode", "enum", "", "", 0);
        }
    }
}

// --------------------------------------------------------------------- geometry

struct PolygonStream
{
    std::vector<int32_t> vertexIndex;   // FBX PolygonVertexIndex, last corner negated
    std::vector<int32_t> normalIndex;
    std::vector<int32_t> uvIndex;
    std::vector<int32_t> materialIndex; // one entry per polygon
    int polygons = 0;
    int triangles = 0;
    int awkwardFaces = 0;               // faces ear clipping could not finish cleanly
};

// ------------------------------------------------------ ear-clip triangulation
// SketchUp exports faces with up to forty-odd corners, and they are frequently concave, so
// a plain triangle fan would produce overlapping geometry. The polygon is flattened onto its
// own best-fit plane and ear-clipped there.

struct Vec2
{
    double x = 0.0;
    double y = 0.0;
};

void ProjectToPlane(const ObjModel& model, const std::vector<int>& cornerIds, std::vector<Vec2>& out)
{
    const size_t count = cornerIds.size();
    auto positionOf = [&](size_t i) {
        return &model.positions[static_cast<size_t>(model.corners[static_cast<size_t>(cornerIds[i])].position) * 3];
    };

    // Newell's method gives a stable normal even for slightly non-planar faces.
    double nx = 0.0, ny = 0.0, nz = 0.0;
    for (size_t i = 0; i < count; ++i)
    {
        const double* a = positionOf(i);
        const double* b = positionOf((i + 1) % count);
        nx += (a[1] - b[1]) * (a[2] + b[2]);
        ny += (a[2] - b[2]) * (a[0] + b[0]);
        nz += (a[0] - b[0]) * (a[1] + b[1]);
    }

    // Drop the axis the face faces most directly; that keeps the projection non-degenerate.
    const double ax = std::fabs(nx), ay = std::fabs(ny), az = std::fabs(nz);
    const int drop = (ax >= ay && ax >= az) ? 0 : (ay >= az ? 1 : 2);

    out.resize(count);
    for (size_t i = 0; i < count; ++i)
    {
        const double* p = positionOf(i);
        if (drop == 0)      out[i] = { p[1], p[2] };
        else if (drop == 1) out[i] = { p[2], p[0] };
        else                out[i] = { p[0], p[1] };
    }
}

double SignedArea(const std::vector<Vec2>& points)
{
    double area = 0.0;
    for (size_t i = 0, n = points.size(); i < n; ++i)
    {
        const Vec2& a = points[i];
        const Vec2& b = points[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    return area * 0.5;
}

double Cross(const Vec2& a, const Vec2& b, const Vec2& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool SamePoint(const Vec2& a, const Vec2& b)
{
    return std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9;
}

bool InsideTriangle(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c)
{
    const double d1 = Cross(a, b, p);
    const double d2 = Cross(b, c, p);
    const double d3 = Cross(c, a, p);
    const bool negative = (d1 < 0) || (d2 < 0) || (d3 < 0);
    const bool positive = (d1 > 0) || (d2 > 0) || (d3 > 0);
    return !(negative && positive);
}

// Returns triples of offsets into `cornerIds`. Falls back to a fan for whatever is left if
// no ear can be found, which only happens on self-touching or degenerate outlines.
void EarClip(const ObjModel& model, const std::vector<int>& cornerIds,
             std::vector<int>& triangles, bool& incomplete)
{
    const size_t count = cornerIds.size();
    triangles.clear();
    incomplete = false;
    if (count < 3) return;

    std::vector<Vec2> points;
    ProjectToPlane(model, cornerIds, points);

    std::vector<int> remaining(count);
    for (size_t i = 0; i < count; ++i) remaining[i] = static_cast<int>(i);

    // Work counter-clockwise so a convex corner is simply a positive cross product.
    if (SignedArea(points) < 0.0)
        std::reverse(remaining.begin(), remaining.end());

    size_t guard = 0;
    while (remaining.size() > 3)
    {
        const size_t n = remaining.size();
        bool clipped = false;

        for (size_t i = 0; i < n; ++i)
        {
            const int prev = remaining[(i + n - 1) % n];
            const int curr = remaining[i];
            const int next = remaining[(i + 1) % n];

            const Vec2& a = points[static_cast<size_t>(prev)];
            const Vec2& b = points[static_cast<size_t>(curr)];
            const Vec2& c = points[static_cast<size_t>(next)];

            if (Cross(a, b, c) <= 0.0) continue;  // reflex or degenerate corner

            bool encloses = false;
            for (size_t k = 0; k < n && !encloses; ++k)
            {
                const int other = remaining[k];
                if (other == prev || other == curr || other == next) continue;

                const Vec2& q = points[static_cast<size_t>(other)];
                // SketchUp cuts holes by running a zero-width bridge into the outline, which
                // leaves duplicated corners sitting exactly on the ear. Treating those as
                // "inside" would stall the clipper and push the face onto the overlapping
                // fan fallback, so points coincident with the ear itself do not block it.
                if (SamePoint(q, a) || SamePoint(q, b) || SamePoint(q, c)) continue;

                if (InsideTriangle(q, a, b, c)) encloses = true;
            }
            if (encloses) continue;

            triangles.push_back(prev);
            triangles.push_back(curr);
            triangles.push_back(next);
            remaining.erase(remaining.begin() + static_cast<ptrdiff_t>(i));
            clipped = true;
            break;
        }

        if (!clipped || ++guard > count)
        {
            incomplete = true;
            for (size_t i = 1; i + 1 < remaining.size(); ++i)
            {
                triangles.push_back(remaining[0]);
                triangles.push_back(remaining[i]);
                triangles.push_back(remaining[i + 1]);
            }
            return;
        }
    }

    if (remaining.size() == 3)
    {
        triangles.push_back(remaining[0]);
        triangles.push_back(remaining[1]);
        triangles.push_back(remaining[2]);
    }
}

PolygonStream BuildPolygons(const ObjModel& model, bool triangulate, bool wantNormals, bool wantUvs)
{
    PolygonStream out;
    out.vertexIndex.reserve(model.corners.size());
    out.materialIndex.reserve(model.faces.size());

    auto emit = [&](const int* cornerIds, int count, int material) {
        for (int i = 0; i < count; ++i)
        {
            const ObjCorner& corner = model.corners[static_cast<size_t>(cornerIds[i])];
            // FBX marks the last corner of a polygon by storing ~index.
            out.vertexIndex.push_back(i + 1 == count ? ~corner.position : corner.position);
            if (wantNormals) out.normalIndex.push_back(corner.normal);
            if (wantUvs) out.uvIndex.push_back(corner.uv);
        }
        out.materialIndex.push_back(material);
        ++out.polygons;
        out.triangles += count - 2;
    };

    std::vector<int> ids;
    std::vector<int> clipped;
    for (const ObjFace& face : model.faces)
    {
        ids.clear();
        for (int i = 0; i < face.cornerCount; ++i)
            ids.push_back(face.firstCorner + i);

        if (!triangulate || face.cornerCount == 3)
        {
            emit(ids.data(), face.cornerCount, face.material);
            continue;
        }

        bool incomplete = false;
        EarClip(model, ids, clipped, incomplete);
        if (incomplete) ++out.awkwardFaces;

        for (size_t i = 0; i + 2 < clipped.size(); i += 3)
        {
            const int tri[3] = { ids[static_cast<size_t>(clipped[i])],
                                 ids[static_cast<size_t>(clipped[i + 1])],
                                 ids[static_cast<size_t>(clipped[i + 2])] };
            emit(tri, 3, face.material);
        }
    }
    return out;
}

void WriteGeometry(fbx::Node& objects, int64_t id, const std::string& name,
                   const ObjModel& model, const PolygonStream& polygons,
                   bool wantNormals, bool wantUvs)
{
    fbx::Node& geo = objects.Child("Geometry");
    geo.Int64(id).String(fbx::ObjectName(name, "Geometry")).String("Mesh");
    geo.Child("GeometryVersion").Int32(124);
    geo.Child("Vertices").ArrayDouble(model.positions);
    geo.Child("PolygonVertexIndex").ArrayInt32(polygons.vertexIndex);

    if (wantNormals)
    {
        fbx::Node& layer = geo.Child("LayerElementNormal");
        layer.Int32(0);
        layer.Child("Version").Int32(101);
        layer.Child("Name").String("");
        layer.Child("MappingInformationType").String("ByPolygonVertex");
        layer.Child("ReferenceInformationType").String("IndexToDirect");
        layer.Child("Normals").ArrayDouble(model.normals);
        layer.Child("NormalsIndex").ArrayInt32(polygons.normalIndex);
    }

    if (wantUvs)
    {
        fbx::Node& layer = geo.Child("LayerElementUV");
        layer.Int32(0);
        layer.Child("Version").Int32(101);
        layer.Child("Name").String("UVMap");
        layer.Child("MappingInformationType").String("ByPolygonVertex");
        layer.Child("ReferenceInformationType").String("IndexToDirect");
        layer.Child("UV").ArrayDouble(model.uvs);
        layer.Child("UVIndex").ArrayInt32(polygons.uvIndex);
    }

    {
        fbx::Node& layer = geo.Child("LayerElementMaterial");
        layer.Int32(0);
        layer.Child("Version").Int32(101);
        layer.Child("Name").String("");
        layer.Child("MappingInformationType").String("ByPolygon");
        layer.Child("ReferenceInformationType").String("IndexToDirect");
        layer.Child("Materials").ArrayInt32(polygons.materialIndex);
    }

    fbx::Node& layerNode = geo.Child("Layer");
    layerNode.Int32(0);
    layerNode.Child("Version").Int32(100);

    auto addLayerElement = [&](const char* type) {
        fbx::Node& entry = layerNode.Child("LayerElement");
        entry.Child("Type").String(type);
        entry.Child("TypedIndex").Int32(0);
    };
    if (wantNormals) addLayerElement("LayerElementNormal");
    if (wantUvs) addLayerElement("LayerElementUV");
    addLayerElement("LayerElementMaterial");
}

void WriteModelNode(fbx::Node& objects, int64_t id, const std::string& name)
{
    fbx::Node& model = objects.Child("Model");
    model.Int64(id).String(fbx::ObjectName(name, "Model")).String("Mesh");
    model.Child("Version").Int32(232);

    fbx::Node& props = model.Child("Properties70");
    props.PropVector("Lcl Translation", "Lcl Translation", "", "A", 0.0, 0.0, 0.0);
    props.PropVector("Lcl Rotation", "Lcl Rotation", "", "A", 0.0, 0.0, 0.0);
    // Geometry is written in metres while the file declares centimetre units, so the node
    // carries the 100x that converts between them - the same arrangement the reference
    // models use.
    props.PropVector("Lcl Scaling", "Lcl Scaling", "", "A", 100.0, 100.0, 100.0);
    props.PropInt("DefaultAttributeIndex", "int", "Integer", "", 0);
    props.PropInt("InheritType", "enum", "", "", 1);

    model.Child("MultiLayer").Int32(0);
    model.Child("MultiTake").Int32(0);
    model.Child("Shading").Bool(true);
    model.Child("Culling").String("CullingOff");
}

void WriteMaterial(fbx::Node& objects, int64_t id, const ObjMaterial& material)
{
    fbx::Node& node = objects.Child("Material");
    node.Int64(id).String(fbx::ObjectName(Narrow(material.name), "Material")).String("");
    node.Child("Version").Int32(102);
    node.Child("ShadingModel").String("Phong");
    node.Child("MultiLayer").Int32(0);

    fbx::Node& props = node.Child("Properties70");
    props.PropVector("DiffuseColor", "Color", "", "A",
                     material.diffuse[0], material.diffuse[1], material.diffuse[2]);
    props.PropDouble("DiffuseFactor", "Number", "", "A", 1.0);
    props.PropVector("AmbientColor", "Color", "", "A",
                     material.ambient[0], material.ambient[1], material.ambient[2]);
    props.PropDouble("AmbientFactor", "Number", "", "A", 1.0);
    props.PropVector("SpecularColor", "Color", "", "A",
                     material.specular[0], material.specular[1], material.specular[2]);
    props.PropDouble("SpecularFactor", "Number", "", "A", 1.0);
    props.PropDouble("Shininess", "Number", "", "A", material.shininess);
    props.PropDouble("ShininessExponent", "Number", "", "A", material.shininess);
    props.PropVector("EmissiveColor", "Color", "", "A",
                     material.emissive[0], material.emissive[1], material.emissive[2]);
    props.PropDouble("EmissiveFactor", "Number", "", "A", 1.0);
    props.PropDouble("Opacity", "Number", "", "A", material.opacity);
    props.PropDouble("TransparencyFactor", "Number", "", "A", 1.0 - material.opacity);
}

void WriteTexture(fbx::Node& objects, int64_t textureId, int64_t videoId,
                  const std::wstring& relativePath, const std::wstring& absolutePath,
                  const char* slot)
{
    const std::string relative = Narrow(ToBackslashes(relativePath));
    const std::string absolute = Narrow(ToBackslashes(absolutePath));
    const std::string mediaName = Narrow(FileName(relativePath));

    {
        fbx::Node& video = objects.Child("Video");
        video.Int64(videoId).String(fbx::ObjectName(mediaName, "Video")).String("Clip");
        video.Child("Type").String("Clip");
        fbx::Node& props = video.Child("Properties70");
        props.PropString("Path", "KString", "Url", "", absolute);
        video.Child("UseMipMap").Int32(0);
        video.Child("Filename").String(absolute);
        video.Child("RelativeFilename").String(relative);
    }
    {
        fbx::Node& texture = objects.Child("Texture");
        texture.Int64(textureId).String(fbx::ObjectName(slot, "Texture")).String("");
        texture.Child("Type").String("TextureVideoClip");
        texture.Child("Version").Int32(202);
        texture.Child("TextureName").String(fbx::ObjectName(slot, "Texture"));
        texture.Child("Media").String(fbx::ObjectName(mediaName, "Video"));
        texture.Child("FileName").String(absolute);
        texture.Child("RelativeFilename").String(relative);
        fbx::Node& props = texture.Child("Properties70");
        props.PropBool("UseMaterial", "bool", "", "", true);
    }
}

void AddConnection(fbx::Node& connections, const char* kind, int64_t child, int64_t parent,
                   const char* property = nullptr)
{
    fbx::Node& c = connections.Child("C");
    c.String(kind).Int64(child).Int64(parent);
    if (property) c.String(property);
}

struct TextureEntry
{
    size_t material = 0;
    std::wstring relative;
    const char* slot = "";
    const char* connectProperty = "";
    int64_t textureId = 0;
    int64_t videoId = 0;
};

}  // namespace

bool ExportObjToFbx(const ObjModel& model,
                    const std::wstring& outPath,
                    const FbxExportOptions& options,
                    const JobSink& sink,
                    FbxExportStats& stats,
                    std::wstring& error)
{
    for (const ObjCorner& corner : model.corners)
    {
        if (corner.position < 0 || corner.position >= static_cast<int>(model.positionCount()))
        {
            error = L"a face refers to a vertex that does not exist";
            return false;
        }
    }

    // IndexToDirect layers need an index for every polygon corner, so a partially indexed
    // attribute is dropped rather than written half-broken.
    bool wantNormals = model.hasNormals();
    bool wantUvs = model.hasUvs();
    for (const ObjCorner& corner : model.corners)
    {
        if (corner.normal < 0 || corner.normal >= static_cast<int>(model.normalCount())) wantNormals = false;
        if (corner.uv < 0 || corner.uv >= static_cast<int>(model.uvCount())) wantUvs = false;
    }
    if (model.hasNormals() && !wantNormals)
        sink.say(LogLevel::Warning, L"    not every face has normals - normals were left out "
                                    L"(the engine regenerates them on load)");
    if (model.hasUvs() && !wantUvs)
        sink.say(LogLevel::Warning, L"    not every face has texture coordinates - UVs were left out");

    const PolygonStream polygons = BuildPolygons(model, options.triangulate, wantNormals, wantUvs);
    if (polygons.awkwardFaces > 0)
        sink.say(LogLevel::Warning,
                 Format(L"    %d face(s) are self-touching or degenerate and were split with a "
                        L"simple fan", polygons.awkwardFaces));
    const std::wstring name = options.modelName.empty() ? model.name : options.modelName;
    const std::string narrowName = Narrow(name);
    const std::string creator = "OBJtoFBX Converter";

    IdSource ids;
    const int64_t sceneId = ids.next();
    const int64_t modelId = ids.next();
    const int64_t geometryId = ids.next();

    std::vector<TextureEntry> textures;
    if (options.includeTextures)
    {
        for (size_t i = 0; i < model.materials.size(); ++i)
        {
            const ObjMaterial& material = model.materials[i];
            auto add = [&](const std::wstring& path, const char* slot, const char* property) {
                if (path.empty()) return;
                TextureEntry entry;
                entry.material = i;
                entry.relative = path;
                entry.slot = slot;
                entry.connectProperty = property;
                textures.push_back(entry);
            };
            add(material.diffuseTexture, "base_color_texture", "DiffuseColor");
            add(material.specularTexture, "specular_texture", "SpecularColor");
            add(material.normalTexture, "normal_map_texture", "NormalMap");
        }
    }

    // Root records are built as locals and moved in, so no reference into the vector is ever
    // held across a push_back.
    std::vector<fbx::Node> document;

    {
        fbx::Node node("FBXHeaderExtension");
        FillHeaderExtension(node, creator);
        document.push_back(std::move(node));
    }
    {
        fbx::Node node("CreationTime");
        node.String("1970-01-01 00:00:00:000");
        document.push_back(std::move(node));
    }
    {
        fbx::Node node("Creator");
        node.String(creator);
        document.push_back(std::move(node));
    }
    {
        fbx::Node node("GlobalSettings");
        FillGlobalSettings(node);
        document.push_back(std::move(node));
    }
    {
        fbx::Node node("Documents");
        FillDocuments(node, sceneId);
        document.push_back(std::move(node));
    }
    document.push_back(fbx::Node("References"));
    {
        fbx::Node node("Definitions");
        FillDefinitions(node, static_cast<int>(model.materials.size()),
                        static_cast<int>(textures.size()));
        document.push_back(std::move(node));
    }

    std::vector<int64_t> materialIds;
    materialIds.reserve(model.materials.size());
    {
        fbx::Node objects("Objects");
        WriteGeometry(objects, geometryId, narrowName, model, polygons, wantNormals, wantUvs);
        WriteModelNode(objects, modelId, narrowName);

        for (const ObjMaterial& material : model.materials)
        {
            const int64_t id = ids.next();
            materialIds.push_back(id);
            WriteMaterial(objects, id, material);
        }
        for (TextureEntry& entry : textures)
        {
            entry.textureId = ids.next();
            entry.videoId = ids.next();
            WriteTexture(objects, entry.textureId, entry.videoId, entry.relative,
                         JoinPath(model.sourceDir, entry.relative), entry.slot);
        }
        document.push_back(std::move(objects));
    }

    {
        fbx::Node connections("Connections");
        AddConnection(connections, "OO", modelId, 0);
        AddConnection(connections, "OO", geometryId, modelId);
        // The order of these material connections is what LayerElementMaterial indices mean.
        for (int64_t id : materialIds)
            AddConnection(connections, "OO", id, modelId);
        for (const TextureEntry& entry : textures)
        {
            AddConnection(connections, "OP", entry.textureId, materialIds[entry.material],
                          entry.connectProperty);
            AddConnection(connections, "OO", entry.videoId, entry.textureId);
        }
        document.push_back(std::move(connections));
    }

    if (!fbx::WriteDocument(outPath, document, error))
        return false;

    stats.vertices = static_cast<int>(model.positionCount());
    stats.polygons = polygons.polygons;
    stats.triangles = polygons.triangles;
    stats.materials = static_cast<int>(model.materials.size());
    stats.textures = static_cast<int>(textures.size());
    stats.wroteNormals = wantNormals;
    stats.wroteUvs = wantUvs;

    FILE* f = nullptr;
    if (_wfopen_s(&f, outPath.c_str(), L"rb") == 0 && f)
    {
        std::fseek(f, 0, SEEK_END);
        stats.fileBytes = std::ftell(f);
        std::fclose(f);
    }
    return true;
}
