// Multithreaded BC3 (DXT5) block compressor.
#pragma once

#include <cstdint>
#include <vector>

#include "image.h"

struct BcOptions
{
    // Perceptual channel weighting helps albedo; packed data maps (surface, height)
    // must be judged with equal weight per channel, since each channel is its own signal.
    bool perceptual = true;
};

// Returns 16 bytes per 4x4 block, blocks in row-major order. Images whose size is
// not a multiple of 4 get their edge pixels replicated into the padding.
void CompressBC3(const Image& img, const BcOptions& options, std::vector<uint8_t>& out, int threadCount);

// Reference decoder - used by the self-test to verify the encoder.
void DecompressBC3(const uint8_t* blocks, int width, int height, Image& out);

size_t Bc3SizeBytes(int width, int height);
