// DDS container writer, byte-compatible with the DXT5 textures the game already ships.
#pragma once

#include <string>
#include <vector>

#include "bc3.h"
#include "image.h"

// Compresses every mip level to BC3 and writes a DXT5 .dds file:
//   header flags 0x000A1007, caps 0x00401008, FourCC 'DXT5', full mip chain -
//   identical to resources/textures/... in the game tree.
bool WriteDdsBc3(const std::wstring& path,
                 const std::vector<Image>& mips,
                 const BcOptions& options,
                 int threadCount,
                 std::wstring& error);
