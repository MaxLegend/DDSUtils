#include "bc3.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace {

inline int ClampI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline float ClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ------------------------------------------------------------- colour endpoints

inline uint16_t Pack565(const float c[3])
{
    const int r = ClampI(static_cast<int>(std::lround(c[0] * (31.0f / 255.0f))), 0, 31);
    const int g = ClampI(static_cast<int>(std::lround(c[1] * (63.0f / 255.0f))), 0, 63);
    const int b = ClampI(static_cast<int>(std::lround(c[2] * (31.0f / 255.0f))), 0, 31);
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

inline void Unpack565(uint16_t v, float c[3])
{
    const int r = (v >> 11) & 31;
    const int g = (v >> 5) & 63;
    const int b = v & 31;
    c[0] = static_cast<float>((r << 3) | (r >> 2));
    c[1] = static_cast<float>((g << 2) | (g >> 4));
    c[2] = static_cast<float>((b << 3) | (b >> 2));
}

void BuildColorPalette(uint16_t c0, uint16_t c1, float palette[4][3])
{
    Unpack565(c0, palette[0]);
    Unpack565(c1, palette[1]);
    for (int k = 0; k < 3; ++k)
    {
        palette[2][k] = (2.0f * palette[0][k] + palette[1][k]) * (1.0f / 3.0f);
        palette[3][k] = (palette[0][k] + 2.0f * palette[1][k]) * (1.0f / 3.0f);
    }
}

// Assigns every pixel to its closest palette entry and returns the total error.
float AssignIndices(const float pts[16][3], uint16_t c0, uint16_t c1, const float w[3], uint32_t& indices)
{
    float palette[4][3];
    BuildColorPalette(c0, c1, palette);

    uint32_t packed = 0;
    float total = 0.0f;
    for (int i = 0; i < 16; ++i)
    {
        float best = 3.4e38f;
        int bestIdx = 0;
        for (int p = 0; p < 4; ++p)
        {
            const float dr = pts[i][0] - palette[p][0];
            const float dg = pts[i][1] - palette[p][1];
            const float db = pts[i][2] - palette[p][2];
            const float err = w[0] * dr * dr + w[1] * dg * dg + w[2] * db * db;
            if (err < best)
            {
                best = err;
                bestIdx = p;
            }
        }
        packed |= static_cast<uint32_t>(bestIdx) << (2 * i);
        total += best;
    }
    indices = packed;
    return total;
}

// Least-squares refit of the two endpoints while the index assignment is held fixed.
void RefitEndpoints(const float pts[16][3], uint32_t indices, float e0[3], float e1[3])
{
    // Weight of endpoint 0 for each index value: idx0 -> c0, idx1 -> c1, idx2/idx3 -> 2/3, 1/3.
    static const float kWeight[4] = { 1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f };

    float a = 0.0f, b = 0.0f, c = 0.0f;
    float px[3] = { 0.0f, 0.0f, 0.0f };
    float py[3] = { 0.0f, 0.0f, 0.0f };

    for (int i = 0; i < 16; ++i)
    {
        const float w0 = kWeight[(indices >> (2 * i)) & 3u];
        const float w1 = 1.0f - w0;
        a += w0 * w0;
        b += w0 * w1;
        c += w1 * w1;
        for (int k = 0; k < 3; ++k)
        {
            px[k] += w0 * pts[i][k];
            py[k] += w1 * pts[i][k];
        }
    }

    const float det = a * c - b * b;
    if (std::fabs(det) < 1e-5f) return;

    const float inv = 1.0f / det;
    for (int k = 0; k < 3; ++k)
    {
        e0[k] = ClampF((c * px[k] - b * py[k]) * inv, 0.0f, 255.0f);
        e1[k] = ClampF((a * py[k] - b * px[k]) * inv, 0.0f, 255.0f);
    }
}

void PrincipalAxis(const float pts[16][3], const float mean[3], float axis[3])
{
    float cov[6] = { 0, 0, 0, 0, 0, 0 };  // xx xy xz yy yz zz
    for (int i = 0; i < 16; ++i)
    {
        const float dx = pts[i][0] - mean[0];
        const float dy = pts[i][1] - mean[1];
        const float dz = pts[i][2] - mean[2];
        cov[0] += dx * dx; cov[1] += dx * dy; cov[2] += dx * dz;
        cov[3] += dy * dy; cov[4] += dy * dz; cov[5] += dz * dz;
    }

    // Seed the power iteration with the highest-variance axis so it converges fast
    // and stays stable on degenerate blocks.
    float v[3];
    if (cov[0] >= cov[3] && cov[0] >= cov[5])      { v[0] = 1; v[1] = 0; v[2] = 0; }
    else if (cov[3] >= cov[5])                     { v[0] = 0; v[1] = 1; v[2] = 0; }
    else                                           { v[0] = 0; v[1] = 0; v[2] = 1; }

    for (int it = 0; it < 12; ++it)
    {
        const float x = cov[0] * v[0] + cov[1] * v[1] + cov[2] * v[2];
        const float y = cov[1] * v[0] + cov[3] * v[1] + cov[4] * v[2];
        const float z = cov[2] * v[0] + cov[4] * v[1] + cov[5] * v[2];
        const float len = std::sqrt(x * x + y * y + z * z);
        if (len < 1e-8f) break;
        v[0] = x / len; v[1] = y / len; v[2] = z / len;
    }
    axis[0] = v[0]; axis[1] = v[1]; axis[2] = v[2];
}

void CompressColorBlock(const uint8_t block[64], const float w[3], uint8_t out[8])
{
    float pts[16][3];
    float mean[3] = { 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < 16; ++i)
    {
        for (int k = 0; k < 3; ++k)
        {
            pts[i][k] = static_cast<float>(block[i * 4 + k]);
            mean[k] += pts[i][k];
        }
    }
    for (int k = 0; k < 3; ++k) mean[k] *= 1.0f / 16.0f;

    // Flat block: one endpoint is enough and quantisation noise is nil.
    bool flat = true;
    for (int i = 1; i < 16 && flat; ++i)
        for (int k = 0; k < 3; ++k)
            if (block[i * 4 + k] != block[k]) { flat = false; break; }

    if (flat)
    {
        const uint16_t c = Pack565(pts[0]);
        out[0] = static_cast<uint8_t>(c & 0xFF);
        out[1] = static_cast<uint8_t>(c >> 8);
        out[2] = static_cast<uint8_t>(c & 0xFF);
        out[3] = static_cast<uint8_t>(c >> 8);
        std::memset(out + 4, 0, 4);
        return;
    }

    float axis[3];
    PrincipalAxis(pts, mean, axis);

    float tMin = 3.4e38f, tMax = -3.4e38f;
    for (int i = 0; i < 16; ++i)
    {
        const float t = (pts[i][0] - mean[0]) * axis[0] +
                        (pts[i][1] - mean[1]) * axis[1] +
                        (pts[i][2] - mean[2]) * axis[2];
        tMin = std::min(tMin, t);
        tMax = std::max(tMax, t);
    }

    float e0[3], e1[3];
    for (int k = 0; k < 3; ++k)
    {
        e0[k] = ClampF(mean[k] + axis[k] * tMax, 0.0f, 255.0f);
        e1[k] = ClampF(mean[k] + axis[k] * tMin, 0.0f, 255.0f);
    }

    uint16_t bestC0 = Pack565(e0);
    uint16_t bestC1 = Pack565(e1);
    uint32_t bestIndices = 0;
    float bestError = AssignIndices(pts, bestC0, bestC1, w, bestIndices);

    // A few rounds of "refit endpoints, then reassign indices" - this is what lifts
    // quality from a plain bounding-box fit to something close to a proper encoder.
    for (int iter = 0; iter < 4; ++iter)
    {
        float r0[3], r1[3];
        Unpack565(bestC0, r0);
        Unpack565(bestC1, r1);
        RefitEndpoints(pts, bestIndices, r0, r1);

        const uint16_t c0 = Pack565(r0);
        const uint16_t c1 = Pack565(r1);
        if (c0 == bestC0 && c1 == bestC1) break;

        uint32_t indices = 0;
        const float err = AssignIndices(pts, c0, c1, w, indices);
        if (err >= bestError) break;

        bestError = err;
        bestC0 = c0;
        bestC1 = c1;
        bestIndices = indices;
    }

    // BC2/BC3 colour blocks are always decoded in four-colour mode, but keeping the
    // canonical c0 >= c1 ordering also satisfies BC1-rule software decoders/viewers.
    if (bestC0 < bestC1)
    {
        std::swap(bestC0, bestC1);
        bestIndices ^= 0x55555555u;  // 0<->1, 2<->3
    }
    else if (bestC0 == bestC1)
    {
        bestIndices = 0;
    }

    out[0] = static_cast<uint8_t>(bestC0 & 0xFF);
    out[1] = static_cast<uint8_t>(bestC0 >> 8);
    out[2] = static_cast<uint8_t>(bestC1 & 0xFF);
    out[3] = static_cast<uint8_t>(bestC1 >> 8);
    for (int i = 0; i < 4; ++i)
        out[4 + i] = static_cast<uint8_t>((bestIndices >> (8 * i)) & 0xFF);
}

// --------------------------------------------------------------- alpha (BC4)

inline void BuildAlphaPalette(int a0, int a1, int palette[8])
{
    palette[0] = a0;
    palette[1] = a1;
    if (a0 > a1)
    {
        for (int i = 2; i < 8; ++i)
            palette[i] = ((8 - i) * a0 + (i - 1) * a1) / 7;
    }
    else
    {
        for (int i = 2; i < 6; ++i)
            palette[i] = ((6 - i) * a0 + (i - 1) * a1) / 5;
        palette[6] = 0;
        palette[7] = 255;
    }
}

int AlphaError(const uint8_t alpha[16], int a0, int a1, uint8_t indices[16])
{
    int palette[8];
    BuildAlphaPalette(a0, a1, palette);

    int total = 0;
    for (int i = 0; i < 16; ++i)
    {
        int best = 1 << 30;
        int bestIdx = 0;
        for (int p = 0; p < 8; ++p)
        {
            const int d = static_cast<int>(alpha[i]) - palette[p];
            const int err = d * d;
            if (err < best)
            {
                best = err;
                bestIdx = p;
            }
        }
        indices[i] = static_cast<uint8_t>(bestIdx);
        total += best;
    }
    return total;
}

void CompressAlphaBlock(const uint8_t block[64], uint8_t out[8])
{
    uint8_t alpha[16];
    int lo = 255, hi = 0;
    for (int i = 0; i < 16; ++i)
    {
        alpha[i] = block[i * 4 + 3];
        lo = std::min(lo, static_cast<int>(alpha[i]));
        hi = std::max(hi, static_cast<int>(alpha[i]));
    }

    // Constant alpha (the common case for normal/surface/height maps) encodes to
    // the same bytes the reference textures use: a0 = a1 = value, all indices 0.
    if (lo == hi)
    {
        out[0] = static_cast<uint8_t>(hi);
        out[1] = static_cast<uint8_t>(lo);
        std::memset(out + 2, 0, 6);
        return;
    }

    // Pulling the endpoints inward often pays off: the interior gets finer steps and
    // the few outliers clamp to the ends.
    uint8_t bestIndices[16];
    int bestA0 = hi, bestA1 = lo;
    int bestError = AlphaError(alpha, hi, lo, bestIndices);

    for (int d0 = 0; d0 <= 2; ++d0)
    {
        for (int d1 = 0; d1 <= 2; ++d1)
        {
            if (d0 == 0 && d1 == 0) continue;
            const int a0 = hi - d0;
            const int a1 = lo + d1;
            if (a0 <= a1) continue;

            uint8_t indices[16];
            const int err = AlphaError(alpha, a0, a1, indices);
            if (err < bestError)
            {
                bestError = err;
                bestA0 = a0;
                bestA1 = a1;
                std::memcpy(bestIndices, indices, sizeof(indices));
            }
        }
    }

    uint64_t bits = 0;
    for (int i = 0; i < 16; ++i)
        bits |= static_cast<uint64_t>(bestIndices[i]) << (3 * i);

    out[0] = static_cast<uint8_t>(bestA0);
    out[1] = static_cast<uint8_t>(bestA1);
    for (int i = 0; i < 6; ++i)
        out[2 + i] = static_cast<uint8_t>((bits >> (8 * i)) & 0xFF);
}

void CompressRows(const Image& img, const float w[3], uint8_t* out, int blocksX, int rowBegin, int rowEnd)
{
    for (int by = rowBegin; by < rowEnd; ++by)
    {
        for (int bx = 0; bx < blocksX; ++bx)
        {
            uint8_t block[64];
            for (int y = 0; y < 4; ++y)
            {
                const int sy = std::min(by * 4 + y, img.height - 1);
                for (int x = 0; x < 4; ++x)
                {
                    const int sx = std::min(bx * 4 + x, img.width - 1);
                    std::memcpy(&block[(y * 4 + x) * 4], img.at(sx, sy), 4);
                }
            }

            uint8_t* dst = out + (static_cast<size_t>(by) * static_cast<size_t>(blocksX) +
                                  static_cast<size_t>(bx)) * 16u;
            CompressAlphaBlock(block, dst);
            CompressColorBlock(block, w, dst + 8);
        }
    }
}

}  // namespace

size_t Bc3SizeBytes(int width, int height)
{
    const size_t bx = static_cast<size_t>((width + 3) / 4);
    const size_t by = static_cast<size_t>((height + 3) / 4);
    return bx * by * 16u;
}

void CompressBC3(const Image& img, const BcOptions& options, std::vector<uint8_t>& out, int threadCount)
{
    const int blocksX = (img.width + 3) / 4;
    const int blocksY = (img.height + 3) / 4;
    out.assign(Bc3SizeBytes(img.width, img.height), 0);

    const float perceptual[3] = { 0.2126f, 0.7152f, 0.0722f };
    const float uniform[3]    = { 1.0f, 1.0f, 1.0f };
    const float* w = options.perceptual ? perceptual : uniform;

    threadCount = std::max(1, threadCount);
    if (threadCount > blocksY) threadCount = std::max(1, blocksY);

    if (threadCount == 1)
    {
        CompressRows(img, w, out.data(), blocksX, 0, blocksY);
        return;
    }

    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(threadCount));
    const int chunk = (blocksY + threadCount - 1) / threadCount;
    for (int t = 0; t < threadCount; ++t)
    {
        const int begin = t * chunk;
        const int end = std::min(blocksY, begin + chunk);
        if (begin >= end) break;
        workers.emplace_back([&img, w, &out, blocksX, begin, end]() {
            CompressRows(img, w, out.data(), blocksX, begin, end);
        });
    }
    for (std::thread& t : workers) t.join();
}

// --------------------------------------------------------------- decompressor

void DecompressBC3(const uint8_t* blocks, int width, int height, Image& out)
{
    out.allocate(width, height);
    const int blocksX = (width + 3) / 4;
    const int blocksY = (height + 3) / 4;

    for (int by = 0; by < blocksY; ++by)
    {
        for (int bx = 0; bx < blocksX; ++bx)
        {
            const uint8_t* src = blocks + (static_cast<size_t>(by) * static_cast<size_t>(blocksX) +
                                           static_cast<size_t>(bx)) * 16u;

            int alphaPalette[8];
            BuildAlphaPalette(src[0], src[1], alphaPalette);
            uint64_t alphaBits = 0;
            for (int i = 0; i < 6; ++i)
                alphaBits |= static_cast<uint64_t>(src[2 + i]) << (8 * i);

            const uint16_t c0 = static_cast<uint16_t>(src[8] | (src[9] << 8));
            const uint16_t c1 = static_cast<uint16_t>(src[10] | (src[11] << 8));
            float palette[4][3];
            BuildColorPalette(c0, c1, palette);
            uint32_t colorBits = 0;
            for (int i = 0; i < 4; ++i)
                colorBits |= static_cast<uint32_t>(src[12 + i]) << (8 * i);

            for (int y = 0; y < 4; ++y)
            {
                for (int x = 0; x < 4; ++x)
                {
                    const int px = bx * 4 + x;
                    const int py = by * 4 + y;
                    if (px >= width || py >= height) continue;

                    const int i = y * 4 + x;
                    const int ci = static_cast<int>((colorBits >> (2 * i)) & 3u);
                    const int ai = static_cast<int>((alphaBits >> (3 * i)) & 7u);

                    uint8_t* d = out.at(px, py);
                    for (int k = 0; k < 3; ++k)
                        d[k] = static_cast<uint8_t>(ClampI(static_cast<int>(std::lround(palette[ci][k])), 0, 255));
                    d[3] = static_cast<uint8_t>(alphaPalette[ai]);
                }
            }
        }
    }
}
