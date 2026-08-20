#include "maps.h"

#include <filesystem>

#include "strutil.h"

namespace fs = std::filesystem;

namespace {

struct SuffixEntry
{
    MapKind kind;
    const wchar_t* keyword;
};

// The longest match wins, so "-basecolor" never loses to "-color".
const SuffixEntry kSuffixes[] = {
    { MapKind::Albedo,       L"basecolor" },
    { MapKind::Albedo,       L"basecolour" },
    { MapKind::Albedo,       L"base_color" },
    { MapKind::Albedo,       L"albedo" },
    { MapKind::Albedo,       L"diffuse" },
    { MapKind::Albedo,       L"color" },
    { MapKind::Albedo,       L"col" },
    { MapKind::Normal,       L"normalgl" },
    { MapKind::Normal,       L"normal_gl" },
    { MapKind::Normal,       L"normalmap" },
    { MapKind::Normal,       L"normal" },
    { MapKind::Normal,       L"nrm" },
    { MapKind::Normal,       L"nor" },
    { MapKind::AO,           L"ambientocclusion" },
    { MapKind::AO,           L"ambient_occlusion" },
    { MapKind::AO,           L"occlusion" },
    { MapKind::AO,           L"ao" },
    { MapKind::Roughness,    L"roughness" },
    { MapKind::Roughness,    L"rough" },
    { MapKind::Roughness,    L"rgh" },
    { MapKind::Metallic,     L"metallic" },
    { MapKind::Metallic,     L"metalness" },
    { MapKind::Metallic,     L"metallness" },
    { MapKind::Metallic,     L"metal" },
    { MapKind::Displacement, L"displacement" },
    { MapKind::Displacement, L"disp" },
    { MapKind::Displacement, L"height" },
};

bool IsSeparator(wchar_t c)
{
    return c == L'-' || c == L'_' || c == L'.' || c == L' ';
}

}  // namespace

const wchar_t* MapKindLabel(MapKind kind)
{
    switch (kind)
    {
        case MapKind::Albedo:       return L"albedo (basecolor)";
        case MapKind::Normal:       return L"normal";
        case MapKind::AO:           return L"ambient occlusion";
        case MapKind::Roughness:    return L"roughness";
        case MapKind::Metallic:     return L"metallic";
        case MapKind::Displacement: return L"displacement";
        default:                    return L"unknown";
    }
}

const wchar_t* PrimarySuffix(MapKind kind)
{
    switch (kind)
    {
        case MapKind::Albedo:       return L"-basecolor";
        case MapKind::Normal:       return L"-normal";
        case MapKind::AO:           return L"-ao";
        case MapKind::Roughness:    return L"-roughness";
        case MapKind::Metallic:     return L"-metallic";
        case MapKind::Displacement: return L"-displacement";
        default:                    return L"";
    }
}

MapDomain DomainForMapKind(MapKind kind)
{
    switch (kind)
    {
        case MapKind::Albedo: return MapDomain::SrgbColor;
        case MapKind::Normal: return MapDomain::NormalMap;
        default:              return MapDomain::LinearData;
    }
}

bool PerceptualForMapKind(MapKind kind)
{
    return kind == MapKind::Albedo;
}

std::wstring BaseNameFromFile(const std::wstring& path, MapKind* detectedKind)
{
    const fs::path parsed(path);
    const std::wstring stem = parsed.stem().wstring();
    const std::wstring lower = ToLower(stem);

    const SuffixEntry* best = nullptr;
    size_t bestLength = 0;

    for (const SuffixEntry& entry : kSuffixes)
    {
        const std::wstring keyword = entry.keyword;
        if (lower.size() < keyword.size()) continue;
        if (lower.compare(lower.size() - keyword.size(), keyword.size(), keyword) != 0) continue;

        const size_t cut = lower.size() - keyword.size();
        if (cut != 0 && !IsSeparator(lower[cut - 1])) continue;
        if (keyword.size() > bestLength)
        {
            bestLength = keyword.size();
            best = &entry;
        }
    }

    if (!best)
    {
        if (detectedKind) *detectedKind = MapKind::Count;
        return stem;
    }

    if (detectedKind) *detectedKind = best->kind;

    size_t cut = stem.size() - bestLength;
    while (cut > 0 && IsSeparator(stem[cut - 1])) --cut;

    if (cut == 0)
    {
        const std::wstring parent = parsed.parent_path().filename().wstring();
        return parent.empty() ? stem : parent;
    }
    return stem.substr(0, cut);
}
