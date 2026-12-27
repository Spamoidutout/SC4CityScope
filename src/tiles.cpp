#include "tiles.h"
#include "layertile.h"

extern "C" {
	__declspec(dllimport) BOOL WINAPI CreateDirectoryA(const char* lpPathName, void* lpSecurityAttributes);
	__declspec(dllimport) DWORD WINAPI GetTickCount(void);
	__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE hFile, void* lpBuffer, DWORD nNumberOfBytesToRead, DWORD* lpNumberOfBytesRead, void* lpOverlapped);
	__declspec(dllimport) DWORD WINAPI GetFileSize(HANDLE hFile, DWORD* lpFileSizeHigh);
	__declspec(dllimport) BOOL WINAPI DeleteFileA(const char* lpFileName);
	__declspec(dllimport) BOOL WINAPI MoveFileExA(const char* lpExistingFileName, const char* lpNewFileName, DWORD dwFlags);
	__declspec(dllimport) BOOL WINAPI RemoveDirectoryA(const char* lpPathName);
	__declspec(dllimport) BOOL WINAPI CopyFileA(const char* lpExistingFileName, const char* lpNewFileName, BOOL bFailIfExists);
	__declspec(dllimport) DWORD WINAPI GetFileAttributesA(const char* lpFileName);
	__declspec(dllimport) HANDLE WINAPI CreateThread(void*, size_t, DWORD(WINAPI*)(void*), void*, DWORD, DWORD*);
	__declspec(dllimport) DWORD WINAPI WaitForMultipleObjects(DWORD, const HANDLE*, BOOL, DWORD);
	__declspec(dllimport) BOOL WINAPI SetThreadPriority(HANDLE, int);
	__declspec(dllimport) BOOL WINAPI GetProcessAffinityMask(HANDLE, uintptr_t*, uintptr_t*);
	__declspec(dllimport) BOOL WINAPI SetProcessAffinityMask(HANDLE, uintptr_t);
	__declspec(dllimport) HANDLE WINAPI GetCurrentThread(void);
	__declspec(dllimport) LONG WINAPI InterlockedIncrement(volatile LONG*);
	__declspec(dllimport) LONG WINAPI InterlockedExchange(volatile LONG*, LONG);
	__declspec(dllimport) LONG WINAPI InterlockedDecrement(volatile LONG*);
	__declspec(dllimport) HANDLE WINAPI CreateEventA(void*, BOOL, BOOL, const char*);
	__declspec(dllimport) BOOL WINAPI SetEvent(HANDLE);
	__declspec(dllimport) DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
	__declspec(dllimport) void WINAPI Sleep(DWORD);
	__declspec(dllimport) uintptr_t WINAPI SetThreadAffinityMask(HANDLE, uintptr_t);
	struct SYSTEM_INFO_ { uint32_t a; DWORD pageSize; void* minAddr; void* maxAddr; uintptr_t mask; DWORD dwNumberOfProcessors; DWORD type, gran; uint16_t level, rev; };
	__declspec(dllimport) void WINAPI GetSystemInfo(SYSTEM_INFO_*);
	struct WIN32_FIND_DATAA_ { DWORD dwFileAttributes; DWORD ftCreationTime[2], ftLastAccessTime[2], ftLastWriteTime[2];
		DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1; char cFileName[260]; char cAlternateFileName[14]; };
	__declspec(dllimport) HANDLE WINAPI FindFirstFileA(const char*, WIN32_FIND_DATAA_*);
	__declspec(dllimport) BOOL WINAPI FindNextFileA(HANDLE, WIN32_FIND_DATAA_*);
	__declspec(dllimport) BOOL WINAPI FindClose(HANDLE);
	// 0.9.28: the game's threads kept on its cores while some are lent to ours
	struct THREADENTRY32_ { DWORD dwSize, cntUsage, th32ThreadID, th32OwnerProcessID; LONG tpBasePri, tpDeltaPri; DWORD dwFlags; };
	__declspec(dllimport) HANDLE WINAPI CreateToolhelp32Snapshot(DWORD, DWORD);
	__declspec(dllimport) BOOL WINAPI Thread32First(HANDLE, THREADENTRY32_*);
	__declspec(dllimport) BOOL WINAPI Thread32Next(HANDLE, THREADENTRY32_*);
	__declspec(dllimport) HANDLE WINAPI OpenThread(DWORD, BOOL, DWORD);
	__declspec(dllimport) DWORD WINAPI GetCurrentProcessId(void);
	__declspec(dllimport) DWORD WINAPI GetCurrentThreadId(void);
	__declspec(dllimport) DWORD WINAPI ResumeThread(HANDLE);
	// 0.9.28 (test10): who the threads put back are (start address, module), read without changing them
	__declspec(dllimport) HMODULE WINAPI GetModuleHandleA(const char*);
	__declspec(dllimport) void* WINAPI GetProcAddress(HMODULE, const char*);
	__declspec(dllimport) BOOL WINAPI GetModuleHandleExA(DWORD, const char*, HMODULE*);

	int CS_WritePngToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, const void* rgba, int stride);
	int CS_WriteJpgToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, const void* rgb, int quality);
	void CS_SetPngCompressionLevel(int level);
}

#define GENERIC_READ_ 0x80000000
#define OPEN_EXISTING_ 3
#define MOVEFILE_REPLACE_EXISTING_ 1
#define FALSE_ 0

namespace Tiles {
namespace {

const int32_t kBytes = kSize * kSize * 4;
const int32_t kCacheSlotsMax = 128;  // 0.9.28: 128 (was 64: less than a row of photo pieces of a large city at zoom 4)
int32_t kCacheSlots = kCacheSlotsMax;  // lowered only by tests

// ---- set of tile coordinates (open addressing) + ordered list ------------
struct TileSet
{
	// no default member initializers: used as zero-initialized globals (no C runtime constructors)
	int32_t* list;    // x, y pairs in insertion order
	int32_t count, listCap;
	int64_t* table;   // keys, 0 = empty
	int32_t* index;   // position in `list` of each key
	int32_t tableCap;

	// never 0 (0 marks an empty slot): coordinates are offset to positive values
	static int64_t Key(int32_t x, int32_t y)
	{
		return static_cast<int64_t>((static_cast<uint64_t>(static_cast<uint32_t>(x + 0x40000000)) << 32) | static_cast<uint32_t>(y + 0x40000000));
	}
	static uint32_t Hash(int64_t k) { uint64_t h = static_cast<uint64_t>(k) * 0x9E3779B97F4A7C15ull; return static_cast<uint32_t>(h >> 32); }

	void Free() { MemFree(list); MemFree(table); MemFree(index); list = nullptr; table = nullptr; index = nullptr; count = listCap = tableCap = 0; }
	int32_t Find(int32_t x, int32_t y) const
	{
		if (!tableCap) { return -1; }
		const int64_t k = Key(x, y);
		for (uint32_t i = Hash(k) & (tableCap - 1);; i = (i + 1) & (tableCap - 1)) {
			if (table[i] == 0) { return -1; }
			if (table[i] == k) { return index[i]; }
		}
	}
	bool Contains(int32_t x, int32_t y) const { return Find(x, y) >= 0; }
	bool Grow()
	{
		const int32_t newCap = tableCap ? tableCap * 2 : 1024;
		int64_t* t = static_cast<int64_t*>(MemAlloc(sizeof(int64_t) * newCap));
		int32_t* v = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * newCap));
		if (!t || !v) { MemFree(t); MemFree(v); return false; }
		for (int32_t j = 0; j < tableCap; ++j) {
			if (!table[j]) { continue; }
			uint32_t i = Hash(table[j]) & (newCap - 1);
			while (t[i]) { i = (i + 1) & (newCap - 1); }
			t[i] = table[j];
			v[i] = index[j];
		}
		MemFree(table);
		MemFree(index);
		table = t;
		index = v;
		tableCap = newCap;
		return true;
	}
	void Add(int32_t x, int32_t y)
	{
		if (Contains(x, y)) { return; }
		if ((count + 1) * 2 > tableCap && !Grow()) { return; }
		if (count >= listCap) {
			const int32_t newCap = listCap ? listCap * 2 : 1024;
			int32_t* l = static_cast<int32_t*>(MemRealloc(list, sizeof(int32_t) * 2 * newCap));
			if (!l) { return; }
			list = l;
			listCap = newCap;
		}
		const int64_t k = Key(x, y);
		uint32_t i = Hash(k) & (tableCap - 1);
		while (table[i]) { i = (i + 1) & (tableCap - 1); }
		table[i] = k;
		index[i] = count;
		list[count * 2] = x;
		list[count * 2 + 1] = y;
		++count;
	}
};

bool gJpeg = true;
int32_t gQuality = 90;
uint32_t gBackground = 0x11161B;

void WriteToFile(void* ctx, void* data, int size)
{
	DWORD written = 0;
	WriteFile(static_cast<HANDLE>(ctx), data, static_cast<DWORD>(size), &written, nullptr);
}

bool SavePng(const char* path, const uint8_t* rgba)
{
	HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return false; }
	const int ok = CS_WritePngToFunc(WriteToFile, f, kSize, kSize, rgba, kSize * 4);
	CloseHandle(f);
	return ok != 0;
}

bool SaveJpg(const char* path, const uint8_t* rgba)
{
	uint8_t* rgb = static_cast<uint8_t*>(MemAlloc(kSize * kSize * 3));
	if (!rgb) { return false; }
	const uint32_t br = (gBackground >> 16) & 0xFF, bg = (gBackground >> 8) & 0xFF, bb = gBackground & 0xFF;
	for (int32_t i = 0; i < kSize * kSize; ++i) {
		const uint32_t a = rgba[i * 4 + 3];
		rgb[i * 3 + 0] = static_cast<uint8_t>((rgba[i * 4 + 0] * a + br * (255 - a) + 127) / 255);
		rgb[i * 3 + 1] = static_cast<uint8_t>((rgba[i * 4 + 1] * a + bg * (255 - a) + 127) / 255);
		rgb[i * 3 + 2] = static_cast<uint8_t>((rgba[i * 4 + 2] * a + bb * (255 - a) + 127) / 255);
	}
	LayerTile::Encoded e = {};  // 0.9.28: gathered in memory (the encoder hands the JPEG over one byte at a time)
	bool ok = CS_WriteJpgToFunc(LayerTile::EncodedPut, &e, kSize, kSize, rgb, gQuality) != 0;
	ok = LayerTile::EncodedSave(path, e) && ok;
	MemFree(rgb);
	return ok;
}

// ---- state -------------------------------------------------------------------
struct Slot
{
	int32_t x, y;
	bool used, dirty;
	uint32_t stamp;
	uint8_t* rgba;
};

char gFolder[600];
char gLayerRoot[600];             // 0.9.25: folder whose layers\ are read (the map's own, or the region's for a city map)
TileSet gDirty;                  // level-0 tiles to recomposite
TileSet gCityTiles;              // tiles of the layer being written
TileSet gLevels[kMaxLevels];     // tiles present in map\<level>\ (assembly)
TileSet gLevelDirty[kMaxLevels]; // tiles to rebuild at each level (assembly)
int32_t gLevelCount = 0;
Slot gCache[kCacheSlotsMax];
uint32_t gStamp = 0;
bool gOpen = false, gCityActive = false;
int32_t gCityX = 0, gCityZ = 0;
int32_t* gOrder = nullptr;       // x, z, rank triples sorted by rank
int32_t gOrderCount = 0;
int32_t FloorDiv(int32_t a, int32_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int32_t FloorToInt(float v) { const int32_t i = static_cast<int32_t>(v); return (static_cast<float>(i) > v) ? i - 1 : i; }
int32_t RoundToInt(float v) { return FloorToInt(v + 0.5f); }


void PathIn(char* out, size_t cap, const char* leaf) { StrCopy(out, cap, gFolder); StrAppend(out, cap, leaf); }
void LayerIn(char* out, size_t cap, const char* leaf) { StrCopy(out, cap, gLayerRoot); StrAppend(out, cap, leaf); }
void LayerDir(char* out, size_t cap, int32_t cx, int32_t cz) { char l[48]; wsprintfA(l, "layers\\%d_%d\\", cx, cz); LayerIn(out, cap, l); }
// 0.9.28: without extension (layertile.h: .png, or .jpg + .mask.png)
void LayerBase(char* out, size_t cap, int32_t cx, int32_t cz, int32_t x, int32_t y) { char l[80]; wsprintfA(l, "layers\\%d_%d\\%d_%d", cx, cz, x, y); LayerIn(out, cap, l); }
void FinalDir(char* out, size_t cap, int32_t level) { char l[32]; wsprintfA(l, "tiles\\%d\\", level); PathIn(out, cap, l); }
void FinalPath(char* out, size_t cap, int32_t level, int32_t x, int32_t y)
{
	char l[64];
	wsprintfA(l, "tiles\\%d\\%d_%d.%s", level, x, y, gJpeg ? "jpg" : "png");
	PathIn(out, cap, l);
}

// Adds the tiles "<x>_<y>.png|jpg" of the layer folder `dir` (ends with '\') to `set`.
void ScanDir(const char* dir, TileSet& set)
{
	char pattern[760];
	StrCopy(pattern, sizeof(pattern), dir);
	StrAppend(pattern, sizeof(pattern), "*");
	WIN32_FIND_DATAA_ fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h == INVALID_HANDLE_VALUE) { return; }
	do {
		int32_t v[2];
		if (fd.nFileSizeLow > 0 && LayerTile::ParseName(fd.cFileName, &v[0], &v[1])) { set.Add(v[0], v[1]); }
	} while (FindNextFileA(h, &fd));
	FindClose(h);
}

bool WriteWholeFile(const char* path, const char* text)
{
	HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return false; }
	DWORD written = 0;
	WriteFile(f, text, static_cast<DWORD>(StrLen(text)), &written, nullptr);
	CloseHandle(f);
	return true;
}

char* ReadWholeFile(const char* path)
{
	HANDLE f = CreateFileA(path, GENERIC_READ_, FILE_SHARE_READ, nullptr, OPEN_EXISTING_, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return nullptr; }
	const DWORD size = GetFileSize(f, nullptr);
	char* text = (size < 64u * 1024 * 1024) ? static_cast<char*>(MemAlloc(size + 1)) : nullptr;
	DWORD read = 0;
	if (text && !(ReadFile(f, text, size, &read, nullptr) && read == size)) { MemFree(text); text = nullptr; }
	if (text) { text[size] = '\0'; }
	CloseHandle(f);
	return text;
}

// Reads signed integers from text, skipping anything else (a '-' counts as a sign only before a digit: the header
// of order.txt, "CityScope - drawing order...", used to give an extra 0 that shifted every city of the painter's order).
const char* NextInt(const char* p, int32_t* v)
{
	while (*p && !((*p >= '0' && *p <= '9') || (*p == '-' && p[1] >= '0' && p[1] <= '9'))) { ++p; }
	if (!*p) { return nullptr; }
	const bool neg = *p == '-';
	if (neg) { ++p; }
	int32_t n = 0;
	while (*p >= '0' && *p <= '9') { n = n * 10 + (*p++ - '0'); }
	*v = neg ? -n : n;
	return p;
}

void WriteDirtyFile()
{
	char path[700];
	PathIn(path, sizeof(path), "dirty.txt");
	DeleteFileA(path);  // 0.9.3: the map is rebuilt whole on request, nothing to resume
	if (gDirty.count >= 0) { return; }
	char* text = static_cast<char*>(MemAlloc(static_cast<size_t>(gDirty.count) * 24 + 16));
	if (!text) { return; }
	size_t len = 0;
	for (int32_t i = 0; i < gDirty.count; ++i) {
		len += static_cast<size_t>(wsprintfA(text + len, "%d %d\r\n", gDirty.list[i * 2], gDirty.list[i * 2 + 1]));
	}
	WriteWholeFile(path, text);
	MemFree(text);
}

void CompositeOver(uint8_t* d, uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{
	if (a == 0) { return; }
	if (a == 255 || d[3] == 0) {
		d[0] = static_cast<uint8_t>(r); d[1] = static_cast<uint8_t>(g); d[2] = static_cast<uint8_t>(b); d[3] = static_cast<uint8_t>(a);
		return;
	}
	const uint32_t da = d[3] * (255 - a) / 255;  // weight of what is below
	const uint32_t oa = a + da;
	d[0] = static_cast<uint8_t>((r * a + d[0] * da + oa / 2) / oa);
	d[1] = static_cast<uint8_t>((g * a + d[1] * da + oa / 2) / oa);
	d[2] = static_cast<uint8_t>((b * a + d[2] * da + oa / 2) / oa);
	d[3] = static_cast<uint8_t>(oa);
}

// ---- layer writer (0.9.8): the tiles of the layers are encoded and written by a background thread ----------------
// The tile buffer is handed over to the thread (it frees it). Readers of the layers wait first (WaitWrites).
// 0.9.28: TileFormat=jpg also for the photos (layertile.h). A tile set aside while the photo is taken (more tiles than
// memory slots) may be read again to paste the next shots over it: it is written uncompressed (.raw, a few ms; it was a
// PNG before, ~60 ms, the writer could not keep up), and finished as PNG or JPEG once the photo is complete.
enum WriteMode : int32_t { kWritePng = 0, kWriteJpg = 1, kWriteRaw = 2, kFinishPng = 3, kFinishJpg = 4 };
struct WriteJob { WriteJob* next; uint8_t* rgba; int32_t mode; char path[700]; };  // path: layer tile without extension
bool gPhotoJpeg = true;             // TileFormat, for the photos
int32_t gPhotoQuality = 90;
const LONG kWriteQueueMax = 96;     // tiles of 1 MB waiting at most, beyond those of the cache
// 0.9.28: limit on the tile buffers alive (cache + queue), checked only when a new one is allocated: handing the cache over
// to the writer at the end of a photo no longer waits (the buffers change hands, their number does not grow).
const LONG kLiveBuffersMax = kCacheSlotsMax + kWriteQueueMax;
volatile LONG gLiveBuffers = 0;
volatile LONG gWriteLock = 0;
WriteJob* gWriteHead = nullptr;     // jobs holding a tile in memory (set aside, or written from memory): served first
WriteJob* gWriteTail = nullptr;     // (zero-initialized globals: no C runtime constructors)
WriteJob* gFinishHead = nullptr;    // 0.9.28: tiles finished from their .raw (no memory held): served when the other queue is empty
WriteJob* gFinishTail = nullptr;
WriteJob* gWriteBusy = nullptr;     // job being written
volatile LONG gWriterStop = 0;      // 0.9.27: the game quits: the writing thread ends
volatile LONG gWritePending = 0;    // queued + being written
HANDLE gWriteEvent = nullptr;
HANDLE gWriteThread = nullptr;
bool gWriteThreadFailed = false;
uint32_t gWriteBlockedMs = 0;
uintptr_t gWriterCoreMask = 0;      // core lent to the writer during a traversal (0 = none)
int32_t gWriterFirstPutBack = 0;    // 0.9.28: game threads found on the lent core when it was lent (Windows gives it to all)
int32_t gAssemblyThreadsPutBack = 0;
uintptr_t gSavedProcessMask = 0;

void WriteLock() { while (InterlockedExchange(&gWriteLock, 1)) { Sleep(0); } }
void WriteUnlock() { InterlockedExchange(&gWriteLock, 0); }

void WriteTile(const char* base, const uint8_t* rgba, int32_t mode)
{
	bool ok = false;
	if (mode == kWritePng) { ok = LayerTile::SavePng(base, rgba); }
	else if (mode == kWriteJpg) { ok = LayerTile::SaveJpg(base, rgba, gPhotoQuality); }
	else if (mode == kWriteRaw) { ok = LayerTile::SaveRaw(base, rgba); }
	else {	// its .raw -> PNG or JPEG, then the .raw deleted (kept if anything fails: still readable)
		uint8_t* pixels = static_cast<uint8_t*>(MemAlloc(LayerTile::kBytes));
		ok = pixels && LayerTile::Load(base, pixels)
			&& (mode == kFinishJpg ? LayerTile::SaveJpg(base, pixels, gPhotoQuality) : LayerTile::SavePng(base, pixels));
		MemFree(pixels);
	}
	if (!ok) { Log("  tile NOT written: %s", base); }
}

DWORD WINAPI LayerWriter(void*)
{
	for (;;) {
		WriteLock();
		WriteJob* j = gWriteHead;
		if (j) { gWriteHead = j->next; if (!gWriteHead) { gWriteTail = nullptr; } }
		else if ((j = gFinishHead) != nullptr) { gFinishHead = j->next; if (!gFinishHead) { gFinishTail = nullptr; } }
		gWriteBusy = j;
		WriteUnlock();
		if (!j) {
			if (gWriterStop) { return 0; }
			WaitForSingleObject(gWriteEvent, 0xFFFFFFFF);
			continue;
		}
		WriteTile(j->path, j->rgba, j->mode);
		WriteLock();
		gWriteBusy = nullptr;
		WriteUnlock();
		if (j->rgba) { InterlockedDecrement(&gLiveBuffers); }
		MemFree(j->rgba);
		MemFree(j);
		InterlockedDecrement(&gWritePending);
	}
}

// ---- 0.9.28: lent cores for our threads only --------------------------------------------------------------------------
// Widening the process mask gives the wider mask to EVERY thread of the game (SetProcessAffinityMask), not only to ours: its
// own threads (background loader...) could then run in parallel with its main thread, which is what players avoid by
// limiting SC4 to one core (its threads are not safe in parallel; a player reported instability). While cores are lent,
// every thread that is not ours is put back on the game's cores, and again at each idle for the threads the game creates
// meanwhile. Our threads: the layer writer, the map assembly (coordinator and workers).
const int32_t kOurThreadsMax = 16;
volatile LONG gCoreLock = 0;
uintptr_t gGameCores = 0;          // the game's cores while some are lent (0 = none lent)
int32_t gLenders = 0;              // writer core, map assembly
DWORD gOurThreads[kOurThreadsMax];
int32_t gOurThreadCount = 0;
int32_t gThreadsPutBack = 0;       // game threads found on a lent core and put back (since the lending began)
DWORD gWriteThreadId = 0;

void CoreLock() { while (InterlockedExchange(&gCoreLock, 1)) { Sleep(0); } }
void CoreUnlock() { InterlockedExchange(&gCoreLock, 0); }
void OurThreadAdd(DWORD id)
{
	CoreLock();
	if (id && gOurThreadCount < kOurThreadsMax) { gOurThreads[gOurThreadCount++] = id; }
	CoreUnlock();
}
void OurThreadRemove(DWORD id)
{
	CoreLock();
	for (int32_t i = 0; i < gOurThreadCount; ++i) { if (gOurThreads[i] == id) { gOurThreads[i] = gOurThreads[--gOurThreadCount]; break; } }
	CoreUnlock();
}
// 0.9.28 (test10): which threads take a lent core again, and who they are (main thread, loader thread, module where they
// started). Filled and read on the main thread only (OnIdle, right after LoadCity, end of the traversal or of a map).
typedef LONG (WINAPI* NtQueryThreadFn)(HANDLE, int32_t, void*, DWORD, DWORD*);
typedef DWORD (WINAPI* GetThreadIdFn)(HANDLE);
struct ThreadBasic_ { LONG exitStatus; void* teb; void* process; void* thread; uintptr_t affinity; LONG priority, basePriority; };
NtQueryThreadFn gNtQueryThread = nullptr;
GetThreadIdFn gGetThreadId = nullptr;
volatile LONG gImportsLooked = 0;
void LookUpImports()  // ntdll's NtQueryInformationThread, kernel32's GetThreadId (Vista and later): optional
{
	if (InterlockedExchange(&gImportsLooked, 1)) { return; }
	if (HMODULE nt = GetModuleHandleA("ntdll.dll")) { gNtQueryThread = reinterpret_cast<NtQueryThreadFn>(GetProcAddress(nt, "NtQueryInformationThread")); }
	if (HMODULE k = GetModuleHandleA("kernel32.dll")) { gGetThreadId = reinterpret_cast<GetThreadIdFn>(GetProcAddress(k, "GetThreadId")); }
}
const int32_t kMovedMax = 64;        // threads followed one by one
const int32_t kMovedListedMax = 20;  // first-time lines in the log (Verbose)
// test11: a thread that started outside SimCity 4.exe (a graphics driver's) and puts itself back on the lent core only,
// with none of the game's cores, is left there after its first return (inGame, leftAlone).
struct MovedThread { DWORD id; int32_t count; uintptr_t start, firstBefore, lastBefore; bool inGame, leftAlone; char who[128]; };
MovedThread gMoved[kMovedMax];
int32_t gMovedCount = 0, gMovedUntracked = 0, gMovedListed = 0;
DWORD gMainThreadId = 0, gLoaderThreadId = 0;
bool gCoreVerbose = false;

void ResetMovedThreads() { gMovedCount = gMovedUntracked = gMovedListed = 0; }
uintptr_t StartOf(HANDLE h)  // the thread's start address, 0 if unknown
{
	void* start = nullptr;
	if (!gNtQueryThread || gNtQueryThread(h, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof(start), nullptr) != 0) { return 0; }
	return reinterpret_cast<uintptr_t>(start);
}
void DescribeThread(DWORD id, uintptr_t start, char* out, bool* inGame)  // out: 128 chars
{
	const char* role = id == gMainThreadId ? "the game's main thread, " : (id && id == gLoaderThreadId ? "the game's loader thread, " : "");
	*inGame = true;  // unknown: treated as the game's
	if (!start) { wsprintfA(out, "%sstart address unknown", role); return; }
	HMODULE mod = nullptr;
	char path[260];
	if (GetModuleHandleExA(0x2 /* UNCHANGED_REFCOUNT */ | 0x4 /* FROM_ADDRESS */, reinterpret_cast<const char*>(start), &mod) && mod
		&& GetModuleFileNameA(mod, path, sizeof(path))) {
		const char* name = path;
		for (const char* p = path; *p; ++p) { if (*p == '\\' || *p == '/') { name = p + 1; } }
		*inGame = mod == GetModuleHandleA(nullptr);
		wsprintfA(out, "%sstarted in %.48s at 0x%08X", role, name, static_cast<uint32_t>(start));
	}
	else {
		*inGame = false;
		wsprintfA(out, "%sstarted at 0x%08X, outside any module", role, static_cast<uint32_t>(start));
	}
}
MovedThread* FindMoved(HANDLE h, DWORD id)  // this thread's entry, a new one the first time (null: list full)
{
	const uintptr_t start = StartOf(h);
	for (int32_t i = 0; i < gMovedCount; ++i) {
		if (gMoved[i].id == id && gMoved[i].start == start) { return &gMoved[i]; }  // same id, other start: id reused
	}
	if (gMovedCount >= kMovedMax) { return nullptr; }
	MovedThread& m = gMoved[gMovedCount++];
	m.id = id;
	m.count = 0;
	m.start = start;
	m.firstBefore = m.lastBefore = 0;
	m.leftAlone = false;
	DescribeThread(id, start, m.who, &m.inGame);
	return &m;
}
void NoteMoved(MovedThread& m, uintptr_t before)
{
	if (++m.count == 1) { m.firstBefore = before; }
	m.lastBefore = before;
	if (!gCoreVerbose) { return; }
	if (m.count == 1 && gMovedListed < kMovedListedMax) {
		++gMovedListed;
		Log("  cores: thread %u (%s) had a lent core (cores 0x%X): put back on the game's cores.", m.id, m.who, static_cast<uint32_t>(before));
	}
	else if (m.count == 2) {
		Log("  cores: thread %u (%s) took a lent core again (cores 0x%X): put back again, its next returns counted at the end.",
			m.id, m.who, static_cast<uint32_t>(before));
	}
}

// Takes the lent cores away from every thread of the game that is not ours (record: each one followed, see NoteMoved);
// returns how many had one. A thread keeps the rest of its own choice (one restricted to some of the game's cores stays
// so): never widened. test11: a driver's thread that comes back on the lent core only is left there (see MovedThread).
int32_t PinGameThreads(bool record)
{
	CoreLock();
	const uintptr_t mask = gGameCores;
	DWORD ours[kOurThreadsMax];
	const int32_t nOurs = gOurThreadCount;
	for (int32_t i = 0; i < nOurs; ++i) { ours[i] = gOurThreads[i]; }
	CoreUnlock();
	if (!mask) { return 0; }
	LookUpImports();
	HANDLE snap = CreateToolhelp32Snapshot(4 /* TH32CS_SNAPTHREAD */, 0);
	if (snap == INVALID_HANDLE_VALUE) { return 0; }
	const DWORD pid = GetCurrentProcessId();
	int32_t moved = 0;
	THREADENTRY32_ te;
	te.dwSize = sizeof(te);
	for (BOOL ok = Thread32First(snap, &te); ok; te.dwSize = sizeof(te), ok = Thread32Next(snap, &te)) {
		if (te.th32OwnerProcessID != pid) { continue; }
		bool mine = false;
		for (int32_t i = 0; i < nOurs && !mine; ++i) { mine = ours[i] == te.th32ThreadID; }
		if (mine) { continue; }
		HANDLE h = OpenThread(0x0060 /* THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION */, FALSE_, te.th32ThreadID);
		if (!h) { continue; }
		ThreadBasic_ tb;
		const bool readable = gNtQueryThread && gNtQueryThread(h, 0 /* ThreadBasicInformation */, &tb, sizeof(tb), nullptr) == 0 && tb.affinity;
		const uintptr_t before = readable ? tb.affinity : SetThreadAffinityMask(h, mask);  // unreadable: set, its own choice put back below
		const uintptr_t keep = before & mask;
		if (before & ~mask) {
			MovedThread* m = record ? FindMoved(h, te.th32ThreadID) : nullptr;
			if (m && (m->leftAlone || (m->count > 0 && !m->inGame && !keep))) {	// test11: a driver's thread back on the lent core only
				if (!readable) { SetThreadAffinityMask(h, before); }
				if (!m->leftAlone) {
					m->leftAlone = true;
					m->lastBefore = before;
					if (gCoreVerbose) {
						Log("  cores: thread %u (%s) puts itself on the lent core only (cores 0x%X): not a game thread, left there from now on.",
							m->id, m->who, static_cast<uint32_t>(before));
					}
				}
			}
			else {
				if (readable || (keep && keep != mask)) { SetThreadAffinityMask(h, keep ? keep : mask); }
				++moved;
				if (m) { NoteMoved(*m, before); }
				else if (record) { ++gMovedUntracked; }
			}
		}
		else if (!readable && before && before != mask) { SetThreadAffinityMask(h, before); }  // no lent core: as it was
		CloseHandle(h);
	}
	CloseHandle(snap);
	if (moved) { CoreLock(); gThreadsPutBack += moved; CoreUnlock(); }
	return moved;
}
// Cores lent from now on; gameCores = those of the game (kept by the first lender).
void LendBegin(uintptr_t gameCores)
{
	CoreLock();
	if (gLenders++ == 0) { gGameCores = gameCores; gThreadsPutBack = 0; }
	CoreUnlock();
}
void LendEnd()
{
	CoreLock();
	if (gLenders > 0 && --gLenders == 0) { gGameCores = 0; }
	CoreUnlock();
}

bool StartWriter()
{
	if (gWriteThread) { return true; }
	if (gWriteThreadFailed) { return false; }
	if (!gWriteEvent) { gWriteEvent = CreateEventA(nullptr, FALSE_, FALSE_, nullptr); }
	if (gWriteEvent) { gWriteThread = CreateThread(nullptr, 256 * 1024, LayerWriter, nullptr, 0x4 /* CREATE_SUSPENDED */, &gWriteThreadId); }
	if (!gWriteThread) { gWriteThreadFailed = true; Log("  background layer writing impossible: writing directly"); return false; }
	OurThreadAdd(gWriteThreadId);  // 0.9.28: known as ours before it runs
	ResumeThread(gWriteThread);
	return true;
}

// Writes the layer tile `path` (no extension), later; takes ownership of rgba (nullptr for kFinish*). Returns false if
// written right away (rgba kept).
bool QueueWrite(const char* path, uint8_t* rgba, int32_t mode)
{
	WriteJob* j = StartWriter() ? static_cast<WriteJob*>(MemAlloc(sizeof(WriteJob))) : nullptr;
	if (!j) {
		WriteTile(path, rgba, mode);
		return false;
	}
	j->next = nullptr;
	j->rgba = rgba;
	j->mode = mode;
	StrCopy(j->path, sizeof(j->path), path);
	InterlockedIncrement(&gWritePending);
	WriteLock();
	// a finish job runs once every job holding memory is written: the .raw it reads was queued before it, in the other
	// queue (and a tile being finished is never also written from memory)
	WriteJob*& head = rgba ? gWriteHead : gFinishHead;
	WriteJob*& tail = rgba ? gWriteTail : gFinishTail;
	if (tail) { tail->next = j; } else { head = j; }
	tail = j;
	WriteUnlock();
	SetEvent(gWriteEvent);
	return true;
}

bool StartsWithNoCase(const char* s, const char* prefix)
{
	for (; *prefix; ++s, ++prefix) {
		char a = *s, b = *prefix;
		if (a >= 'A' && a <= 'Z') { a = static_cast<char>(a + 32); }
		if (b >= 'A' && b <= 'Z') { b = static_cast<char>(b + 32); }
		if (a != b) { return false; }
	}
	return true;
}

// A write under this folder is waiting or in progress.
bool PendingUnder(const char* dir)
{
	if (gWritePending == 0) { return false; }
	bool found = false;
	WriteLock();
	if (gWriteBusy && StartsWithNoCase(gWriteBusy->path, dir)) { found = true; }
	for (WriteJob* j = gWriteHead; j && !found; j = j->next) { found = StartsWithNoCase(j->path, dir); }
	for (WriteJob* j = gFinishHead; j && !found; j = j->next) { found = StartsWithNoCase(j->path, dir); }
	WriteUnlock();
	return found;
}

// 0.9.28: a write of this very tile (path without extension) is waiting or in progress.
bool PendingTile(const char* base)
{
	if (gWritePending == 0) { return false; }
	bool found = false;
	WriteLock();
	if (gWriteBusy && StrEqualsNoCase(gWriteBusy->path, base)) { found = true; }
	for (WriteJob* j = gWriteHead; j && !found; j = j->next) { found = StrEqualsNoCase(j->path, base); }
	for (WriteJob* j = gFinishHead; j && !found; j = j->next) { found = StrEqualsNoCase(j->path, base); }
	WriteUnlock();
	return found;
}

// ---- layer cache (current city) ----------------------------------------------
bool gCityJpeg = false;             // format of the photo being taken (TileFormat when it began)
int32_t gSetAside = 0;              // its tiles written to disk before it was complete (as PNG)

// complete = the photo is done (its format), else a tile set aside (.raw: it may be read again)
void WriteBack(Slot& s, bool complete)
{
	if (s.used && s.dirty) {
		char path[700];
		LayerBase(path, sizeof(path), gCityX, gCityZ, s.x, s.y);
		if (!complete) { ++gSetAside; }
		const int32_t mode = !complete ? kWriteRaw : (gCityJpeg ? kWriteJpg : kWritePng);
		if (QueueWrite(path, s.rgba, mode)) { s.rgba = nullptr; }  // the writer owns the buffer now
		s.dirty = false;
	}
}

void FlushCache()
{
	for (int32_t i = 0; i < kCacheSlotsMax; ++i) { WriteBack(gCache[i], true); gCache[i].used = false; }
}

void FreeCache()
{
	for (int32_t i = 0; i < kCacheSlotsMax; ++i) {
		if (gCache[i].rgba) { InterlockedDecrement(&gLiveBuffers); }
		MemFree(gCache[i].rgba);
		gCache[i] = Slot();
	}
}

uint8_t* GetTile(int32_t x, int32_t y)
{
	Slot* lru = nullptr;
	for (int32_t i = 0; i < kCacheSlots; ++i) {
		Slot& s = gCache[i];
		if (s.used && s.x == x && s.y == y) { s.stamp = ++gStamp; return s.rgba; }
		if (!lru || !s.used || (lru->used && s.stamp < lru->stamp)) { lru = &gCache[i]; }
	}
	WriteBack(*lru, false);  // may hand the buffer over to the writer
	if (!lru->rgba) {
		if (gLiveBuffers >= kLiveBuffersMax) {	// 0.9.28: memory for tiles at its limit: the photo waits for the writer
			const uint32_t t0 = GetTickCount();
			while (gLiveBuffers >= kLiveBuffersMax) { Sleep(1); }
			gWriteBlockedMs += GetTickCount() - t0;
		}
		lru->rgba = static_cast<uint8_t*>(MemAlloc(kBytes));
		if (!lru->rgba) { lru->used = false; return nullptr; }
		InterlockedIncrement(&gLiveBuffers);
	}
	lru->used = true;
	lru->x = x;
	lru->y = y;
	lru->stamp = ++gStamp;
	lru->dirty = false;
	if (gCityTiles.Contains(x, y)) {
		char path[700];
		LayerBase(path, sizeof(path), gCityX, gCityZ, x, y);
		// this tile was set aside earlier (more tiles than cache slots): it may still be queued (0.9.28: this tile only,
		// not the whole queue, which may hold the end of the previous photo)
		while (PendingTile(path)) { Sleep(1); }
		LayerTile::Load(path, lru->rgba);
	}
	else {
		memset(lru->rgba, 0, kBytes);
	}
	return lru->rgba;
}

void MarkDirty(int32_t x, int32_t y)
{
	for (int32_t i = 0; i < kCacheSlots; ++i) {
		if (gCache[i].used && gCache[i].x == x && gCache[i].y == y) { gCache[i].dirty = true; }
	}
	gCityTiles.Add(x, y);
}

// ---- assembly (background threads), on request: the whole map is rebuilt from the layers ----------------------
// Each layer is at its own resolution (layers\<cx>_<cz>\resolution.txt, else the map's): a layer at a lower resolution
// is enlarged while it is composited. The map is kept only in the viewer's format (tiles\<level>\), built depth-first:
// a tile of level k from its four children of level k-1, made just before, so that nothing else is stored.
bool LevelFitsOneBlock(const TileSet& s)
{
	if (s.count == 0) { return true; }
	int32_t x0 = s.list[0], x1 = s.list[0], y0 = s.list[1], y1 = s.list[1];
	for (int32_t i = 1; i < s.count; ++i) {
		const int32_t x = s.list[i * 2], y = s.list[i * 2 + 1];
		if (x < x0) { x0 = x; } if (x > x1) { x1 = x; }
		if (y < y0) { y0 = y; } if (y > y1) { y1 = y; }
	}
	return x1 - x0 <= 1 && y1 - y0 <= 1;
}

volatile LONG gNext = 0, gDone = 0, gTotal = 0, gFinished = 0;
volatile LONG gAbort = 0;        // 0.9.27: the game quits: the assembly stops
HANDLE gCoordinator = nullptr;
int32_t gWorkers = 2;
int32_t gAllowedCores = 0, gSystemCores = 0;
bool gUsedAllCores = false, gWantAllCores = true;
uint32_t gStageMs[kMaxLevels + 1];
int32_t gMapResolution = 50;
const int32_t kMaxStack = 48;    // cities on one tile, at most
const int32_t kTopMax = 32;      // tiles of the level shared out between the threads (kept in memory)

struct LayerInfo { int32_t cx, cz, resolution; TileSet tiles; };
LayerInfo* gLayers = nullptr;    // in painter's order (gOrder)
int32_t gLayerCount = 0;
TileSet gLevelSet[kMaxLevels];   // tiles to build at each level (from the level-0 footprints of the layers)
uint8_t* gWritten[kMaxLevels];   // per tile of gLevelSet: written (not empty)
int32_t* gStacks = nullptr;      // per level-0 tile: count, then layer indices by rank
int32_t gSplit = 0;              // level whose tiles are shared out between the threads
uint8_t* gTop[kTopMax];          // their pictures (nullptr = empty)

int32_t LayerResolution(int32_t cx, int32_t cz)
{
	char dir[700], path[760];
	LayerDir(dir, sizeof(dir), cx, cz);
	StrCopy(path, sizeof(path), dir);
	StrAppend(path, sizeof(path), "resolution.txt");
	int32_t r = 0;
	if (char* text = ReadWholeFile(path)) {
		NextInt(text, &r);
		MemFree(text);
	}
	return (r >= 10 && r <= 100) ? r : gMapResolution;
}

void SaveTile(int32_t level, int32_t x, int32_t y, const uint8_t* rgba)
{
	char path[700];
	FinalPath(path, sizeof(path), level, x, y);
	if (gJpeg) { SaveJpg(path, rgba); } else { SavePng(path, rgba); }
}

// Map tiles (level 0) covered by tile (tx, ty) of a layer at `resolution` (one pixel of margin for the enlargement).
void LayerTileFootprint(int32_t resolution, int32_t tx, int32_t ty, int32_t& x0, int32_t& y0, int32_t& x1, int32_t& y1)
{
	if (resolution == gMapResolution) { x0 = x1 = tx; y0 = y1 = ty; return; }
	const float k = static_cast<float>(gMapResolution) / static_cast<float>(resolution);
	const int32_t px0 = FloorToInt(static_cast<float>(tx * kSize) * k) - 2, px1 = FloorToInt(static_cast<float>((tx + 1) * kSize) * k) + 2;
	const int32_t py0 = FloorToInt(static_cast<float>(ty * kSize) * k) - 2, py1 = FloorToInt(static_cast<float>((ty + 1) * kSize) * k) + 2;
	x0 = FloorDiv(px0, kSize); x1 = FloorDiv(px1, kSize);
	y0 = FloorDiv(py0, kSize); y1 = FloorDiv(py1, kSize);
}

struct Scratch
{
	uint8_t* level[kMaxLevels];  // one picture per level below the split
	uint8_t* layer;
	uint8_t* cache[4];           // tiles of a lower-resolution layer
	int32_t cacheKey[4][3];      // layer, tx, ty ; layer -1 = free
	bool cacheEmpty[4];
	int32_t cacheNext;
};

const uint8_t* LowTile(Scratch& w, int32_t layer, int32_t tx, int32_t ty)
{
	for (int32_t i = 0; i < 4; ++i) {
		if (w.cacheKey[i][0] == layer && w.cacheKey[i][1] == tx && w.cacheKey[i][2] == ty) { return w.cacheEmpty[i] ? nullptr : w.cache[i]; }
	}
	const int32_t i = w.cacheNext;
	w.cacheNext = (w.cacheNext + 1) & 3;
	w.cacheKey[i][0] = layer; w.cacheKey[i][1] = tx; w.cacheKey[i][2] = ty;
	const LayerInfo& L = gLayers[layer];
	w.cacheEmpty[i] = true;
	if (L.tiles.Contains(tx, ty)) {
		char path[700];
		LayerBase(path, sizeof(path), L.cx, L.cz, tx, ty);
		w.cacheEmpty[i] = !LayerTile::Load(path, w.cache[i]);
	}
	return w.cacheEmpty[i] ? nullptr : w.cache[i];
}

// Layer at a lower resolution, enlarged (bilinear on premultiplied colours) over the map tile (x, y).
bool CompositeEnlarged(Scratch& w, int32_t layer, int32_t x, int32_t y, uint8_t* out)
{
	const float k = static_cast<float>(gMapResolution) / static_cast<float>(gLayers[layer].resolution);
	const float inv = 1.0f / k;
	int32_t colX[kSize];
	for (int32_t i = 0; i < kSize; ++i) { colX[i] = RoundToInt(((static_cast<float>(x * kSize + i) + 0.5f) * inv - 0.5f) * 256.0f); }
	bool any = false;
	auto pixel = [&](int32_t px, int32_t py) -> const uint8_t* {
		static const uint8_t kNone[4] = { 0, 0, 0, 0 };
		const uint8_t* t = LowTile(w, layer, FloorDiv(px, kSize), FloorDiv(py, kSize));
		if (!t) { return kNone; }
		return t + ((py - FloorDiv(py, kSize) * kSize) * kSize + (px - FloorDiv(px, kSize) * kSize)) * 4;
	};
	for (int32_t j = 0; j < kSize; ++j) {
		const int32_t fy = RoundToInt(((static_cast<float>(y * kSize + j) + 0.5f) * inv - 0.5f) * 256.0f);
		const int32_t iy = fy >> 8;
		const uint32_t wy = static_cast<uint32_t>(fy & 255), iy0 = 256 - wy;
		uint8_t* d = out + j * kSize * 4;
		for (int32_t i = 0; i < kSize; ++i, d += 4) {
			const int32_t ix = colX[i] >> 8;
			const uint32_t wx = static_cast<uint32_t>(colX[i] & 255), ix0 = 256 - wx;
			const uint8_t* c00 = pixel(ix, iy); const uint8_t* c10 = pixel(ix + 1, iy);
			const uint8_t* c01 = pixel(ix, iy + 1); const uint8_t* c11 = pixel(ix + 1, iy + 1);
			if ((c00[3] | c10[3] | c01[3] | c11[3]) == 0) { continue; }
			const uint32_t a = (((c00[3] * ix0 + c10[3] * wx) * iy0) + ((c01[3] * ix0 + c11[3] * wx) * wy)) >> 16;
			if (a == 0) { continue; }
			uint32_t rgb[3];
			for (int ch = 0; ch < 3; ++ch) {
				const uint32_t top = (c00[ch] * c00[3] * ix0 + c10[ch] * c10[3] * wx) >> 8;
				const uint32_t low = (c01[ch] * c01[3] * ix0 + c11[ch] * c11[3] * wx) >> 8;
				const uint32_t v = ((top * iy0 + low * wy) >> 8) / a;
				rgb[ch] = v > 255 ? 255 : v;
			}
			CompositeOver(d, rgb[0], rgb[1], rgb[2], a);
			any = true;
		}
	}
	return any;
}

// Level-0 tile: every layer covering it, back to front.
bool ComposeTile(Scratch& w, int32_t x, int32_t y, uint8_t* out)
{
	memset(out, 0, kBytes);
	const int32_t i = gLevelSet[0].Find(x, y);
	if (i < 0) { return false; }
	const int32_t* stack = gStacks + i * (kMaxStack + 1);
	bool any = false;
	for (int32_t k = 0; k < stack[0]; ++k) {
		const int32_t c = stack[1 + k];
		const LayerInfo& L = gLayers[c];
		if (L.resolution != gMapResolution) { any |= CompositeEnlarged(w, c, x, y, out); continue; }
		if (!L.tiles.Contains(x, y)) { continue; }
		char path[700];
		LayerBase(path, sizeof(path), L.cx, L.cz, x, y);
		if (!LayerTile::Load(path, w.layer)) { continue; }
		for (int32_t p = 0; p < kSize * kSize; ++p) {
			const uint8_t* s = w.layer + p * 4;
			if (s[3]) { CompositeOver(out + p * 4, s[0], s[1], s[2], s[3]); any = true; }
		}
	}
	return any;
}

// Quarter (cx, cy) of `parent` from `child` (alpha-weighted 2x2 average).
void Downsample(const uint8_t* child, int32_t cx, int32_t cy, uint8_t* parent)
{
	const int32_t ox = cx * kSize / 2, oy = cy * kSize / 2;
	for (int32_t j = 0; j < kSize / 2; ++j) {
		for (int32_t i = 0; i < kSize / 2; ++i) {
			uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
			for (int32_t dy = 0; dy < 2; ++dy) {
				const uint8_t* p = child + ((j * 2 + dy) * kSize + i * 2) * 4;
				for (int32_t dx = 0; dx < 2; ++dx, p += 4) {
					const uint32_t a = p[3];
					sa += a; sr += p[0] * a; sg += p[1] * a; sb += p[2] * a;
				}
			}
			uint8_t* d = parent + ((oy + j) * kSize + ox + i) * 4;
			if (sa) {
				d[0] = static_cast<uint8_t>((sr + sa / 2) / sa);
				d[1] = static_cast<uint8_t>((sg + sa / 2) / sa);
				d[2] = static_cast<uint8_t>((sb + sa / 2) / sa);
				d[3] = static_cast<uint8_t>((sa + 2) / 4);
			}
		}
	}
}

void MarkWritten(int32_t level, int32_t x, int32_t y)
{
	const int32_t i = gLevelSet[level].Find(x, y);
	if (i >= 0 && gWritten[level]) { gWritten[level][i] = 1; }
}

// Tile (x, y) of `level` into `out`, its subtree first (depth-first); written to tiles\ when not empty.
bool BuildTile(Scratch& w, int32_t level, int32_t x, int32_t y, uint8_t* out)
{
	bool any = false;
	if (level == 0) { any = ComposeTile(w, x, y, out); }
	else {
		memset(out, 0, kBytes);
		for (int32_t cy = 0; cy < 2; ++cy) {
			for (int32_t cx = 0; cx < 2; ++cx) {
				const int32_t chx = x * 2 + cx, chy = y * 2 + cy;
				if (!gLevelSet[level - 1].Contains(chx, chy)) { continue; }
				if (BuildTile(w, level - 1, chx, chy, w.level[level - 1])) { Downsample(w.level[level - 1], cx, cy, out); any = true; }
			}
		}
	}
	if (any) { SaveTile(level, x, y, out); MarkWritten(level, x, y); }
	InterlockedIncrement(&gDone);
	return any;
}

DWORD WINAPI Worker(void*)
{
	Scratch w;
	memset(&w, 0, sizeof(w));
	bool ok = true;
	for (int32_t l = 0; l < gSplit && ok; ++l) { ok = (w.level[l] = static_cast<uint8_t*>(MemAlloc(kBytes))) != nullptr; }
	ok = ok && (w.layer = static_cast<uint8_t*>(MemAlloc(kBytes))) != nullptr;
	for (int32_t i = 0; i < 4 && ok; ++i) { ok = (w.cache[i] = static_cast<uint8_t*>(MemAlloc(kBytes))) != nullptr; w.cacheKey[i][0] = -1; }
	uint8_t* out = ok ? static_cast<uint8_t*>(MemAlloc(kBytes)) : nullptr;
	if (out) {
		const TileSet& set = gLevelSet[gSplit];
		for (;;) {
			if (gAbort) { break; }
			const LONG i = InterlockedIncrement(&gNext) - 1;
			if (i >= set.count) { break; }
			if (BuildTile(w, gSplit, set.list[i * 2], set.list[i * 2 + 1], out)) {
				gTop[i] = static_cast<uint8_t*>(MemAlloc(kBytes));
				if (gTop[i]) { memcpy(gTop[i], out, kBytes); }
			}
		}
	}
	MemFree(out);
	for (int32_t l = 0; l < kMaxLevels; ++l) { MemFree(w.level[l]); }
	MemFree(w.layer);
	for (int32_t i = 0; i < 4; ++i) { MemFree(w.cache[i]); }
	return 0;
}

void WriteTilesScript()
{
	size_t cap = 1024;
	for (int32_t l = 0; l < gLevelCount; ++l) { cap += static_cast<size_t>(gLevels[l].count) * 16 + 16; }
	char* buf = static_cast<char*>(MemAlloc(cap));
	if (!buf) { return; }
	wsprintfA(buf, "// CityScope - map tiles (read by viewer.html)\r\nwindow.CITYSCOPE_TILES = {\r\n  \"tileSize\": %d,\r\n"
		"  \"format\": \"%s\",\r\n  \"background\": \"#%06x\",\r\n  \"levels\": [", kSize, gJpeg ? "jpg" : "png", gBackground);
	size_t len = StrLen(buf);
	for (int32_t l = 0; l < gLevelCount; ++l) {
		StrCopy(buf + len, cap - len, l ? ",\r\n    [" : "\r\n    [");
		len = StrLen(buf);
		for (int32_t i = 0; i < gLevels[l].count && len + 32 < cap; ++i) {
			char item[32];
			wsprintfA(item, i ? ",%d,%d" : "%d,%d", gLevels[l].list[i * 2], gLevels[l].list[i * 2 + 1]);
			StrCopy(buf + len, cap - len, item);
			len += StrLen(item);
		}
		StrCopy(buf + len, cap - len, "]");
		len = StrLen(buf);
	}
	StrCopy(buf + len, cap - len, "\r\n  ]\r\n};\r\n");
	char path[700];
	PathIn(path, sizeof(path), "tiles.js");
	WriteWholeFile(path, buf);
	MemFree(buf);
}

// Deletes every file of <folder>\<sub>\<level>\ (old map, or the lossless pyramid map\ of the versions before 0.9.3).
void ClearLevels(const char* sub)
{
	for (int32_t l = 0; l < kMaxLevels; ++l) {
		char dir[700], leaf[48], pattern[760];
		wsprintfA(leaf, "%s\\%d\\", sub, l);
		PathIn(dir, sizeof(dir), leaf);
		StrCopy(pattern, sizeof(pattern), dir);
		StrAppend(pattern, sizeof(pattern), "*");
		WIN32_FIND_DATAA_ fd;
		HANDLE h = FindFirstFileA(pattern, &fd);
		if (h == INVALID_HANDLE_VALUE) { continue; }
		do {
			if (fd.dwFileAttributes & 0x10) { continue; }
			char path[1000];
			StrCopy(path, sizeof(path), dir);
			StrAppend(path, sizeof(path), fd.cFileName);
			DeleteFileA(path);
		} while (FindNextFileA(h, &fd));
		FindClose(h);
		if (StrLen(sub) == 3) { RemoveDirectoryA(dir); }  // "map": the folders go too
	}
	if (StrLen(sub) == 3) { char dir[700]; PathIn(dir, sizeof(dir), "map\\"); RemoveDirectoryA(dir); }
}

DWORD WINAPI Coordinator(void*)
{
	// all the cores of the computer during the assembly, if allowed
	uintptr_t processMask = 0, systemMask = 0;
	GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask);
	gUsedAllCores = false;
	OurThreadAdd(GetCurrentThreadId());
	if (gWantAllCores && systemMask && processMask != systemMask) {
		LendBegin(processMask);  // 0.9.28: the game's own threads stay on its cores
		gUsedAllCores = SetProcessAffinityMask(GetCurrentProcess(), systemMask) != 0;
		if (gUsedAllCores) { gAssemblyThreadsPutBack = PinGameThreads(false); } else { LendEnd(); }
	}
	int32_t cores = 0;
	for (uintptr_t m = gUsedAllCores ? systemMask : processMask; m; m &= m - 1) { ++cores; }
	gWorkers = cores - 1;
	if (gWorkers < 1) { gWorkers = 1; }
	if (gWorkers > 6) { gWorkers = 6; }
	uint32_t t0 = GetTickCount();

	ClearLevels("map");    // lossless pyramid of the earlier versions: no longer used
	ClearLevels("tiles");  // the previous map: rebuilt whole
	// layers, in painter's order, and the level-0 tiles they cover
	for (int32_t l = 0; l < kMaxLevels; ++l) { gLevels[l].Free(); gLevelSet[l].Free(); MemFree(gWritten[l]); gWritten[l] = nullptr; }
	gLayers = static_cast<LayerInfo*>(MemAlloc(sizeof(LayerInfo) * (gOrderCount > 0 ? gOrderCount : 1)));
	gLayerCount = 0;
	for (int32_t c = 0; gLayers && c < gOrderCount; ++c) {
		LayerInfo& L = gLayers[gLayerCount];
		memset(&L, 0, sizeof(L));
		L.cx = gOrder[c * 3];
		L.cz = gOrder[c * 3 + 1];
		char dir[700];
		LayerDir(dir, sizeof(dir), L.cx, L.cz);
		ScanDir(dir, L.tiles);
		if (L.tiles.count == 0) { L.tiles.Free(); continue; }
		L.resolution = LayerResolution(L.cx, L.cz);
		++gLayerCount;
		for (int32_t t = 0; t < L.tiles.count; ++t) {
			int32_t x0, y0, x1, y1;
			LayerTileFootprint(L.resolution, L.tiles.list[t * 2], L.tiles.list[t * 2 + 1], x0, y0, x1, y1);
			for (int32_t y = y0; y <= y1; ++y) { for (int32_t x = x0; x <= x1; ++x) { gLevelSet[0].Add(x, y); } }
		}
	}
	gStacks = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * (kMaxStack + 1) * (gLevelSet[0].count > 0 ? gLevelSet[0].count : 1)));
	if (gStacks) { memset(gStacks, 0, sizeof(int32_t) * (kMaxStack + 1) * (gLevelSet[0].count > 0 ? gLevelSet[0].count : 1)); }
	for (int32_t c = 0; gStacks && c < gLayerCount; ++c) {
		const LayerInfo& L = gLayers[c];
		for (int32_t t = 0; t < L.tiles.count; ++t) {
			int32_t x0, y0, x1, y1;
			LayerTileFootprint(L.resolution, L.tiles.list[t * 2], L.tiles.list[t * 2 + 1], x0, y0, x1, y1);
			for (int32_t y = y0; y <= y1; ++y) {
				for (int32_t x = x0; x <= x1; ++x) {
					const int32_t i = gLevelSet[0].Find(x, y);
					if (i < 0) { continue; }
					int32_t* stack = gStacks + i * (kMaxStack + 1);
					if (stack[0] > 0 && stack[stack[0]] == c) { continue; }  // already there (several tiles of this layer)
					if (stack[0] < kMaxStack) { stack[1 + stack[0]++] = c; }
				}
			}
		}
	}
	// levels: parents until the whole map fits in a block of 2 x 2 tiles
	int32_t top = 0;
	while (!LevelFitsOneBlock(gLevelSet[top]) && top + 1 < kMaxLevels) {
		for (int32_t i = 0; i < gLevelSet[top].count; ++i) { gLevelSet[top + 1].Add(gLevelSet[top].list[i * 2] >> 1, gLevelSet[top].list[i * 2 + 1] >> 1); }
		++top;
	}
	gTotal = 0;
	for (int32_t l = 0; l <= top; ++l) {
		gTotal += gLevelSet[l].count;
		gWritten[l] = static_cast<uint8_t*>(MemAlloc(gLevelSet[l].count > 0 ? gLevelSet[l].count : 1));
		if (gWritten[l]) { memset(gWritten[l], 0, gLevelSet[l].count > 0 ? gLevelSet[l].count : 1); }
		char dir[700];
		FinalDir(dir, sizeof(dir), l);
		CreateDirectoryA(dir, nullptr);
	}
	gSplit = 0;
	while (gSplit < top && gLevelSet[gSplit].count > kTopMax) { ++gSplit; }
	gStageMs[0] = GetTickCount() - t0;  // preparation
	t0 = GetTickCount();
	// shared out: the subtrees of the tiles of the split level
	for (int32_t i = 0; i < kTopMax; ++i) { gTop[i] = nullptr; }
	if (gStacks && gLevelSet[gSplit].count <= kTopMax) {
		gNext = 0;
		HANDLE threads[8];
		DWORD ids[8];
		int32_t n = 0;
		for (int32_t i = 0; i < gWorkers && i < 8; ++i) {
			HANDLE h = CreateThread(nullptr, 256 * 1024, Worker, nullptr, 0x4 /* CREATE_SUSPENDED */, &ids[n]);
			if (h) { OurThreadAdd(ids[n]); ResumeThread(h); threads[n++] = h; }  // 0.9.28: known as ours before they run
		}
		if (n == 0) { Worker(nullptr); }
		else {
			WaitForMultipleObjects(static_cast<DWORD>(n), threads, 1, 0xFFFFFFFF);
			for (int32_t i = 0; i < n; ++i) { CloseHandle(threads[i]); OurThreadRemove(ids[i]); }
		}
	}
	gStageMs[1] = GetTickCount() - t0;
	t0 = GetTickCount();
	// above it: from the pictures kept in memory, one level after the other
	uint8_t** below = gTop;
	uint8_t* belowStore[kTopMax];
	for (int32_t level = gSplit + 1; level <= top; ++level) {
		uint8_t* made[kTopMax];
		const TileSet& set = gLevelSet[level];
		for (int32_t i = 0; i < set.count && i < kTopMax; ++i) {
			made[i] = nullptr;
			if (gAbort) { continue; }
			uint8_t* out = static_cast<uint8_t*>(MemAlloc(kBytes));
			if (!out) { continue; }
			memset(out, 0, kBytes);
			bool any = false;
			for (int32_t cy = 0; cy < 2; ++cy) {
				for (int32_t cx = 0; cx < 2; ++cx) {
					const int32_t j = gLevelSet[level - 1].Find(set.list[i * 2] * 2 + cx, set.list[i * 2 + 1] * 2 + cy);
					if (j < 0 || j >= kTopMax || !below[j]) { continue; }
					Downsample(below[j], cx, cy, out);
					any = true;
				}
			}
			if (any) { SaveTile(level, set.list[i * 2], set.list[i * 2 + 1], out); MarkWritten(level, set.list[i * 2], set.list[i * 2 + 1]); made[i] = out; }
			else { MemFree(out); }
			InterlockedIncrement(&gDone);
		}
		for (int32_t j = 0; j < gLevelSet[level - 1].count && j < kTopMax; ++j) { MemFree(below[j]); below[j] = nullptr; }
		for (int32_t i = 0; i < kTopMax; ++i) { belowStore[i] = i < set.count ? made[i] : nullptr; }
		below = belowStore;
	}
	for (int32_t j = 0; j < kTopMax; ++j) { MemFree(below[j]); below[j] = nullptr; }
	gStageMs[2] = GetTickCount() - t0;
	// tiles written, for the viewer
	for (int32_t l = 0; l <= top; ++l) {
		for (int32_t i = 0; i < gLevelSet[l].count; ++i) {
			if (gWritten[l] && gWritten[l][i]) { gLevels[l].Add(gLevelSet[l].list[i * 2], gLevelSet[l].list[i * 2 + 1]); }
		}
	}
	gLevelCount = top + 1;
	if (!gAbort) {	// 0.9.27: stopped: no tiles.js (the viewer waits), dirty.txt kept
		WriteTilesScript();
		gDirty.Free();
		WriteDirtyFile();  // deletes dirty.txt
	}
	for (int32_t c = 0; c < gLayerCount; ++c) { gLayers[c].tiles.Free(); }
	MemFree(gLayers);
	gLayers = nullptr;
	gLayerCount = 0;
	MemFree(gStacks);
	gStacks = nullptr;
	for (int32_t l = 0; l < kMaxLevels; ++l) { gLevelSet[l].Free(); MemFree(gWritten[l]); gWritten[l] = nullptr; }
	if (gUsedAllCores) {
		SetProcessAffinityMask(GetCurrentProcess(), processMask);
		CoreLock(); gAssemblyThreadsPutBack = gThreadsPutBack; CoreUnlock();
		LendEnd();
	}
	OurThreadRemove(GetCurrentThreadId());
	InterlockedExchange(&gFinished, 1);
	return 0;
}

}  // namespace

bool OpenMap(const char* folder, int32_t cacheSlots, const char* layerRoot)
{
	Close();
	kCacheSlots = (cacheSlots >= 2 && cacheSlots <= kCacheSlotsMax) ? cacheSlots : kCacheSlotsMax;
	StrCopy(gFolder, sizeof(gFolder), folder);
	StrCopy(gLayerRoot, sizeof(gLayerRoot), layerRoot ? layerRoot : folder);
	CreateDirectoryA(gFolder, nullptr);
	char dir[700];
	if (!layerRoot) { PathIn(dir, sizeof(dir), "layers\\"); CreateDirectoryA(dir, nullptr); }
	PathIn(dir, sizeof(dir), "tiles\\"); CreateDirectoryA(dir, nullptr);
	char path[700];
	PathIn(path, sizeof(path), "dirty.txt");
	DeleteFileA(path);
	PathIn(path, sizeof(path), "order.txt");
	if (char* text = ReadWholeFile(path)) {
		int32_t cap = 64;
		gOrder = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * 3 * cap));
		const char* p = text;
		int32_t v[3];
		while (gOrder && (p = NextInt(p, &v[0])) && (p = NextInt(p, &v[1])) && (p = NextInt(p, &v[2]))) {
			if (gOrderCount >= cap) { cap *= 2; gOrder = static_cast<int32_t*>(MemRealloc(gOrder, sizeof(int32_t) * 3 * cap)); if (!gOrder) { break; } }
			gOrder[gOrderCount * 3] = v[0]; gOrder[gOrderCount * 3 + 1] = v[1]; gOrder[gOrderCount * 3 + 2] = v[2];
			++gOrderCount;
		}
		MemFree(text);
	}
	CS_SetPngCompressionLevel(2);  // fast; these files are rewritten often
	gOpen = true;
	return true;
}

void SetPhotoFormat(bool jpeg, int32_t quality)
{
	gPhotoJpeg = jpeg;
	gPhotoQuality = quality < 10 ? 10 : (quality > 100 ? 100 : quality);
}

void SetCityOrder(const int32_t* xzRank, int32_t count)
{
	MemFree(gOrder);
	gOrder = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * 3 * (count > 0 ? count : 1)));
	gOrderCount = 0;
	if (!gOrder) { return; }
	// sorted by rank (insertion sort: a few hundred cities at most)
	for (int32_t i = 0; i < count; ++i) {
		int32_t j = gOrderCount++;
		while (j > 0 && gOrder[(j - 1) * 3 + 2] > xzRank[i * 3 + 2]) {
			gOrder[j * 3] = gOrder[(j - 1) * 3]; gOrder[j * 3 + 1] = gOrder[(j - 1) * 3 + 1]; gOrder[j * 3 + 2] = gOrder[(j - 1) * 3 + 2];
			--j;
		}
		gOrder[j * 3] = xzRank[i * 3]; gOrder[j * 3 + 1] = xzRank[i * 3 + 1]; gOrder[j * 3 + 2] = xzRank[i * 3 + 2];
	}
	char* text = static_cast<char*>(MemAlloc(static_cast<size_t>(gOrderCount) * 40 + 64));
	if (!text) { return; }
	size_t len = static_cast<size_t>(wsprintfA(text, "CityScope - drawing order of the cities (x z rank)\r\n"));
	for (int32_t i = 0; i < gOrderCount; ++i) {
		len += static_cast<size_t>(wsprintfA(text + len, "%d %d %d\r\n", gOrder[i * 3], gOrder[i * 3 + 1], gOrder[i * 3 + 2]));
	}
	char path[700];
	PathIn(path, sizeof(path), "order.txt");
	WriteWholeFile(path, text);
	MemFree(text);
}

void BeginCity(int32_t cityX, int32_t cityZ, int32_t resolution)
{
	if (!gOpen) { return; }
	gCityX = cityX;
	gCityZ = cityZ;
	gCityJpeg = gPhotoJpeg;
	gSetAside = 0;
	gCityTiles.Free();
	for (int32_t i = 0; i < kCacheSlotsMax; ++i) { gCache[i].used = false; gCache[i].dirty = false; }
	// the previous picture of this city goes away: its tiles must be recomposited
	char dir[700];
	LayerDir(dir, sizeof(dir), cityX, cityZ);
	if (PendingUnder(dir)) { WaitWrites(); }  // its previous picture is still being written: it goes away below
	TileSet old = {};
	ScanDir(dir, old);
	for (int32_t i = 0; i < old.count; ++i) {
		gDirty.Add(old.list[i * 2], old.list[i * 2 + 1]);
		char path[700];
		LayerBase(path, sizeof(path), cityX, cityZ, old.list[i * 2], old.list[i * 2 + 1]);
		LayerTile::Delete(path);
	}
	old.Free();
	WriteDirtyFile();
	CreateDirectoryA(dir, nullptr);
	{	// resolution of this layer (the map's, or lower for a city photographed smaller)
		char path[760], text[16];
		StrCopy(path, sizeof(path), dir);
		StrAppend(path, sizeof(path), "resolution.txt");
		wsprintfA(text, "%d\r\n", resolution);
		if (resolution > 0) { WriteWholeFile(path, text); } else { DeleteFileA(path); }
	}
	gCityActive = true;
}

void Composite(int32_t gx, int32_t gy, int32_t w, int32_t h, const uint32_t* argb)
{
	if (!gCityActive || !argb || w <= 0 || h <= 0) { return; }
	const int32_t tx0 = FloorDiv(gx, kSize), tx1 = FloorDiv(gx + w - 1, kSize);
	const int32_t ty0 = FloorDiv(gy, kSize), ty1 = FloorDiv(gy + h - 1, kSize);
	for (int32_t ty = ty0; ty <= ty1; ++ty) {
		for (int32_t tx = tx0; tx <= tx1; ++tx) {
			// part of the picture inside this tile
			const int32_t x0 = (tx * kSize > gx ? tx * kSize : gx), x1 = ((tx + 1) * kSize < gx + w ? (tx + 1) * kSize : gx + w);
			const int32_t y0 = (ty * kSize > gy ? ty * kSize : gy), y1 = ((ty + 1) * kSize < gy + h ? (ty + 1) * kSize : gy + h);
			bool any = false;
			for (int32_t y = y0; y < y1 && !any; ++y) {
				const uint32_t* s = argb + (y - gy) * w + (x0 - gx);
				for (int32_t x = x0; x < x1; ++x, ++s) { if (*s >> 24) { any = true; break; } }
			}
			if (!any) { continue; }
			uint8_t* tile = GetTile(tx, ty);
			if (!tile) { Log("  out of memory for a tile"); return; }
			for (int32_t y = y0; y < y1; ++y) {
				const uint32_t* s = argb + (y - gy) * w + (x0 - gx);
				uint8_t* d = tile + ((y - ty * kSize) * kSize + (x0 - tx * kSize)) * 4;
				for (int32_t x = x0; x < x1; ++x, ++s, d += 4) {
					const uint32_t c = *s;
					CompositeOver(d, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, c >> 24);
				}
			}
			MarkDirty(tx, ty);
		}
	}
}

int32_t EndCity()
{
	if (!gCityActive) { return 0; }
	if (gSetAside > 0) {
		// tiles set aside (.raw) while the photo was taken: those in memory are written from it, the others finished from
		// their .raw by the writer (queued without waiting: they hold no memory)
		for (int32_t i = 0; i < gCityTiles.count; ++i) {
			const int32_t x = gCityTiles.list[i * 2], y = gCityTiles.list[i * 2 + 1];
			bool inMemory = false;
			for (int32_t k = 0; k < kCacheSlots && !inMemory; ++k) {
				Slot& s = gCache[k];
				if (s.used && s.x == x && s.y == y && s.rgba) { s.dirty = true; inMemory = true; }
			}
			if (inMemory) { continue; }
			char path[700];
			LayerBase(path, sizeof(path), gCityX, gCityZ, x, y);
			QueueWrite(path, nullptr, gCityJpeg ? kFinishJpg : kFinishPng);
		}
	}
	FlushCache();
	for (int32_t i = 0; i < gCityTiles.count; ++i) { gDirty.Add(gCityTiles.list[i * 2], gCityTiles.list[i * 2 + 1]); }
	WriteDirtyFile();
	gCityActive = false;
	return gCityTiles.count;
}

int32_t MarkAllLayersDirty()
{
	if (!gOpen) { return 0; }
	char pattern[700];
	LayerIn(pattern, sizeof(pattern), "layers\\*");
	WIN32_FIND_DATAA_ fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h == INVALID_HANDLE_VALUE) { return 0; }
	const int32_t before = gDirty.count;
	do {
		if (!(fd.dwFileAttributes & 0x10) || fd.cFileName[0] == '.') { continue; }
		char dir[760], leaf[300];
		wsprintfA(leaf, "layers\\%s\\", fd.cFileName);
		LayerIn(dir, sizeof(dir), leaf);
		TileSet layer = {};
		ScanDir(dir, layer);
		for (int32_t i = 0; i < layer.count; ++i) { gDirty.Add(layer.list[i * 2], layer.list[i * 2 + 1]); }
		layer.Free();
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	WriteDirtyFile();
	return gDirty.count - before;
}

bool HasLayer(int32_t cityX, int32_t cityZ)
{
	char dir[700];
	LayerDir(dir, sizeof(dir), cityX, cityZ);
	const DWORD attr = GetFileAttributesA(dir);
	return attr != 0xFFFFFFFF && (attr & 0x10);
}

int32_t DirtyCount() { return gDirty.count; }

uint32_t WaitWrites()
{
	if (gWritePending == 0) { return 0; }
	const uint32_t t0 = GetTickCount();
	while (gWritePending > 0) { Sleep(1); }
	return GetTickCount() - t0;
}

int32_t PendingWrites() { return gWritePending; }

int32_t WriterCoreBegin()
{
	if (gWriterCoreMask) { return 1; }
	uintptr_t processMask = 0, systemMask = 0;
	if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) || !processMask) { return -1; }
	const uintptr_t spare = systemMask & ~processMask;
	if (!spare) { return 0; }  // every core already allowed: the writer gets one from the system as needed
	const uintptr_t core = spare & (~spare + 1);  // lowest spare core
	if (!StartWriter()) { return -1; }
	LendBegin(processMask);
	if (!SetProcessAffinityMask(GetCurrentProcess(), processMask | core)) { LendEnd(); return -1; }
	// 0.9.28: every thread of the game back on its cores (the main thread among them), the writer alone on the lent one
	ResetMovedThreads();  // test10: followed from here (this first sweep: counted only)
	gWriterFirstPutBack = PinGameThreads(false);
	SetThreadAffinityMask(gWriteThread, core);
	gSavedProcessMask = processMask;
	gWriterCoreMask = core;
	return 1;
}

void WriterCoreEnd()
{
	if (!gWriterCoreMask) { return; }
	WaitWrites();
	SetThreadAffinityMask(gWriteThread, gSavedProcessMask);
	SetProcessAffinityMask(GetCurrentProcess(), gSavedProcessMask);
	SetThreadAffinityMask(GetCurrentThread(), gSavedProcessMask);
	gWriterCoreMask = 0;
	LendEnd();
}

int32_t KeepGameThreadsOnTheirCores() { return PinGameThreads(true); }
void NoteGameThreads(DWORD mainThread, HANDLE loaderThread, bool verbose)
{
	LookUpImports();
	gMainThreadId = mainThread;
	gLoaderThreadId = loaderThread && gGetThreadId ? gGetThreadId(loaderThread) : 0;
	gCoreVerbose = verbose;
}
void LogThreadsPutBack()
{
	int32_t once = 0, again = 0;
	for (int32_t i = 0; i < gMovedCount; ++i) {
		const MovedThread& m = gMoved[i];
		if (m.leftAlone) {
			++again;
			Log("    thread %u (%s): put back %d time(s), then left on the cores it chose (0x%X).", m.id, m.who, m.count,
				static_cast<uint32_t>(m.lastBefore));
			continue;
		}
		if (m.count < 2) { ++once; continue; }
		++again;
		Log("    thread %u (%s): put back %d times (cores before: first 0x%X, last 0x%X).", m.id, m.who, m.count,
			static_cast<uint32_t>(m.firstBefore), static_cast<uint32_t>(m.lastBefore));
	}
	if (once > 0) { Log("    %d %sthread(s) put back once each.", once, again > 0 ? "other " : ""); }
	if (gMovedUntracked > 0) { Log("    %d more time(s), threads not followed (list full).", gMovedUntracked); }
}
int32_t WriterFirstPutBack() { return gWriterFirstPutBack; }
int32_t ThreadsPutBack() { CoreLock(); const int32_t n = gThreadsPutBack; CoreUnlock(); return n; }
int32_t AssemblyThreadsPutBack() { return gAssemblyThreadsPutBack; }

uint32_t TakeWriteBlockedMs() { const uint32_t ms = gWriteBlockedMs; gWriteBlockedMs = 0; return ms; }

bool FinalizeStart(bool jpeg, int32_t quality, uint32_t backgroundRgb, bool allCores, int32_t mapResolution)
{
	gMapResolution = mapResolution;
	ResetMovedThreads();  // test10: threads followed during this map's assembly
	if (gCityActive) { EndCity(); }
	WaitWrites();  // the assembly reads every layer
	FreeCache();
	gJpeg = jpeg;
	gQuality = quality < 10 ? 10 : (quality > 100 ? 100 : quality);
	gBackground = backgroundRgb;
	gWantAllCores = allCores;
	gLevelCount = 1;
	gDone = 0;
	gFinished = 0;
	SYSTEM_INFO_ info;
	memset(&info, 0, sizeof(info));
	GetSystemInfo(&info);
	gSystemCores = static_cast<int32_t>(info.dwNumberOfProcessors);
	uintptr_t processMask = 0, systemMask = 0;
	gAllowedCores = 0;
	if (GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask)) {
		for (uintptr_t m = processMask; m; m &= m - 1) { ++gAllowedCores; }
	}
	char tilesJs[700];
	PathIn(tilesJs, sizeof(tilesJs), "tiles.js");
	DeleteFileA(tilesJs);  // the viewer waits for the new one
	gCoordinator = CreateThread(nullptr, 256 * 1024, Coordinator, nullptr, 0, nullptr);
	if (!gCoordinator) { Coordinator(nullptr); }
	return true;
}

void Shutdown(char* report, size_t reportSize)
{
	const uint32_t t0 = GetTickCount();
	bool assemblyStopped = true;
	const bool assembling = gCoordinator && !gFinished;
	if (gCoordinator) {
		InterlockedExchange(&gAbort, 1);
		assemblyStopped = WaitForSingleObject(gCoordinator, 5000) == 0;
		if (assemblyStopped) { CloseHandle(gCoordinator); gCoordinator = nullptr; }
	}
	const LONG queued = gWritePending;
	while (gWritePending > 0 && GetTickCount() - t0 < 10000) { Sleep(20); }
	const LONG left = gWritePending;
	bool writerEnded = true;
	if (gWriteThread) {
		InterlockedExchange(&gWriterStop, 1);
		if (gWriteEvent) { SetEvent(gWriteEvent); }
		writerEnded = WaitForSingleObject(gWriteThread, 2000) == 0;
		if (writerEnded) { CloseHandle(gWriteThread); gWriteThread = nullptr; }
	}
	wsprintfA(report, "map assembly %s, %d tile(s) to write (%d left), writing thread %s, %u ms",
		!assembling ? "idle" : (assemblyStopped ? "stopped" : "STILL RUNNING after 5 s"), static_cast<int>(queued),
		static_cast<int>(left), !gWriteThread && writerEnded ? "ended" : "STILL RUNNING", GetTickCount() - t0);
	(void)reportSize;
}

bool FinalizePoll(int32_t* progressDone, int32_t* progressTotal)
{
	if (progressDone) { *progressDone = gDone; }
	if (progressTotal) { *progressTotal = gTotal > gDone ? gTotal : gDone; }
	if (!gFinished) { return false; }
	if (gCoordinator) { CloseHandle(gCoordinator); gCoordinator = nullptr; }
	return true;
}

int32_t WorkerCount() { return gWorkers; }
int32_t AllowedCores() { return gAllowedCores; }

// 1.1.0: the computer's cores lent for a short work of the main thread (the neighbours' textures compressed), as
// for the map assembly: the process mask widened, the game's own threads put back on its cores. Not when another lending
// is running (its mask is used as it is).
uintptr_t gShortLendMask = 0;  // the game's mask to put back (0: nothing lent here)
int32_t LendCoresBegin(bool allowed)
{
	uintptr_t processMask = 0, systemMask = 0;
	if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask)) { return 1; }
	uintptr_t mask = processMask;
	CoreLock();
	const bool busy = gLenders > 0;
	CoreUnlock();
	if (allowed && !busy && !gShortLendMask && systemMask && processMask != systemMask) {
		LendBegin(processMask);
		if (SetProcessAffinityMask(GetCurrentProcess(), systemMask)) { gShortLendMask = processMask; mask = systemMask; PinGameThreads(false); }
		else { LendEnd(); }
	}
	int32_t n = 0;
	for (uintptr_t m = mask; m; m &= m - 1) { ++n; }
	return n < 1 ? 1 : n;
}
void LendCoresKeep() { if (gShortLendMask) { PinGameThreads(false); } }
void LendCoresEnd()
{
	if (!gShortLendMask) { return; }
	SetProcessAffinityMask(GetCurrentProcess(), gShortLendMask);
	gShortLendMask = 0;
	LendEnd();
}
bool LendingCores() { return gShortLendMask != 0; }
void AddOurThread(DWORD id) { OurThreadAdd(id); }
void RemoveOurThread(DWORD id) { OurThreadRemove(id); }
int32_t SystemCores() { return gSystemCores; }
bool UsedAllCores() { return gUsedAllCores; }
uint32_t StageMs(int32_t level) { return (level >= 0 && level <= kMaxLevels) ? gStageMs[level] : 0; }

bool FindPending(const char* root, char* folderOut, size_t cap)
{
	char pattern[700];
	StrCopy(pattern, sizeof(pattern), root);
	StrAppend(pattern, sizeof(pattern), "*");
	WIN32_FIND_DATAA_ fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h == INVALID_HANDLE_VALUE) { return false; }
	bool found = false;
	uint64_t bestTime = 0;
	do {
		if (!(fd.dwFileAttributes & 0x10) || fd.cFileName[0] == '.') { continue; }
		char base[700], test[760];
		StrCopy(base, sizeof(base), root); StrAppend(base, sizeof(base), fd.cFileName); StrAppend(base, sizeof(base), "\\");
		StrCopy(test, sizeof(test), base); StrAppend(test, sizeof(test), "dirty.txt");
		WIN32_FIND_DATAA_ dd;
		HANDLE hd = FindFirstFileA(test, &dd);
		if (hd == INVALID_HANDLE_VALUE) { continue; }
		FindClose(hd);
		if (dd.nFileSizeLow == 0) { continue; }
		const uint64_t t = (static_cast<uint64_t>(dd.ftLastWriteTime[1]) << 32) | dd.ftLastWriteTime[0];
		if (!found || t > bestTime) { found = true; bestTime = t; StrCopy(folderOut, cap, base); }
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	return found;
}

int32_t LevelCount() { return gLevelCount; }
int32_t LevelTileCount(int32_t level) { return (level >= 0 && level < gLevelCount) ? gLevels[level].count : 0; }

void Close()
{
	if (gCityActive) { EndCity(); }
	FreeCache();
	gDirty.Free();
	gCityTiles.Free();
	for (int32_t i = 0; i < kMaxLevels; ++i) { gLevels[i].Free(); gLevelDirty[i].Free(); }
	MemFree(gOrder);
	gOrder = nullptr;
	gOrderCount = 0;
	gLevelCount = 0;
	gOpen = false;
}

}  // namespace Tiles
