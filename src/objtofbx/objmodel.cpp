#include "objmodel.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "../core/strutil.h"

namespace {

// OBJ files are ASCII by spec; paths inside them may still carry non-ASCII bytes, so
// everything is read as bytes and widened as UTF-8 with a Latin-1 fallback.
std::wstring Widen(const std::string& text)
{
    if (text.empty()) return std::wstring();

    const int needed = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(),
                                             static_cast<int>(text.size()), nullptr, 0);
    if (needed > 0)
    {
        std::wstring wide(static_cast<size_t>(needed), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &wide[0], needed);
        return wide;
    }

    std::wstring wide;
    wide.reserve(text.size());
    for (unsigned char c : text) wide.push_back(static_cast<wchar_t>(c));
    return wide;
}

std::string Trim(const std::string& s)
{
    size_t begin = 0;
    size_t end = s.size();
    while (begin < end && (s[begin] == ' ' || s[begin] == '\t' || s[begin] == '\r')) ++begin;
    while (end > begin && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r')) --end;
    return s.substr(begin, end - begin);
}

std::vector<std::string> Split(const std::string& line)
{
    std::vector<std::string> tokens;
    size_t i = 0;
    while (i < line.size())
    {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
        const size_t start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r') ++i;
        if (i > start) tokens.push_back(line.substr(start, i - start));
    }
    return tokens;
}

double ToDouble(const std::string& token)
{
    return std::strtod(token.c_str(), nullptr);
}

bool LooksNumeric(const std::string& token)
{
    if (token.empty()) return false;
    char* end = nullptr;
    std::strtod(token.c_str(), &end);
    return end != token.c_str() && *end == '\0';
}

// map_Kd may carry options ("-s 1 1 1 -o 0 0 0 file.png") and the path itself may contain
// spaces, so options are stepped over and whatever remains is joined back together.
std::string ParseMapPath(const std::string& rest)
{
    const std::vector<std::string> tokens = Split(rest);
    size_t i = 0;
    while (i < tokens.size() && !tokens[i].empty() && tokens[i][0] == '-')
    {
        ++i;  // the option itself
        while (i < tokens.size() && LooksNumeric(tokens[i])) ++i;
        // -bm/-boost style options take a single value that we have already skipped;
        // string-valued options such as "-type sphere" consume one more token.
        if (i < tokens.size() && !tokens[i].empty() && tokens[i][0] != '-' &&
            i > 0 && (tokens[i - 1] == "-type" || tokens[i - 1] == "-imfchan"))
        {
            ++i;
        }
    }

    std::string path;
    for (; i < tokens.size(); ++i)
    {
        if (!path.empty()) path += ' ';
        path += tokens[i];
    }
    return path;
}

// OBJ indices are 1-based; negative values count backwards from the current array end.
int ResolveIndex(long value, size_t currentCount)
{
    if (value > 0) return static_cast<int>(value - 1);
    if (value < 0) return static_cast<int>(static_cast<long>(currentCount) + value);
    return -1;
}

void ParseCorner(const std::string& token, const ObjModel& model, ObjCorner& corner)
{
    // Forms: v, v/vt, v/vt/vn, v//vn
    long values[3] = { 0, 0, 0 };
    int slot = 0;
    size_t i = 0;
    while (i <= token.size() && slot < 3)
    {
        size_t next = token.find('/', i);
        if (next == std::string::npos) next = token.size();
        if (next > i)
            values[slot] = std::strtol(token.substr(i, next - i).c_str(), nullptr, 10);
        ++slot;
        i = next + 1;
    }

    corner.position = ResolveIndex(values[0], model.positionCount());
    corner.uv = values[1] ? ResolveIndex(values[1], model.uvCount()) : -1;
    corner.normal = values[2] ? ResolveIndex(values[2], model.normalCount()) : -1;
}

bool ReadTextFile(const std::wstring& path, std::string& out)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;

    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size > 0)
    {
        out.resize(static_cast<size_t>(size));
        if (std::fread(&out[0], 1, out.size(), f) != out.size()) out.clear();
    }
    std::fclose(f);
    return !out.empty();
}

void ForEachLine(const std::string& text, const std::function<void(const std::string&)>& body)
{
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        body(text.substr(start, end - start));
        if (end == text.size()) break;
        start = end + 1;
    }
}

void LoadMtl(const std::wstring& path, ObjModel& model, const JobSink& sink)
{
    std::string text;
    if (!ReadTextFile(path, text))
    {
        sink.say(LogLevel::Warning, L"    material library not found: " + FileName(path) +
                                        L" (materials will fall back to defaults)");
        return;
    }

    ObjMaterial* current = nullptr;
    ForEachLine(text, [&](const std::string& rawLine) {
        const std::string line = Trim(rawLine);
        if (line.empty() || line[0] == '#') return;

        const size_t space = line.find_first_of(" \t");
        const std::string key = line.substr(0, space);
        const std::string rest = (space == std::string::npos) ? std::string() : Trim(line.substr(space + 1));

        if (key == "newmtl")
        {
            model.materials.push_back(ObjMaterial());
            current = &model.materials.back();
            current->name = Widen(rest);
            return;
        }
        if (!current) return;

        const std::vector<std::string> tokens = Split(rest);
        auto readColor = [&](double* target) {
            for (size_t i = 0; i < 3 && i < tokens.size(); ++i) target[i] = ToDouble(tokens[i]);
        };

        if (key == "Kd") readColor(current->diffuse);
        else if (key == "Ka") readColor(current->ambient);
        else if (key == "Ks") readColor(current->specular);
        else if (key == "Ke") readColor(current->emissive);
        else if (key == "Ns" && !tokens.empty()) current->shininess = ToDouble(tokens[0]);
        else if (key == "d" && !tokens.empty()) current->opacity = ToDouble(tokens[0]);
        else if (key == "Tr" && !tokens.empty()) current->opacity = 1.0 - ToDouble(tokens[0]);
        else if (key == "map_Kd") current->diffuseTexture = Widen(ParseMapPath(rest));
        else if (key == "map_Ks") current->specularTexture = Widen(ParseMapPath(rest));
        else if (key == "map_Bump" || key == "map_bump" || key == "bump" || key == "norm")
            current->normalTexture = Widen(ParseMapPath(rest));
    });
}

}  // namespace

bool LoadObj(const std::wstring& path, ObjModel& out, const JobSink& sink)
{
    std::string text;
    if (!ReadTextFile(path, text))
    {
        sink.say(LogLevel::Error, FileName(path) + L": cannot read file");
        return false;
    }

    out = ObjModel();
    out.name = FileStem(path);
    out.sourceDir = ParentDirectory(path);

    std::map<std::wstring, int> materialIndex;
    int currentMaterial = -1;
    bool warnedMissingMaterial = false;

    // Faces reference the arrays as they stood when the face was written, which is why the
    // whole file is walked in order rather than gathered per section.
    ForEachLine(text, [&](const std::string& rawLine) {
        const std::string line = Trim(rawLine);
        if (line.empty() || line[0] == '#') return;

        const size_t space = line.find_first_of(" \t");
        if (space == std::string::npos) return;
        const std::string key = line.substr(0, space);
        const std::string rest = Trim(line.substr(space + 1));

        if (key == "v")
        {
            const std::vector<std::string> t = Split(rest);
            if (t.size() >= 3)
            {
                out.positions.push_back(ToDouble(t[0]));
                out.positions.push_back(ToDouble(t[1]));
                out.positions.push_back(ToDouble(t[2]));
            }
        }
        else if (key == "vt")
        {
            const std::vector<std::string> t = Split(rest);
            if (t.size() >= 2)
            {
                out.uvs.push_back(ToDouble(t[0]));
                out.uvs.push_back(ToDouble(t[1]));
            }
            else if (t.size() == 1)
            {
                out.uvs.push_back(ToDouble(t[0]));
                out.uvs.push_back(0.0);
            }
        }
        else if (key == "vn")
        {
            const std::vector<std::string> t = Split(rest);
            if (t.size() >= 3)
            {
                out.normals.push_back(ToDouble(t[0]));
                out.normals.push_back(ToDouble(t[1]));
                out.normals.push_back(ToDouble(t[2]));
            }
        }
        else if (key == "f")
        {
            const std::vector<std::string> t = Split(rest);
            if (t.size() < 3) return;

            ObjFace face;
            face.firstCorner = static_cast<int>(out.corners.size());
            face.cornerCount = static_cast<int>(t.size());
            face.material = currentMaterial;

            for (const std::string& token : t)
            {
                ObjCorner corner;
                ParseCorner(token, out, corner);
                out.corners.push_back(corner);
            }
            out.faces.push_back(face);
        }
        else if (key == "usemtl")
        {
            const std::wstring name = Widen(rest);
            auto found = materialIndex.find(name);
            if (found != materialIndex.end())
            {
                currentMaterial = found->second;
            }
            else
            {
                // The .mtl may be missing or may not define this name; keep a placeholder so
                // the face still lands in its own material slot.
                ObjMaterial placeholder;
                placeholder.name = name;
                out.materials.push_back(placeholder);
                currentMaterial = static_cast<int>(out.materials.size() - 1);
                materialIndex.emplace(name, currentMaterial);
                if (!warnedMissingMaterial)
                {
                    warnedMissingMaterial = true;
                }
            }
        }
        else if (key == "mtllib")
        {
            out.mtlLib = Widen(rest);
        }
    });

    // The .mtl is loaded after the OBJ so that usemtl order defines material order, which is
    // what the FBX material indices refer to.
    if (!out.mtlLib.empty())
    {
        std::vector<ObjMaterial> fromFile;
        {
            ObjModel scratch;
            LoadMtl(JoinPath(out.sourceDir, out.mtlLib), scratch, sink);
            fromFile = std::move(scratch.materials);
        }

        for (const ObjMaterial& defined : fromFile)
        {
            auto found = materialIndex.find(defined.name);
            if (found != materialIndex.end())
            {
                const std::wstring keep = out.materials[static_cast<size_t>(found->second)].name;
                out.materials[static_cast<size_t>(found->second)] = defined;
                out.materials[static_cast<size_t>(found->second)].name = keep;
            }
        }
    }

    if (out.faces.empty())
    {
        sink.say(LogLevel::Error, FileName(path) + L": no faces found");
        return false;
    }

    // Every face needs a material slot; FBX addresses materials by index per polygon.
    if (out.materials.empty())
    {
        ObjMaterial fallback;
        fallback.name = out.name;
        out.materials.push_back(fallback);
        sink.say(LogLevel::Warning, L"    no usemtl in the file, a single \"" + fallback.name +
                                        L"\" material was created");
    }
    for (ObjFace& face : out.faces)
        if (face.material < 0) face.material = 0;

    return true;
}
