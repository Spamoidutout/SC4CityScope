// stb_image_write (public domain / MIT, Sean Barrett) built without the C runtime: PNG and JPEG.
#define STBI_WRITE_NO_STDIO
#define STBIW_ASSERT(x) ((void)0)
#define STBIW_MALLOC(sz) STB_Malloc(sz)
#define STBIW_REALLOC(p, newsz) STB_Realloc(p, newsz)
#define STBIW_FREE(p) STB_Free(p)
#define STBIW_MEMMOVE(a, b, sz) memmove(a, b, sz)
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

int CS_WritePngToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, const void* rgba, int stride)
{
	return stbi_write_png_to_func(fn, ctx, w, h, 4, rgba, stride);
}

// comp = channels (1 = grey)
int CS_WritePngCompToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, int comp, const void* data, int stride)
{
	return stbi_write_png_to_func(fn, ctx, w, h, comp, data, stride);
}

int CS_WriteJpgToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, const void* rgb, int quality)
{
	return stbi_write_jpg_to_func(fn, ctx, w, h, 3, rgb, quality);
}

void CS_SetPngCompressionLevel(int level) { stbi_write_png_compression_level = level; }
