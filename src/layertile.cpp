#include "layertile.h"

extern "C" {
	__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE hFile, void* lpBuffer, DWORD nNumberOfBytesToRead, DWORD* lpNumberOfBytesRead, void* lpOverlapped);
	__declspec(dllimport) DWORD WINAPI GetFileSize(HANDLE hFile, DWORD* lpFileSizeHigh);
	__declspec(dllimport) BOOL WINAPI DeleteFileA(const char* lpFileName);

	int CS_WritePngToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, const void* rgba, int stride);
	int CS_WritePngCompToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, int comp, const void* data, int stride);
	int CS_WriteJpgToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, const void* rgb, int quality);
	unsigned char* CS_LoadImageFromMemory(const unsigned char* data, int len, int* w, int* h, int comp);
	void CS_FreeImage(void* p);
}

namespace LayerTile {
namespace {

const int32_t kPixels = kSize * kSize;

void Path(char* out, const char* base, const char* ext) { StrCopy(out, 768, base); StrAppend(out, 768, ext); }

void WriteToFile(void* ctx, void* data, int size)
{
	DWORD written = 0;
	WriteFile(static_cast<HANDLE>(ctx), data, static_cast<DWORD>(size), &written, nullptr);
}

// Whole file (MemAlloc); nullptr when missing. *missing tells a missing file from an unreadable one.
uint8_t* ReadAll(const char* path, DWORD* size, bool* missing)
{
	*missing = false;
	HANDLE f = CreateFileA(path, 0x80000000 /* GENERIC_READ */, FILE_SHARE_READ, nullptr, 3 /* OPEN_EXISTING */, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { *missing = true; return nullptr; }
	*size = GetFileSize(f, nullptr);
	uint8_t* data = (*size > 0 && *size < 64u * 1024 * 1024) ? static_cast<uint8_t*>(MemAlloc(*size)) : nullptr;
	DWORD read = 0;
	if (data && !(ReadFile(f, data, *size, &read, nullptr) && read == *size)) { MemFree(data); data = nullptr; }
	CloseHandle(f);
	return data;
}

// Picture of kSize x kSize with `comp` channels into `out` (kPixels * comp bytes). 1 = done, 0 = missing, -1 = unreadable.
int32_t Decode(const char* path, int32_t comp, uint8_t* out)
{
	DWORD size = 0;
	bool missing = false;
	uint8_t* data = ReadAll(path, &size, &missing);
	if (missing) { return 0; }
	int32_t result = -1;
	if (data) {
		int w = 0, h = 0;
		unsigned char* pixels = CS_LoadImageFromMemory(data, static_cast<int>(size), &w, &h, comp);
		if (pixels && w == kSize && h == kSize) { memcpy(out, pixels, static_cast<size_t>(kPixels) * comp); result = 1; }
		if (pixels) { CS_FreeImage(pixels); }
		MemFree(data);
	}
	return result;
}

bool Create(const char* path, HANDLE* f)
{
	*f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	return *f != INVALID_HANDLE_VALUE;
}

// Colour for the JPEG: a transparent pixel takes the colour of the nearest visible pixel of its row, a row without any
// visible pixel that of the nearest row that has some. A jump from the city to black would leave a fringe along its
// outline once compressed (JPEG blurs the colour across the edge, the mask cuts it sharp).
void FillHidden(const uint8_t* rgba, uint8_t* rgb, uint8_t* rowHasVisible)
{
	uint16_t dist[kSize];
	for (int32_t y = 0; y < kSize; ++y) {
		const uint8_t* s = rgba + y * kSize * 4;
		uint8_t* d = rgb + y * kSize * 3;
		int32_t last = -1;
		for (int32_t x = 0; x < kSize; ++x) {
			if (s[x * 4 + 3]) { last = x; dist[x] = 0; d[x * 3] = s[x * 4]; d[x * 3 + 1] = s[x * 4 + 1]; d[x * 3 + 2] = s[x * 4 + 2]; }
			else if (last >= 0) { dist[x] = static_cast<uint16_t>(x - last); d[x * 3] = s[last * 4]; d[x * 3 + 1] = s[last * 4 + 1]; d[x * 3 + 2] = s[last * 4 + 2]; }
			else { dist[x] = 0xFFFF; }
		}
		rowHasVisible[y] = last >= 0 ? 1 : 0;
		if (last < 0) { continue; }
		int32_t next = -1;
		for (int32_t x = kSize - 1; x >= 0; --x) {
			if (s[x * 4 + 3]) { next = x; }
			else if (next >= 0 && next - x < dist[x]) { d[x * 3] = s[next * 4]; d[x * 3 + 1] = s[next * 4 + 1]; d[x * 3 + 2] = s[next * 4 + 2]; }
		}
	}
	for (int32_t y = 0; y < kSize; ++y) {
		if (rowHasVisible[y]) { continue; }
		int32_t best = -1;
		for (int32_t k = 1; k < kSize && best < 0; ++k) {
			if (y - k >= 0 && rowHasVisible[y - k]) { best = y - k; }
			else if (y + k < kSize && rowHasVisible[y + k]) { best = y + k; }
		}
		if (best >= 0) { memcpy(rgb + y * kSize * 3, rgb + best * kSize * 3, kSize * 3); }
		else { memset(rgb + y * kSize * 3, 0, kSize * 3); }
	}
}

}  // namespace

bool ParseName(const char* p, int32_t* x, int32_t* y)
{
	int32_t v[2];
	for (int32_t k = 0; k < 2; ++k) {
		const bool neg = *p == '-';
		if (neg) { ++p; }
		if (*p < '0' || *p > '9') { return false; }
		int32_t n = 0;
		while (*p >= '0' && *p <= '9') { n = n * 10 + (*p++ - '0'); }
		v[k] = neg ? -n : n;
		if (k == 0) { if (*p != '_') { return false; } ++p; }
	}
	if (!StrEqualsNoCase(p, ".png") && !StrEqualsNoCase(p, ".jpg") && !StrEqualsNoCase(p, ".raw")) { return false; }
	*x = v[0];
	*y = v[1];
	return true;
}

bool Load(const char* base, uint8_t* rgba)
{
	char path[768];
	Path(path, base, ".raw");
	{	// set aside while the photo was taken
		DWORD size = 0;
		bool missing = false;
		uint8_t* data = ReadAll(path, &size, &missing);
		if (data && size == static_cast<DWORD>(kBytes)) { memcpy(rgba, data, kBytes); MemFree(data); return true; }
		MemFree(data);
		if (!missing) { Log("  unreadable tile: %s", path); }
	}
	Path(path, base, ".png");
	int32_t r = Decode(path, 4, rgba);
	if (r != 1) {
		char jpg[768];
		Path(jpg, base, ".jpg");
		const int32_t rj = Decode(jpg, 4, rgba);  // alpha 255
		if (rj != 0 || r == 0) { r = rj; StrCopy(path, sizeof(path), jpg); }  // an unreadable .png alone is reported as such
		if (r == 1) {
			uint8_t* mask = static_cast<uint8_t*>(MemAlloc(kPixels));
			char maskPath[768];
			Path(maskPath, base, ".mask.png");
			const int32_t m = mask ? Decode(maskPath, 1, mask) : -1;
			if (m == 1) {
				for (int32_t i = 0; i < kPixels; ++i) {
					uint8_t* p = rgba + i * 4;
					p[3] = mask[i];
					if (!mask[i]) { p[0] = p[1] = p[2] = 0; }  // as in a PNG tile
				}
			}
			else if (m < 0) { r = -1; StrCopy(path, sizeof(path), maskPath); }
			MemFree(mask);
		}
	}
	if (r != 1) {
		memset(rgba, 0, kBytes);
		if (r < 0) { Log("  unreadable tile: %s", path); }
	}
	return r == 1;
}

bool SavePng(const char* base, const uint8_t* rgba)
{
	char path[768];
	Path(path, base, ".png");
	HANDLE f;
	if (!Create(path, &f)) { return false; }
	const int ok = CS_WritePngToFunc(WriteToFile, f, kSize, kSize, rgba, kSize * 4);
	CloseHandle(f);
	if (ok) { Path(path, base, ".raw"); DeleteFileA(path); }
	return ok != 0;
}

bool SaveRaw(const char* base, const uint8_t* rgba)
{
	char path[768];
	Path(path, base, ".raw");
	HANDLE f;
	if (!Create(path, &f)) { return false; }
	DWORD written = 0;
	const bool ok = WriteFile(f, rgba, static_cast<DWORD>(kBytes), &written, nullptr) && written == static_cast<DWORD>(kBytes);
	CloseHandle(f);
	return ok;
}

bool SaveJpg(const char* base, const uint8_t* rgba, int32_t quality)
{
	// rgb (3 bytes per pixel), then the mask (1), then one byte per row
	uint8_t* work = static_cast<uint8_t*>(MemAlloc(static_cast<size_t>(kPixels) * 4 + kSize));
	if (!work) { return false; }
	uint8_t* rgb = work;
	uint8_t* mask = work + kPixels * 3;
	uint8_t* rows = mask + kPixels;
	bool opaque = true;
	for (int32_t i = 0; i < kPixels; ++i) { mask[i] = rgba[i * 4 + 3]; opaque = opaque && mask[i] == 255; }
	if (opaque) { for (int32_t i = 0; i < kPixels; ++i) { rgb[i * 3] = rgba[i * 4]; rgb[i * 3 + 1] = rgba[i * 4 + 1]; rgb[i * 3 + 2] = rgba[i * 4 + 2]; } }
	else { FillHidden(rgba, rgb, rows); }
	char path[768];
	bool ok = true;
	HANDLE f;
	Path(path, base, ".mask.png");
	if (opaque) { DeleteFileA(path); }
	else if ((ok = Create(path, &f)) != false) {
		ok = CS_WritePngCompToFunc(WriteToFile, f, kSize, kSize, 1, mask, kSize) != 0;
		CloseHandle(f);
	}
	if (ok) {
		Path(path, base, ".jpg");
		Encoded e = {};
		ok = CS_WriteJpgToFunc(EncodedPut, &e, kSize, kSize, rgb, quality) != 0;
		ok = EncodedSave(path, e) && ok;
	}
	if (ok) {
		Path(path, base, ".png"); DeleteFileA(path);
		Path(path, base, ".raw"); DeleteFileA(path);  // set aside while the photo was taken
	}
	MemFree(work);
	return ok;
}

void EncodedPut(void* encoded, void* data, int size)
{
	Encoded& e = *static_cast<Encoded*>(encoded);
	if (e.failed || size <= 0) { return; }
	if (e.size + static_cast<uint32_t>(size) > e.cap) {
		uint32_t cap = e.cap ? e.cap : 256 * 1024;
		while (cap < e.size + static_cast<uint32_t>(size)) { cap *= 2; }
		uint8_t* grown = static_cast<uint8_t*>(MemRealloc(e.data, cap));
		if (!grown) { e.failed = true; return; }
		e.data = grown;
		e.cap = cap;
	}
	if (size == 1) { e.data[e.size++] = *static_cast<const uint8_t*>(data); return; }
	memcpy(e.data + e.size, data, static_cast<size_t>(size));
	e.size += static_cast<uint32_t>(size);
}

bool EncodedSave(const char* path, Encoded& e)
{
	bool ok = !e.failed && e.size > 0;
	HANDLE f;
	if (ok && (ok = Create(path, &f)) != false) {
		DWORD written = 0;
		ok = WriteFile(f, e.data, e.size, &written, nullptr) && written == e.size;
		CloseHandle(f);
	}
	MemFree(e.data);
	e = Encoded();
	return ok;
}

void Delete(const char* base)
{
	char path[768];
	Path(path, base, ".png"); DeleteFileA(path);
	Path(path, base, ".jpg"); DeleteFileA(path);
	Path(path, base, ".mask.png"); DeleteFileA(path);
	Path(path, base, ".raw"); DeleteFileA(path);
}

}  // namespace LayerTile
