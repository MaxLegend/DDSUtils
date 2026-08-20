// Recognising PBR map types from file names, and how each type must be filtered.
#pragma once

#include <string>

#include "image.h"

enum class MapKind
{
    Albedo = 0,
    Normal,
    AO,
    Roughness,
    Metallic,
    Displacement,
    Count
};

constexpr int kMapKindCount = static_cast<int>(MapKind::Count);

const wchar_t* MapKindLabel(MapKind kind);

// The canonical suffix shown in the UI, e.g. "-basecolor".
const wchar_t* PrimarySuffix(MapKind kind);

// Colour is perceptual and must be filtered through the sRGB curve; everything else
// is linear data, and normals additionally need renormalising.
MapDomain DomainForMapKind(MapKind kind);

// Perceptual channel weighting only makes sense for colour. Packed data maps must be
// judged with equal weight per channel, since each channel is an independent signal.
bool PerceptualForMapKind(MapKind kind);

// Strips a recognised map suffix and returns the set's base name. Separators before the
// keyword may be '-', '_', '.' or a space. When the stem is nothing but the keyword
// (e.g. "normal.png" inside a per-material folder) the folder name is used instead.
// `detectedKind` receives MapKind::Count when no suffix matched.
std::wstring BaseNameFromFile(const std::wstring& path, MapKind* detectedKind);
