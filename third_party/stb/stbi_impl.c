// stb_image (public domain / MIT, Sean Barrett) built without the C runtime: PNG and (0.9.28) JPEG decoding.
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_THREAD_LOCALS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MALLOC(sz) STB_Malloc(sz)
#define STBI_REALLOC(p, newsz) STB_Realloc(p, newsz)
#define STBI_FREE(p) STB_Free(p)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

unsigned char* CS_LoadPngFromMemory(const unsigned char* data, int len, int* w, int* h)
{
	int comp = 0;
	return stbi_load_from_memory(data, len, w, h, &comp, 4);
}

// comp = channels wanted (1 = grey, 4 = RGBA)
unsigned char* CS_LoadImageFromMemory(const unsigned char* data, int len, int* w, int* h, int comp)
{
	int got = 0;
	return stbi_load_from_memory(data, len, w, h, &got, comp);
}

void CS_FreeImage(void* p) { stbi_image_free(p); }
