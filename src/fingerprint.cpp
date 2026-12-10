// Diagnostic: fingerprints of the DBPF entries of the .sc4 files. See fingerprint.h.
#include "fingerprint.h"

extern "C" {
	__declspec(dllimport) DWORD WINAPI GetFileSize(HANDLE, DWORD*);
	__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
	__declspec(dllimport) DWORD WINAPI GetFileAttributesA(const char*);
	__declspec(dllimport) BOOL WINAPI CreateDirectoryA(const char*, void*);
}

namespace Fingerprint {
namespace {

struct Entry { uint32_t type, group, instance, size, hash; };

const int32_t kMaxEntries = 20000;

void PathOf(char* out, const char* mapFolder, int32_t x, int32_t z)
{
	wsprintfA(out, "%sfingerprints\\%d_%d.txt", mapFolder, x, z);
}

uint8_t* ReadAll(const char* path, uint32_t* size)
{
	*size = 0;
	HANDLE f = CreateFileA(path, 0x80000000 /* GENERIC_READ */, 3 /* share read + write */, nullptr, 3 /* OPEN_EXISTING */, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return nullptr; }
	const DWORD n = GetFileSize(f, nullptr);
	uint8_t* data = (n > 0 && n < 512u * 1024 * 1024) ? static_cast<uint8_t*>(MemAlloc(n + 1)) : nullptr;
	DWORD read = 0;
	if (data && (!ReadFile(f, data, n, &read, nullptr) || read != n)) { MemFree(data); data = nullptr; }
	CloseHandle(f);
	if (data) { data[n] = 0; *size = n; }
	return data;
}

uint32_t U32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }

// DBPF 1.x, index 7.0 (20-byte entries) or 7.1 (24 bytes). Returns the number of entries, -1 if not a DBPF file.
int32_t ReadEntries(const uint8_t* d, uint32_t size, Entry* out, int32_t cap)
{
	if (size < 96 || d[0] != 'D' || d[1] != 'B' || d[2] != 'P' || d[3] != 'F') { return -1; }
	const uint32_t count = U32(d + 0x24), offset = U32(d + 0x28), indexSize = U32(d + 0x2C);
	if (count == 0) { return 0; }
	const uint32_t entrySize = indexSize / count;
	if ((entrySize != 20 && entrySize != 24) || offset > size || indexSize > size - offset) { return -1; }
	int32_t n = 0;
	for (uint32_t i = 0; i < count && n < cap; ++i) {
		const uint8_t* e = d + offset + i * entrySize;
		Entry& x = out[n];
		x.type = U32(e); x.group = U32(e + 4); x.instance = U32(e + 8);
		const uint32_t at = U32(e + entrySize - 8), len = U32(e + entrySize - 4);
		x.size = len;
		uint32_t h = 2166136261u;
		if (at <= size && len <= size - at) { for (uint32_t k = 0; k < len; ++k) { h = (h ^ d[at + k]) * 16777619u; } }
		else { h = 0; }
		x.hash = h;
		++n;
	}
	return n;
}

bool Less(const Entry& a, const Entry& b)
{
	if (a.type != b.type) { return a.type < b.type; }
	if (a.group != b.group) { return a.group < b.group; }
	return a.instance < b.instance;
}

void Sort(Entry* e, int32_t n)
{
	for (int32_t gap = n / 2; gap > 0; gap /= 2) {
		for (int32_t i = gap; i < n; ++i) {
			const Entry t = e[i];
			int32_t j = i;
			for (; j >= gap && Less(t, e[j - gap]); j -= gap) { e[j] = e[j - gap]; }
			e[j] = t;
		}
	}
}

uint32_t Hex(const char*& p)
{
	while (*p == ' ') { ++p; }
	uint32_t v = 0;
	for (;; ++p) {
		const char c = *p;
		if (c >= '0' && c <= '9') { v = v * 16 + (c - '0'); }
		else if (c >= 'A' && c <= 'F') { v = v * 16 + (c - 'A' + 10); }
		else if (c >= 'a' && c <= 'f') { v = v * 16 + (c - 'a' + 10); }
		else { break; }
	}
	return v;
}

int32_t LoadSaved(const char* path, Entry* out, int32_t cap)
{
	uint32_t size = 0;
	char* text = reinterpret_cast<char*>(ReadAll(path, &size));
	if (!text) { return -1; }
	int32_t n = 0;
	for (const char* p = text; *p && n < cap;) {
		Entry& e = out[n];
		e.type = Hex(p); e.group = Hex(p); e.instance = Hex(p); e.size = Hex(p); e.hash = Hex(p);
		while (*p && *p != '\n') { ++p; }
		if (*p) { ++p; }
		++n;
	}
	MemFree(text);
	return n;
}

void SaveFile(const char* path, const Entry* e, int32_t n)
{
	HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return; }
	char line[64];
	for (int32_t i = 0; i < n; ++i) {
		const int len = wsprintfA(line, "%08X %08X %08X %08X %08X\r\n", e[i].type, e[i].group, e[i].instance, e[i].size, e[i].hash);
		DWORD w = 0;
		WriteFile(f, line, static_cast<DWORD>(len), &w, nullptr);
	}
	CloseHandle(f);
}

// Per entry type: how many entries changed, appeared or disappeared.
struct TypeCount { uint32_t type; int32_t changed, added, removed; uint32_t bytes; };

void Count(TypeCount* t, int32_t* nt, int32_t cap, uint32_t type, int what, uint32_t bytes)
{
	int32_t i = 0;
	while (i < *nt && t[i].type != type) { ++i; }
	if (i == *nt) {
		if (*nt >= cap) { return; }
		t[i].type = type; t[i].changed = t[i].added = t[i].removed = 0; t[i].bytes = 0;
		++*nt;
	}
	if (what == 0) { ++t[i].changed; } else if (what == 1) { ++t[i].added; } else { ++t[i].removed; }
	t[i].bytes += bytes;
}

}  // namespace

bool Has(const char* mapFolder, int32_t x, int32_t z)
{
	char path[800];
	PathOf(path, mapFolder, x, z);
	return GetFileAttributesA(path) != 0xFFFFFFFF;
}

static const uint32_t kDirectoryType = 0xE86B1EEF;

// Reads and fingerprints a .sc4 file (sorted entries, MemAlloc), or nullptr.
static Entry* ComputeEntries(const char* sc4Path, int32_t* count)
{
	*count = 0;
	uint32_t size = 0;
	uint8_t* data = ReadAll(sc4Path, &size);
	if (!data) { return nullptr; }
	Entry* e = static_cast<Entry*>(MemAlloc(sizeof(Entry) * kMaxEntries));
	const int32_t n = e ? ReadEntries(data, size, e, kMaxEntries) : -1;
	MemFree(data);
	if (n < 0) { MemFree(e); return nullptr; }
	Sort(e, n);
	*count = n;
	return e;
}

int32_t Compare(const char* mapFolder, int32_t x, int32_t z, const char* cityName, const char* sc4Path)
{
	char path[800];
	PathOf(path, mapFolder, x, z);
	int32_t n = 0;
	Entry* now = ComputeEntries(sc4Path, &n);
	if (!now) { Log("  fingerprint (%d, %d) \"%s\": unreadable file or not a DBPF archive.", x, z, cityName); return -1; }
	Entry* before = static_cast<Entry*>(MemAlloc(sizeof(Entry) * kMaxEntries));
	const int32_t m = before ? LoadSaved(path, before, kMaxEntries) : -1;
	int32_t result = -1;
	if (m < 0) {
		result = -2;  // no fingerprint yet: counted by the caller (0.9.28: one line per map instead of one per city)
	}
	else {
		Sort(before, m);
		TypeCount types[48];
		int32_t nt = 0, changed = 0, added = 0, removed = 0, content = 0;
		int32_t i = 0, j = 0;
		while (i < n || j < m) {
			uint32_t type = 0;
			if (j >= m || (i < n && Less(now[i], before[j]))) { type = now[i].type; Count(types, &nt, 48, type, 1, now[i].size); ++added; ++i; }
			else if (i >= n || Less(before[j], now[i])) { type = before[j].type; Count(types, &nt, 48, type, 2, before[j].size); ++removed; ++j; }
			else {
				const bool diff = now[i].hash != before[j].hash || now[i].size != before[j].size;
				if (diff) { type = now[i].type; Count(types, &nt, 48, type, 0, now[i].size); ++changed; }
				++i; ++j;
				if (!diff) { continue; }
			}
			if (type != kDirectoryType) { ++content; }
		}
		result = content > 0 ? 1 : 0;
		if (content > 0) {	// 0.9.28: the unchanged ones are not listed (only rewritten by the game: counted by the caller)
			Log("  fingerprint (%d, %d) \"%s\": %d changed, %d added, %d removed of %d entries -> changed:", x, z, cityName, changed, added, removed, n);
			for (int32_t k = 0; k < nt && k < 12; ++k) {
				Log("      type 0x%08X: %d changed, %d added, %d removed, %u bytes", types[k].type, types[k].changed,
					types[k].added, types[k].removed, types[k].bytes);
			}
			if (nt > 12) { Log("      (and %d other type(s))", nt - 12); }
		}
	}
	MemFree(now);
	MemFree(before);
	return result;
}

bool Save(const char* mapFolder, int32_t x, int32_t z, const char* sc4Path)
{
	char dir[800], path[800];
	wsprintfA(dir, "%sfingerprints", mapFolder);
	CreateDirectoryA(dir, nullptr);
	PathOf(path, mapFolder, x, z);
	int32_t n = 0;
	Entry* now = ComputeEntries(sc4Path, &n);
	if (!now) { return false; }
	SaveFile(path, now, n);
	MemFree(now);
	return true;
}

}  // namespace Fingerprint
