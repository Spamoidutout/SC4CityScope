#pragma once
// 1.1.0: DXT texture compression of the neighbours' pictures (an eighth of the memory for DXT1, a quarter for DXT5).
#ifdef CS_DXT_STANDALONE
#include <stdint.h>
#include <stddef.h>
#else
#include "win32.h"
#endif

namespace Dxt {

// Bytes of a size x size texture (size: a multiple of 4).
inline uint32_t Bytes(int32_t size, bool dxt5) { return static_cast<uint32_t>((size / 4) * (size / 4) * (dxt5 ? 16 : 8)); }

// Tables of the compression: once, before compressing on several threads at a time.
void Init();

// Compresses the width x height rectangle at (x0, y0) of `argb` (0xAARRGGBB, `stride` pixels per row) into `out`, its
// 4 x 4 blocks row after row (width and height: multiples of 4; a band of block rows of a texture is compressed alone
// into its place in the texture's data).
//   DXT1 (dxt5 false): alpha on 1 bit (>= 128: opaque), the transparent texels black; the colours of a block fitted to
//                      its opaque texels only.
//   DXT5: the colours of every texel that has one (those spread into the transparent texels for the filtering) and the
//         alpha on 8 levels between the lowest and the highest of the block (0 and 255 kept exactly).
void Compress(const uint32_t* argb, int32_t stride, int32_t x0, int32_t y0, int32_t width, int32_t height, bool dxt5, uint8_t* out);

// Back to 0xAARRGGBB pixels (size x size, `argb` of size * size): 32-bit textures when the graphics driver refuses the
// compressed ones; the bench.
void Decompress(const uint8_t* in, int32_t size, bool dxt5, uint32_t* argb);

}
