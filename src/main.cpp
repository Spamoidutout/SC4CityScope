// CityScope - DLL plugin for SimCity 4 1.1.641
//
// Step 1: exports the open city as a high-definition picture, at the scale of a real zoom level
// (zoom 1 or 2), with the clean look of the region thumbnails (no UI, no clouds, no zone colours,
// daylight).
// Step 2: from the region view (the "CityScope" button that replaces the Internet button, or the
// cheat code), loads every city of the region one after the other, exports it, goes back to the
// region WITHOUT SAVING, and writes a folder with one picture per city, a manifest and a viewer
// (viewer.html) that assembles the whole region.
//
// How a picture is made: the game's region thumbnail renderer (SC4WriteCityRegionViewThumbnail,
// 0x5DDEC0) is called repeatedly by the plugin, once per tile, with temporary patches:
//   - zoom index pushed to the camera controller (0x5DE20B)   -> real zoom level, its models and pitch
//   - magnification (0x5DE2DB)                                 -> 1.0 = native in-game size
//   - capture frame tables (0x5DE329 / 0x5DE345)               -> frame as large as the screen
//   - camera target (call at 0x5DE304)                         -> offset towards each tile
//   - image writer calls (0x5DE79C and 0x5DDE73)               -> images kept by the plugin, NEVER
//                                                                 written into the save file
//   - terrain rows (0x752F43, memo33's fix)                    -> whole terrain drawn
// Traversal: same sequence as 0xC0000054's sc4-auto-update-city-thumbnails (LoadCity from a message
// posted to ourselves, popups disabled), but RequestSaveCity is never called.

#include "common.h"
#include "hook.h"
#include "tiles.h"
#include "neighbours.h"
#include "watchdog.h"
#include "fingerprint.h"
#include "loading.h"
#include "menu.h"
#include "sc4_ifaces.h"
#include "fixedstring.h"
#include "confirm.h"

#ifndef PLUGIN_VERSION
#define PLUGIN_VERSION "0.0.0"
#endif

extern "C" int CS_WritePngToFunc(void (*fn)(void* ctx, void* data, int size), void* ctx, int w, int h, const void* rgba, int stride);
extern "C" void* STB_Malloc(size_t n) { return MemAlloc(n); }
extern "C" void* STB_Realloc(void* p, size_t n) { return MemRealloc(p, n); }
extern "C" void STB_Free(void* p) { MemFree(p); }

extern "C" {
	__declspec(dllimport) BOOL WINAPI GetModuleHandleExA(DWORD, const char*, HMODULE*);  // 0.9.27
	__declspec(dllimport) BOOL WINAPI CreateDirectoryA(const char* lpPathName, void* lpSecurityAttributes);
	__declspec(dllimport) BOOL WINAPI DeleteFileA(const char*);
	__declspec(dllimport) BOOL WINAPI MoveFileA(const char*, const char*);  // test20: the region's folders of before, moved into its own
	__declspec(dllimport) DWORD WINAPI GetLastError(void);
	__declspec(dllimport) DWORD WINAPI GetTickCount(void);
	__declspec(dllimport) short WINAPI GetAsyncKeyState(int vKey);
	__declspec(dllimport) BOOL WINAPI GetFileAttributesExA(const char* lpFileName, int infoLevel, void* lpFileInformation);
	__declspec(dllimport) DWORD WINAPI GetFileSize(HANDLE hFile, DWORD* lpFileSizeHigh);
	__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE hFile, void* lpBuffer, DWORD nNumberOfBytesToRead, DWORD* lpNumberOfBytesRead, void* lpOverlapped);
}

#include "viewer_html.h" // kViewerHtml, generated from viewer/viewer.html by tools/embed_viewer.py
#include "default_ini.h" // 0.9.24: kDefaultIni, generated from dist/CityScope.ini (the ini shipped)
extern "C" {
	__declspec(dllimport) DWORD WINAPI GetFileAttributesA(const char*);
	struct CS_FIND_DATA { DWORD attr; DWORD t[6]; DWORD sizeHigh, sizeLow, r0, r1; char name[260]; char alt[14]; };
	__declspec(dllimport) HANDLE WINAPI FindFirstFileA(const char*, CS_FIND_DATA*);
	__declspec(dllimport) BOOL WINAPI FindNextFileA(HANDLE, CS_FIND_DATA*);
	__declspec(dllimport) BOOL WINAPI FindClose(HANDLE);
	__declspec(dllimport) BOOL WINAPI MoveFileExA(const char*, const char*, DWORD);
	__declspec(dllimport) void* WINAPI ShellExecuteA(void*, const char*, const char*, const char*, const char*, int);  // test22 (shell32)
}

static const char kLogFileName[] = "CityScope.log";
static const char kIniFileName[] = "CityScope.ini";
static const char kIniSection[] = "CityScope";

// ---- SimCity 4 1.1.641 ---------------------------------------------------
static const uintptr_t kThumbnailFunction = 0x5DDEC0;
static const uintptr_t kZoomPush = 0x5DE208;          // push 0 (rotation) ; push 0 (zoom) -> [0xB43DC4]->vtable[0x44]
static const uintptr_t kScalePush = 0x5DE2DB;         // push 0x3E800000 (0.25f)
static const uintptr_t kTargetCall = 0x5DE304;        // call 0x7CD810 (camera target = city centre, altitude 0)
static const uintptr_t kSetTargetFunction = 0x7CD810;
static const uintptr_t kWidthTableLoad = 0x5DE329;    // mov ecx, [ebx*4 + 0xAA2BB8]
static const uintptr_t kHeightTableLoad = 0x5DE345;   // mov edx, [ebx*4 + 0xAA2BAC]
static const uintptr_t kWriterCall = 0x5DE79C;        // call 0x5DDA90 (normal thumbnail)
static const uintptr_t kWriterCallFallback = 0x5DDE73; // call 0x5DDA90 (placeholder thumbnail after a failure)
static const uintptr_t kWriterFunction = 0x5DDA90;
static const uintptr_t kTerrainRowsStore = 0x752F43;
static const uintptr_t kTerrainRowsContinue = 0x752F49;
static const uintptr_t kViewGlobal = 0xB43DD8;        // view size at +0x28 / +0x2C
static const uintptr_t kZoomPixelTable = 0xABACE0;    // int[5]   {8, 16, 32, 73, 146}
static const uintptr_t kZoomPitchTable = 0xABACCC;    // float[5] {30, 35, 40, 45, 45 degrees}

static const uint8_t kZoomPushBytes[4] = { 0x6A, 0x00, 0x6A, 0x00 };
static const uint8_t kScalePushBytes[5] = { 0x68, 0x00, 0x00, 0x80, 0x3E };
static const uint8_t kWidthLoadBytes[7] = { 0x8B, 0x0C, 0x9D, 0xB8, 0x2B, 0xAA, 0x00 };
static const uint8_t kHeightLoadBytes[7] = { 0x8B, 0x14, 0x9D, 0xAC, 0x2B, 0xAA, 0x00 };
static const uint8_t kRowsStoreBytes[6] = { 0x89, 0x87, 0x90, 0x00, 0x00, 0x00 };

// Render passes of the thumbnail function. For each picture the game renders 4 sub-pixel jittered
// passes (table 0xAA2B8C, 4 x 8 bytes) of the colour and the mask, then the same again with the
// transport view (0xF3) on, and averages each set of 4 (0x5DD180). During our exports:
//   - one pass without jitter (loop start/end pointed at gNoJitter): sharp and 4 times fewer renders;
//   - transport passes skipped (jmp from 0x5DE45C to 0x5DE543): their images are never used;
//   - the "average" of the single pass is a plain copy in the same format (CS_Average).
static const uintptr_t kJitterLoopStart = 0x5DE3C1;  // mov dword ptr [esp+0x1C], 0xAA2B8C
static const uint8_t kJitterLoopStartBytes[8] = { 0xC7, 0x44, 0x24, 0x1C, 0x8C, 0x2B, 0xAA, 0x00 };
static const uintptr_t kJitterLoopEnd = 0x5DE449;    // cmp eax, 0xAA2BAC
static const uint8_t kJitterLoopEndBytes[5] = { 0x3D, 0xAC, 0x2B, 0xAA, 0x00 };
static const uintptr_t kTransportPasses = 0x5DE45C;  // call 0x602180 (start of the transport passes)
static const uint8_t kTransportPassesBytes[5] = { 0xE8, 0x1F, 0x3D, 0x02, 0x00 };
static const uintptr_t kAfterTransportPasses = 0x5DE543;
static const uintptr_t kAverageFunction = 0x5DD180;
static const uintptr_t kAverageCalls[4] = { 0x5DE592, 0x5DE5CC, 0x5DE5FC, 0x5DE62A };  // colour, mask, transport colour, transport mask
static const uintptr_t kBufferFactory = 0xB43C9C;    // object, vtable[3](cIGZBuffer**) creates a buffer
alignas(8) static float gNoJitter[2] = { 0.0f, 0.0f };

// ---- GZCOM ids -------------------------------------------------------------
static const uint32_t kMessageServer2ServiceID = 0x04FA845B;
static const uint32_t kMessageServer2IID = 0x652294C7;
static const uint32_t kMsgPostCityInit = 0x26D31EC1;
static const uint32_t kMsgPreCityShutdown = 0x26D31EC2;
static const uint32_t kMsgCheatIssued = 0x230E27AC;
static const uint32_t kCheatID = 0x6F480D02;          // next to the CityScope button id 0x6F480D01
static const uint32_t kIdleServiceID = 0x6F480D03;
static const uint32_t kMsgLoadNextCity = 0x6F480D04;  // posted to ourselves
static const uint32_t kMsgSwitchLoad = 0x6F480D05;    // posted to ourselves: load the city chosen among the neighbours
static const uint32_t kMsgPostRegionInit = 0xCBB5BB45;
static const uint32_t kMsgPreRegionShutdown = 0x8BB5BB46;
static const uint32_t kMsgOccupantInserted = 0x99EF1142, kMsgOccupantRemoved = 0x99EF1143;  // 0.9.20: changes in the open city
static const uint32_t kSubscribedMessages[11] = { kMsgPostCityInit, kMsgPreCityShutdown, kMsgPostRegionInit, kMsgPreRegionShutdown, Confirm::kMouseMessage,
	kMsgOccupantInserted, kMsgOccupantRemoved, 0xEA8AE29A, 0x26D31EC0, 0x26D31EC3, 0x26D31EC4 };  // the last four: measures only
static const uint32_t kAllocatorServiceID = 0x3AE4BEA3;
static const uint32_t kAllocatorIID = 0x3AE4BEAB;

// Windows of the game (test23: the CityScope button and its menu are in menu.cpp)
static const uint32_t kWinSC4App = 0x6104489A;
static const uint32_t kWinRegion = 0xEA659793;
// raw cIGZWin vtable slots (as used and validated by v0.4h)
static const int kWinSlotGetChildFromID = 34;

static const float kPi = 3.14159265358979f;

inline void* operator new(size_t, void* where) noexcept { return where; }

// ------------------------------------------------------------------------
// Small maths (no CRT)
// ------------------------------------------------------------------------

static float Sin(float x)
{
	while (x > kPi) { x -= 2 * kPi; }
	while (x < -kPi) { x += 2 * kPi; }
	const float x2 = x * x;
	return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72 * (1 - x2 / 110)))));
}
static float Cos(float x) { return Sin(x + kPi / 2); }
static int32_t RoundToInt(float v) { return v >= 0 ? static_cast<int32_t>(v + 0.5f) : -static_cast<int32_t>(-v + 0.5f); }
static int32_t CeilDiv(int32_t a, int32_t b) { return (a + b - 1) / b; }
static int32_t FloorToInt(float v) { const int32_t i = static_cast<int32_t>(v); return (v < 0 && static_cast<float>(i) != v) ? i - 1 : i; }

// ------------------------------------------------------------------------
// Settings
// ------------------------------------------------------------------------

static bool gEnabled = true;
static bool gVerbose = true;
static int32_t gButtonZooms = 1 << 3; // zooms of the region view button: bit z for zoom z (e.g. 2 and 3 = (1 << 2) | (1 << 3))

// "2,3", "2+3", "3"... -> bits of the zooms 1 to 5 found in the text (0 if none). test25: zoom 5 for the html maps only
// ("CityScope full 5", "city 5", "map 5"): left out of the setting Zoom and of the traversals (the neighbors show zoom 4).
static int32_t ParseZoomMask(const char* s)
{
	int32_t mask = 0;
	for (; s && *s; ++s) { if (*s >= '1' && *s <= '5') { mask |= 1 << (*s - '0'); } }
	return mask;
}
static const int32_t kZoom5Bit = 1 << 5;
static bool gZoom5InIni = false;  // test25: a 5 in the setting Zoom (left out, said in the log)
static void ZoomText(int32_t mask, char* out)  // "2+3"
{
	int32_t n = 0;
	for (int32_t z = 1; z <= 5; ++z) { if (mask & (1 << z)) { if (n) { out[n++] = '+'; } out[n++] = static_cast<char>('0' + z); } }
	out[n] = '\0';
}
static int32_t TopZoom(int32_t mask) { for (int32_t z = 5; z >= 1; --z) { if (mask & (1 << z)) { return z; } } return 1; }
// test18: view rotations photographed. Bit r = the game's rotation r (camera +0x10C); named 1 to 4 for the player
// (1 = the default view, always included). "1+2+3+4", "1,3", "all"; 0 if nothing readable.
static int32_t gRotationMask = 1;
static int32_t ParseRotationMask(const char* s)
{
	int32_t mask = 0;
	for (const char* p = s; p && *p; ++p) {
		if (*p >= '1' && *p <= '4') { mask |= 1 << (*p - '1'); }
		if ((p[0] == 'a' || p[0] == 'A') && (p[1] == 'l' || p[1] == 'L') && (p[2] == 'l' || p[2] == 'L')) { mask |= 0xF; }
	}
	return mask ? (mask | 1) : 0;
}
static void RotationText(int32_t mask, char* out)  // "1+2+3+4"
{
	int32_t n = 0;
	for (int32_t r = 0; r < 4; ++r) { if (mask & (1 << r)) { if (n) { out[n++] = '+'; } out[n++] = static_cast<char>('1' + r); } }
	out[n] = '\0';
}
// Screen axes of the view rotation r (the game: camera yaw = (r + 1) x 90 deg - 22.5 deg, 0x7CBE98, eye at (cos, sin) of
// it; here the angle of the screen's right-hand axis, 22.5 deg in rotation 0, 90 deg less per rotation): c = cos, s = sin,
// exact quarter turns of rotation 0's values.
static void YawCosSin(int32_t rotation, float& c, float& s)
{
	const float yaw = 22.5f * kPi / 180.0f;
	const float c0 = Cos(yaw), s0 = Sin(yaw);
	switch (rotation & 3) {
	case 0: c = c0; s = s0; break;
	case 1: c = s0; s = -c0; break;
	case 2: c = -c0; s = -s0; break;
	default: c = -s0; s = c0; break;
	}
}
static float AbsF(float v) { return v < 0 ? -v : v; }
static int32_t gWaitMs = 3000;  // pause in each loaded city before its export
static bool gOnlyEstablished = false;
static bool gTilesJpeg = true;  // final tiles: JPEG (default) or PNG
static int32_t gJpegQuality = 90;
static const int32_t kMaxZoom = 5;     // 0.9.14: zoom 4 photographed; test25: zoom 5 too, for its html maps only (whole cities;
                                       // the neighbors at zooms 5 and 6 still show the zoom 4 pictures enlarged)
static const int32_t kMaxMapZoom = 5;  // "CityScope map": zooms 1 to 5 (0.9.23: zoom 4, its cities made whole first)
static int32_t gTileCacheSlots = 128;  // 0.9.28: 128 (was 64); 1.0.0: settable only in the bench build (CS_BENCH, a tiny cache)
static int32_t gResolution = 50;     // % of the zoom's native size (100 = as in the game): the map's
static int32_t gResolutionLow = 0;   // cities not founded or with no connection: rendered at this %, then enlarged (0 = off)
static int32_t gTraversalResolution = 50;
static bool gScopeNeighbours = true, gOnlyChanged = true, gAllCoresAssembly = true;
static bool gNeighbours = true;          // neighbouring cities drawn around the open city (test, zoom 3 / rotation 0)
static char gNeighbourChoice[32] = "all";
static int32_t gNeighbourAltitude = 0;
static bool gNeighbourHalfPixel = true;
static int32_t gNeighbourDistance = 64;
static int32_t gNeighbourZoom3 = 64;         // 1.1.0: zoom 3: city tiles of the neighbours kept (camera held within them), 0 = whole
static int32_t gNeighbourMemoryFloor = 400;  // 1.1.0: no neighbour picture loaded below this free address space (MB)
static bool gNeighbourShownZoomOnly = true;  // 1.1.0: only the zoom on screen kept in memory
static int32_t gNeighbourHaze = 50;          // 1.1.0: strength of the haze view (0 = no haze view)
static bool gNeighbourDxt = true;             // 1.1.0: NeighborTextures=dxt (compressed) or full (32-bit)
static bool gNeighbourClick = true;
static bool gNeighbourSharp = true;  // 0.9.13: neighbours drawn texel for texel
static int32_t gNeighbourTiles45 = -1;  // 0.9.14: zooms 4 and 5: 512 px tiles of the neighbours kept beyond the city outline
                                        // (0.9.15: -1 = auto, from the screen and the camera limit; 0 = whole neighbours)
static uint32_t gCameraZooms = (1u << 3) | (1u << 4);  // 0.9.15: zoom indices where the camera is held near the city
static const int32_t kCameraLimitDefault[3] = { 512, 1024, 2048 };  // 0.9.18: one tile of the zoom 4 picture, on screen at zooms 4, 5, 6
static int32_t gCameraLimit[3][3][4];  // zooms 4, 5, 6 x (0.9.19) small, medium, large city: left, up, right, down (screen px)
static const char* const kSizeKeys[3] = { "Small", "Medium", "Large" };
static char gIniPath[600] = "";
static const char* const kSideNames[4] = { "left", "up", "right", "down" };

// "l,u,r,d" (or one value for the four sides); missing or unreadable values: the default
static void ParseCameraLimit(const char* text, int32_t* out, int32_t fallback)
{
	int32_t values[4], count = 0;
	for (const char* q = text; *q && count < 4;) {
		while (*q && *q != '-' && (*q < '0' || *q > '9')) { ++q; }
		if (!*q) { break; }
		bool neg = false;
		if (*q == '-') { neg = true; ++q; }
		if (*q < '0' || *q > '9') { continue; }
		int32_t v = 0;
		while (*q >= '0' && *q <= '9') { if (v < 100000) { v = v * 10 + (*q - '0'); } ++q; }
		values[count++] = neg ? -v : v;
	}
	for (int32_t i = 0; i < 4; ++i) {
		int32_t v = count == 0 ? fallback : (count == 1 ? values[0] : (i < count ? values[i] : fallback));
		out[i] = v < -20000 ? -20000 : (v > 20000 ? 20000 : v);
	}
}
static bool gZoom5FromZoom4 = true;   // 0.9.14: zoom 5 shows the zoom 4 pictures doubled (nearest)
static int32_t gZoom4Border = -1;     // 0.9.20: zoom 4 photographed near the city's edge only: -1 auto (camera limits), 0 whole city, N px
// 0.9.20: what was built or removed in the open city since its load (occupant messages): building, network, prop, flora, other
static bool gOccCounting = false, gOccArmPending = false;
static int32_t gOccCount[5];
static uint32_t gOccOtherType = 0;
static uint32_t gToggleButton = 0;     // 0.9.22: right click on this button (the mayor's) = CityScope off / on; 0 = log the windows under the mouse
static volatile bool gTogglePending = false;
static bool gCheckUnchanged = false;   // set around StartTraversal by the change of city: skip the photo if nothing changed
static int32_t gSwitchUnchanged = -1;  // index of the open city kept without a photo (its pictures still current)
// 1.1.0: "Save, photograph and go", day or night alike: the city saved first, then set to Day Only as the cities of a
// traversal are opened, photographed like them, and left without being saved again
static bool gDaylightHold = false;     // the photo of the open city waits (save, then Day Only) before its first zoom
static int32_t OccupantChanges() { return gOccCount[0] + gOccCount[1] + gOccCount[2] + gOccCount[3]; }
static bool gMuteDuringPhotos = true;  // 0.9.28: the game's sounds and music off while a traversal opens cities
static int32_t gExitGuardSec = 8;      // 1.1.0 (8, under the 10 s of SC4AdvisorControl): the game still there this long after its last shutdown step: ended (0 = never)
static bool gMuted = false;
static bool gLoadingScreen = true;  // 0.9.27: loading screen over the game while a traversal opens cities
static uint32_t gLoadingKeepTick = 0;
static bool gLoadingWarned = false;
static bool gSwitchScreen = false;  // 0.9.28: "Going to <city>" shown for a change of city with a photo
static float gNeighbourOverlay[3] = { 0.25f, 0.35f, 0.45f };
static int32_t gNeighbourTerrain = 250;  // usual altitude of the land (m): distance and edge cliffs  // city tiles (16 m) shown beyond the open city, 0 = all
static bool gNeighboursReady = false;

// 0.9.18: "CityScope z4 u 300" / "CityScope z5 all 800" / "CityScope z6": camera limits tuned in the game, written to
// CityScope.ini. Returns false if the text is not such a command.
static bool CameraLimitCheat(const char* s)
{
	const char* p = s;
	int32_t zoom = 0;
	for (; *p; ++p) {
		const bool start = p == s || p[-1] == ' ';
		if (start && (*p == 'z' || *p == 'Z') && p[1] >= '4' && p[1] <= '6' && (p[2] == 0 || p[2] == ' ')) { zoom = p[1] - '0'; p += 2; break; }
	}
	if (!zoom) { return false; }
	const int32_t size = gNeighboursReady ? Neighbours::OpenCitySize() : 0;
	if (size == 0) {
		Log("Cheat code: the camera limits are set in a city (with its neighbors shown), for that city's size.");
		return true;
	}
	const int32_t sizeIndex = size >= 4 ? 2 : (size == 2 ? 1 : 0);
	static const char* const sizeNames[3] = { "small", "medium", "large" };
	int32_t* lim = gCameraLimit[zoom - 4][sizeIndex];
	while (*p == ' ') { ++p; }
	int32_t side = -2;  // -2: none, -1: all
	if (*p) {
		char word[16];
		int32_t n = 0;
		while (*p && *p != ' ' && n < 15) { char c = *p++; word[n++] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }
		word[n] = 0;
		while (*p && *p != ' ') { ++p; }
		const char* const names[5][2] = { { "l", "left" }, { "u", "up" }, { "r", "right" }, { "d", "down" }, { "a", "all" } };
		for (int32_t i = 0; i < 5; ++i) { if (StrEqualsNoCase(word, names[i][0]) || StrEqualsNoCase(word, names[i][1])) { side = i == 4 ? -1 : i; } }
		if (side == -2) {
			Log("Cheat code: \"%s\": unknown side (l, u, r, d or all).", word);
			return true;
		}
	}
	while (*p == ' ') { ++p; }
	bool neg = false, digits = false;
	if (*p == '-') { neg = true; ++p; }
	int32_t value = 0;
	while (*p >= '0' && *p <= '9') { if (value < 100000) { value = value * 10 + (*p - '0'); } ++p; digits = true; }
	if (side == -2 || !digits) {
		Log("Camera limit at zoom %d, %s city: %d / %d / %d / %d px beyond the city (left / up / right / down).%s", zoom, sizeNames[sizeIndex], lim[0], lim[1], lim[2], lim[3],
			side != -2 ? " Type a value after the side, e.g. \"CityScope z4 u 300\"." : "");
		return true;
	}
	if (neg) { value = -value; }
	if (value < -20000) { value = -20000; }
	if (value > 20000) { value = 20000; }
	for (int32_t i = 0; i < 4; ++i) { if (side == -1 || side == i) { lim[i] = value; } }
	char key[32], text[64];
	wsprintfA(key, "CameraLimitZoom%d%s", zoom, kSizeKeys[sizeIndex]);
	wsprintfA(text, "%d,%d,%d,%d", lim[0], lim[1], lim[2], lim[3]);
	const bool written = gIniPath[0] && WritePrivateProfileStringA(kIniSection, key, text, gIniPath);
	const bool moved = gNeighboursReady && Neighbours::SetCameraLimitLive(zoom - 1, lim, side);
	Log("Camera limit at zoom %d, %s city: %s set to %d px -> %d / %d / %d / %d (left / up / right / down)%s%s%s.", zoom, sizeNames[sizeIndex], side < 0 ? "every side" : kSideNames[side], value,
		lim[0], lim[1], lim[2], lim[3], written ? ", written to CityScope.ini" : ", NOT written to CityScope.ini",
		moved ? ", camera moved against that side" : "", (gCameraZooms & (1u << (zoom - 1))) ? "" : " (camera not held at this zoom: see CameraLimitZooms)");
	return true;
}

// 1.1.0: exit guard. Started at the game's last shutdown step for CityScope; if the process is still there gExitGuardSec
// later (ExitProcess ends every thread, this one included, when the game quits normally), the place where the game's
// main thread is stuck is logged and the process is ended, as the Task Manager would.
extern "C" __declspec(dllimport) HANDLE WINAPI CreateThread(void*, size_t, DWORD(WINAPI*)(void*), void*, DWORD, DWORD*);
extern "C" __declspec(dllimport) void WINAPI Sleep(DWORD);
static DWORD WINAPI ExitGuardRun(void*)
{
	Sleep(static_cast<DWORD>(gExitGuardSec) * 1000);
	char text[1100];
	wsprintfA(text, "Exit guard: the game is still running %d s after its last shutdown step; ", gExitGuardSec);
	const size_t n = StrLen(text);
	Watchdog::DescribeMainThread(text + n, sizeof(text) - n);
	LogTry(text, 500);
	{	// 1.1.0: the window the game is stuck on, if it is stuck in its loop over a window's children
		static char stuck[1000];
		Watchdog::DescribeStuckWindow(stuck, sizeof(stuck));
		if (stuck[0]) {
			static char line[1040];
			wsprintfA(line, "Exit guard: %s.", stuck);
			LogTry(line, 500);
		}
		else { LogTry("Exit guard: the game is not in its loop over a window's children (exe 0x99DD6F).", 500); }
	}
	LogTry("Exit guard: process ended by CityScope, as the Task Manager would (ExitGuard=0 in CityScope.ini: never).", 500);
	TerminateProcess(GetCurrentProcess(), 0);
	return 0;
}

// 0.9.21: "CityScope off" / "CityScope on": CityScope switched off in the game (not in the ini) to compare.
// 1.1.0: the right click on the button goes round three views: full, haze, off; each city opens in full view.
static bool gLiveOff = false;
static int32_t gViewState = 0;  // 0 full view, 1 haze, 2 off
static void SetViewState(int32_t state, const char* by)
{
	if (state == 1 && gNeighbourHaze <= 0) { state = 2; }
	const int32_t previous = gViewState;
	gViewState = state;
	gLiveOff = state == 2;
	// off: the haze left now (its pictures freed; the plain ones loaded when switched on again)
	const bool reload = gNeighboursReady && Neighbours::SetHaze(state == 1);
	if (gNeighboursReady) { Neighbours::SetActive(!gLiveOff); }
	if (by == nullptr) { return; }
	if (state == 2) { Log("CityScope OFF (%s): neighbors hidden and not clickable, camera free, no freeze watch, until switched on again or another city is opened.", by); }
	else if (state == 1) { Log("CityScope view (%s): haze %d%s.", by, gNeighbourHaze, reload ? ", pictures loaded again" : ""); }
	else if (previous == 2) { Log("CityScope ON again (%s): full view%s.", by, reload ? ", pictures loaded again" : ""); }
	else { Log("CityScope view (%s): full view%s.", by, reload ? ", pictures loaded again" : ""); }
}
static void SetLiveOff(bool off, const char* by) { SetViewState(off ? 2 : 0, by); }
static bool OnOffCheat(const char* s)
{
	const char* p = s;
	while (*p && *p != ' ') { ++p; }  // past "CityScope"
	while (*p == ' ') { ++p; }
	char word[8];
	int32_t n = 0;
	while (*p && *p != ' ' && n < 7) { char c = *p++; word[n++] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }
	word[n] = 0;
	while (*p == ' ') { ++p; }
	if (*p || (!StrEqualsNoCase(word, "off") && !StrEqualsNoCase(word, "on"))) { return false; }
	SetLiveOff(StrEqualsNoCase(word, "off"), "cheat code");
	return true;
}

// 0.9.25: the word after "CityScope" is w (case ignored; more words may follow, e.g. zooms)
static bool SecondWordIs(const char* s, const char* w)
{
	const char* p = s;
	while (*p && *p != ' ') { ++p; }
	while (*p == ' ') { ++p; }
	for (; *w; ++w, ++p) {
		const char c = (*p >= 'A' && *p <= 'Z') ? static_cast<char>(*p + 32) : *p;
		if (c != *w) { return false; }
	}
	return *p == '\0' || *p == ' ';
}

// 0.9.24: "CityScope reload" / "CityScope reset" (done on the next idle)
static int32_t gRequestedSettings = 0; // cheat code: 1 reload, 2 reset, done on idle
static bool SettingsCheat(const char* s)
{
	const char* p = s;
	while (*p && *p != ' ') { ++p; }  // past "CityScope"
	while (*p == ' ') { ++p; }
	char word[8];
	int32_t n = 0;
	while (*p && *p != ' ' && n < 7) { char c = *p++; word[n++] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }
	word[n] = 0;
	while (*p == ' ') { ++p; }
	if (*p) { return false; }
	if (StrEqualsNoCase(word, "reload")) { gRequestedSettings = 1; }
	else if (StrEqualsNoCase(word, "reset")) { gRequestedSettings = 2; }
	else { return false; }
	Log("Cheat code received: CityScope %s.", word);
	return true;
}

// test18: "CityScope rotations [all | 1 | 1+3...]": the view rotations photographed (written to the ini, used from the next
// photo on); alone: the current setting in the log.
static bool RotationsCheat(const char* s)
{
	if (!SecondWordIs(s, "rotations") && !SecondWordIs(s, "rotation")) { return false; }
	const char* p = s;
	while (*p && *p != ' ') { ++p; }  // past "CityScope"
	while (*p == ' ') { ++p; }
	while (*p && *p != ' ') { ++p; }  // past "rotations"
	while (*p == ' ') { ++p; }
	char text[12];
	if (!*p) {
		RotationText(gRotationMask, text);
		Log("View rotations photographed: %s (1 = the default view; \"CityScope rotations all\" for the four, \"CityScope rotations 1\" for the default view only).", text);
		return true;
	}
	const int32_t mask = ParseRotationMask(p);
	if (!mask) { Log("CityScope rotations: \"%s\" not understood (all, 1, or a list such as 1+3).", p); return true; }
	gRotationMask = mask;
	RotationText(gRotationMask, text);
	const bool written = gIniPath[0] && WritePrivateProfileStringA(kIniSection, "Rotations", text, gIniPath);
	Log("View rotations photographed: %s%s%s.", text, mask == 1 ? " (the default view only)" : (mask == 0xF ? " (the four)" : ""),
		written ? ", written to CityScope.ini" : ", NOT written to CityScope.ini");
	return true;
}

static void LoadSettings()
{
	char iniPath[600];
	GetPathNextToDll(iniPath, sizeof(iniPath), kIniFileName);
	gEnabled = GetPrivateProfileIntA(kIniSection, "Enabled", 1, iniPath) != 0;
	gVerbose = GetPrivateProfileIntA(kIniSection, "Verbose", 1, iniPath) != 0;
	char zooms[32];
	GetPrivateProfileStringA(kIniSection, "Zoom", "2,3", zooms, sizeof(zooms), iniPath);
	gButtonZooms = ParseZoomMask(zooms);
	gZoom5InIni = (gButtonZooms & kZoom5Bit) != 0;  // test25: zoom 5 only with Ctrl+X (html maps)
	gButtonZooms &= ~kZoom5Bit;
	if (!gButtonZooms) { gButtonZooms = 1 << 3; }
	{	// test18: view rotations photographed (1 = the default view only)
		char rotations[32];
		GetPrivateProfileStringA(kIniSection, "Rotations", "1", rotations, sizeof(rotations), iniPath);
		gRotationMask = ParseRotationMask(rotations);
		if (!gRotationMask) { gRotationMask = 1; }
	}
	gWaitMs = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "WaitMs", 3000, iniPath));
	if (gWaitMs < 0) { gWaitMs = 0; }
	if (gWaitMs > 60000) { gWaitMs = 60000; }
	gOnlyEstablished = GetPrivateProfileIntA(kIniSection, "OnlyEstablished", 0, iniPath) != 0;
	char format[16];
	GetPrivateProfileStringA(kIniSection, "TileFormat", "jpg", format, sizeof(format), iniPath);
	gTilesJpeg = !StrEqualsNoCase(format, "png");
	gJpegQuality = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "JpegQuality", 90, iniPath));
	if (gJpegQuality < 50) { gJpegQuality = 50; }
	if (gJpegQuality > 100) { gJpegQuality = 100; }
	Tiles::SetPhotoFormat(gTilesJpeg, gJpegQuality);  // 0.9.28: the city photos too
#ifdef CS_BENCH
	gTileCacheSlots = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "TileCacheSlots", 128, iniPath));  // bench build only
#endif
	char scope[24];
	GetPrivateProfileStringA(kIniSection, "Scope", "neighbors", scope, sizeof(scope), iniPath);
	gScopeNeighbours = !StrEqualsNoCase(scope, "all");
	gOnlyChanged = GetPrivateProfileIntA(kIniSection, "OnlyChanged", 1, iniPath) != 0;
	gAllCoresAssembly = GetPrivateProfileIntA(kIniSection, "AllCores", 1, iniPath) != 0;
	Log("Traversal: %s, %s, %s.", gScopeNeighbours ? "neighbors of the last city played" : "whole region",
		gOnlyChanged ? "changed cities only" : "every city", gAllCoresAssembly ? "extra cores for layer writing and map assembly" : "game cores only");
	gResolution = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "Resolution", 100, iniPath));
	if (gResolution < 10) { gResolution = 10; }
	if (gResolution > 100) { gResolution = 100; }
	gResolutionLow = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "LowResolution", 0, iniPath));
	if (gResolutionLow >= gResolution || gResolutionLow < 0) { gResolutionLow = 0; }
	if (gResolutionLow > 0 && gResolutionLow < 10) { gResolutionLow = 10; }
	if (gResolutionLow > 0) {
		Log("Resolution: %d %% of the in-game zoom size; %d %% for cities without connections (enlarged only when shown).", gResolution, gResolutionLow);
	}
	else { Log("Resolution: %d %% of the in-game zoom size.", gResolution); }
	gNeighbours = GetPrivateProfileIntA(kIniSection, "Neighbors", 1, iniPath) != 0;
	GetPrivateProfileStringA(kIniSection, "NeighborSet", "all", gNeighbourChoice, sizeof(gNeighbourChoice), iniPath);
	if (!gNeighbourChoice[0]) { StrCopy(gNeighbourChoice, sizeof(gNeighbourChoice), "all"); }
	gNeighbourAltitude = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "NeighborPlaneAltitude", 0, iniPath));
	if (gNeighbourAltitude < 0 || gNeighbourAltitude > 2000) { gNeighbourAltitude = 0; }
	gNeighbourHalfPixel = GetPrivateProfileIntA(kIniSection, "NeighborHalfPixel", 1, iniPath) != 0;
	gNeighbourClick = GetPrivateProfileIntA(kIniSection, "ClickableNeighbors", 1, iniPath) != 0;
	gNeighbourSharp = GetPrivateProfileIntA(kIniSection, "NeighborSharp", 1, iniPath) != 0;
	{
		char tiles[16];
		GetPrivateProfileStringA(kIniSection, "NeighborTilesZoom45", "auto", tiles, sizeof(tiles), iniPath);
		if (StrEqualsNoCase(tiles, "auto")) { gNeighbourTiles45 = -1; }
		else {
			gNeighbourTiles45 = 0;
			for (const char* q = tiles; *q >= '0' && *q <= '9'; ++q) { gNeighbourTiles45 = gNeighbourTiles45 * 10 + (*q - '0'); }
			if (gNeighbourTiles45 > 64) { gNeighbourTiles45 = 64; }
		}
		char zooms[32];
		GetPrivateProfileStringA(kIniSection, "CameraLimitZooms", "4,5,6", zooms, sizeof(zooms), iniPath);
		gCameraZooms = 0;
		for (const char* q = zooms; *q; ++q) { if (*q >= '4' && *q <= '6') { gCameraZooms |= 1u << (*q - '1'); } }
		// 0.9.18: per zoom, how far the screen may show beyond the city outline on each side (screen pixels of that zoom);
		// 0.9.19: one line per city size, CameraLimitZoom<z><Small|Medium|Large>, else CameraLimitZoom<z>, else the default
		for (int32_t z = 0; z < 3; ++z) {
			char key[32], text[64];
			wsprintfA(key, "CameraLimitZoom%d", z + 4);
			GetPrivateProfileStringA(kIniSection, key, "", text, sizeof(text), iniPath);
			int32_t common[4];
			ParseCameraLimit(text, common, kCameraLimitDefault[z]);
			for (int32_t k = 0; k < 3; ++k) {
				wsprintfA(key, "CameraLimitZoom%d%s", z + 4, kSizeKeys[k]);
				GetPrivateProfileStringA(kIniSection, key, "", text, sizeof(text), iniPath);
				if (text[0]) { ParseCameraLimit(text, gCameraLimit[z][k], kCameraLimitDefault[z]); }
				else { for (int32_t i = 0; i < 4; ++i) { gCameraLimit[z][k][i] = common[i]; } }
			}
		}
		GetPathNextToDll(gIniPath, sizeof(gIniPath), kIniFileName);
	}
	gZoom5FromZoom4 = GetPrivateProfileIntA(kIniSection, "Zoom5FromZoom4", 1, iniPath) != 0;
	{
		char text[32];
		GetPrivateProfileStringA(kIniSection, "ToggleButton", "", text, sizeof(text), iniPath);
		gToggleButton = 0;
		for (const char* q = (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) ? text + 2 : text; *q; ++q) {
			const char c = *q;
			const int32_t d = (c >= '0' && c <= '9') ? c - '0' : ((c >= 'a' && c <= 'f') ? c - 'a' + 10 : ((c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1));
			if (d < 0) { break; }
			gToggleButton = (gToggleButton << 4) | static_cast<uint32_t>(d);
		}
		GetPrivateProfileStringA(kIniSection, "Zoom4Border", "auto", text, sizeof(text), iniPath);
		gZoom4Border = -1;
		if (text[0] >= '0' && text[0] <= '9') {
			int32_t v = 0;
			for (const char* q = text; *q >= '0' && *q <= '9'; ++q) { if (v < 100000) { v = v * 10 + (*q - '0'); } }
			gZoom4Border = v;
		}
	}
	gLoadingScreen = GetPrivateProfileIntA(kIniSection, "LoadingScreen", 1, iniPath) != 0;
	gMuteDuringPhotos = GetPrivateProfileIntA(kIniSection, "MuteDuringPhotos", 1, iniPath) != 0;
	gExitGuardSec = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "ExitGuard", 8, iniPath));  // 1.1.0 (8)
	if (gExitGuardSec < 0 || gExitGuardSec > 600) { gExitGuardSec = 8; }
	{
		char text[64];
		GetPrivateProfileStringA(kIniSection, "NeighborHoverColor", "64,89,115", text, sizeof(text), iniPath);
		const char* p = text;
		for (int i = 0; i < 3; ++i) {
			while (*p && (*p < '0' || *p > '9')) { ++p; }
			int v = 0;
			bool digits = false;
			while (*p >= '0' && *p <= '9') { v = v * 10 + (*p++ - '0'); digits = true; }
			if (digits) { gNeighbourOverlay[i] = static_cast<float>(v > 255 ? 255 : v) / 255.0f; }
		}
	}
	gNeighbourDistance = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "NeighborDistance", 64, iniPath));
	if (gNeighbourDistance < 0 || gNeighbourDistance > 1024) { gNeighbourDistance = 64; }
	gNeighbourTerrain = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "NeighborGroundAltitude", 250, iniPath));
	if (gNeighbourTerrain < 0 || gNeighbourTerrain > 5000) { gNeighbourTerrain = 250; }
	gNeighbourZoom3 = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "NeighborDistanceZoom3", 64, iniPath));  // 1.1.0
	if (gNeighbourZoom3 < 0 || gNeighbourZoom3 > 1024) { gNeighbourZoom3 = 64; }
	gNeighbourMemoryFloor = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "NeighborMemoryFloor", 400, iniPath));
	if (gNeighbourMemoryFloor < 0 || gNeighbourMemoryFloor > 3000) { gNeighbourMemoryFloor = 400; }
	gNeighbourShownZoomOnly = GetPrivateProfileIntA(kIniSection, "NeighborShownZoomOnly", 0, iniPath) != 0;  // 1.1.0: 0 (compressed textures: little memory)
	gNeighbourHaze = static_cast<int32_t>(GetPrivateProfileIntA(kIniSection, "NeighborHaze", 50, iniPath));
	if (gNeighbourHaze < 0 || gNeighbourHaze > 100) { gNeighbourHaze = 50; }
	{	// 1.1.0
		char textures[16] = "";
		GetPrivateProfileStringA(kIniSection, "NeighborTextures", "dxt", textures, sizeof(textures), iniPath);
		gNeighbourDxt = !StrEqualsNoCase(textures, "full");
	}
	Log("Neighbors in the city view: %s (set \"%s\", %d tiles beyond the city, plane altitude %d m, %s).", gNeighbours ? "yes" : "no", gNeighbourChoice, gNeighbourDistance, gNeighbourAltitude,
		gNeighbourSharp ? "sharp" : "smooth");
	{
		char ring[64];
		if (gNeighbourTiles45 < 0) { StrCopy(ring, sizeof(ring), "what the screen can show (auto)"); }
		else if (gNeighbourTiles45 == 0) { StrCopy(ring, sizeof(ring), "whole"); }
		else { wsprintfA(ring, "up to %d tile(s) of 512 px beyond the city", gNeighbourTiles45); }
		Log("Zooms 4 to 6: neighbors kept %s; zooms 5 and 6 %s; camera held at zoom(s)%s%s%s%s.", ring,
			gZoom5FromZoom4 ? "show the zoom 4 pictures enlarged (nearest)" : "show nothing",
			(gCameraZooms & (1u << 3)) ? " 4" : "", (gCameraZooms & (1u << 4)) ? " 5" : "", (gCameraZooms & (1u << 5)) ? " 6" : "", gCameraZooms ? "" : " none");
		for (int32_t z = 0; z < 3; ++z) {
			const int32_t (*l)[4] = gCameraLimit[z];
			Log("Camera limit at zoom %d (left / up / right / down px beyond the city): small %d / %d / %d / %d, medium %d / %d / %d / %d, large %d / %d / %d / %d.", z + 4,
				l[0][0], l[0][1], l[0][2], l[0][3], l[1][0], l[1][1], l[1][2], l[1][3], l[2][0], l[2][1], l[2][2], l[2][3]);
		}
	}
	if (gExitGuardSec > 0) {	// 1.1.0
		Log("Exit guard: if the game is still running %d s after its last shutdown step, CityScope notes where it is stuck and ends it.", gExitGuardSec);
	}
	else { Log("Exit guard: off (ExitGuard=0)."); }
	if (gNeighbourZoom3 > 0) {	// 1.1.0
		Log("Zoom 3: neighbors kept up to %d m beyond the city (NeighborDistanceZoom3=%d), camera held within them.", gNeighbourZoom3 * 16, gNeighbourZoom3);
	}
	else { Log("Zoom 3: whole neighbors, camera free (NeighborDistanceZoom3=0)."); }
	Log("Memory: %s; no neighbor picture loaded below %d MB of free address space%s.",
		gNeighbourShownZoomOnly ? "only the zoom on screen kept (the others loaded when the view changes zoom)" : "every zoom of the view rotation kept",
		gNeighbourMemoryFloor, gNeighbourMemoryFloor ? "" : " (no floor)");
	Log("Neighbor textures: %s; the empty parts of the pictures left out (pieces of 512, 256 and 128 px).",
		gNeighbourDxt ? "compressed if the graphics driver takes them (DXT1: an eighth of the memory of 32-bit ones; DXT5, a quarter, for the pictures the card smooths)"
		: "32-bit (NeighborTextures=full)");
	if (gToggleButton) {
		Log("Right click on the button 0x%08X in a city: full view -> %s -> CityScope off -> full view (each city opens in full view).", gToggleButton,
			gNeighbourHaze > 0 ? "haze" : "(no haze: NeighborHaze=0)");
		if (gNeighbourHaze > 0) { Log("Haze: %d (paler, bluish neighbors).", gNeighbourHaze); }
	}
	else { Log("ToggleButton not set: each right click in a city logs the windows under the mouse (to find the mayor button's id)."); }
	{	// test22: the windows file was renamed; the old one, loaded after the new one (name order), would hide its windows
		char old[600];
		GetPathNextToDll(old, sizeof(old), "CityScope_Windows.dat");
		if (GetFileAttributesA(old) != 0xFFFFFFFF) {
			Log("CityScope_Windows.dat is still next to CityScope.dll: delete it, CityScope.dat replaces it (its old windows would be used instead of the new ones).");
		}
	}
	Log("Clickable neighbors (query tool): %s, loading screen: %s, sound off during photos: %s, highlight %d,%d,%d.", gNeighbourClick ? "yes" : "no",
		gLoadingScreen ? "yes" : "no", gMuteDuringPhotos ? "yes" : "no",
		RoundToInt(gNeighbourOverlay[0] * 255.0f), RoundToInt(gNeighbourOverlay[1] * 255.0f), RoundToInt(gNeighbourOverlay[2] * 255.0f));
	Log("Rendering: single sharp pass, \"transport\" passes removed.");
	char zoomText[12], rotationText[12];
	ZoomText(gButtonZooms, zoomText);
	RotationText(gRotationMask, rotationText);
	Log("Settings: Enabled=%d, Verbose=%d, Zoom=%s, Rotations=%s, WaitMs=%d, OnlyEstablished=%d, TileFormat=%s, JpegQuality=%d",
		gEnabled ? 1 : 0, gVerbose ? 1 : 0, zoomText, rotationText, gWaitMs, gOnlyEstablished ? 1 : 0, gTilesJpeg ? "jpg" : "png", gJpegQuality);
	if (gZoom5InIni) { Log("Zoom: 5 left out (zoom 5 is for the html maps only: Ctrl+X \"CityScope full 5\" or \"CityScope city 5\" in the region view)."); }
}

// ------------------------------------------------------------------------
// Minimal cIGZString (needed to register the cheat code)
// ------------------------------------------------------------------------


// ------------------------------------------------------------------------
// Native game strings
// ------------------------------------------------------------------------
// cSC4App::LoadCity (0x4555F0) does not use the cIGZString interface of the path: it copies the
// std::string stored at offset 4 of the game's own cRZString class (call 0x408BE0). A string object
// implemented by a plugin crashes it, so the path is given as a real cRZString created by the game:
// operator new (0x5E55E0, cdecl) + cRZString(const char*) (0x408480, thiscall), freed by Release.
static const uintptr_t kGameOperatorNew = 0x5E55E0;
static const uint8_t kGameOperatorNewBytes[5] = { 0xA1, 0xE0, 0x30, 0xB2, 0x00 };
static const uintptr_t kRZStringCtorFromChar = 0x408480;
static const uint8_t kRZStringCtorBytes[7] = { 0x55, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10 };
static const uintptr_t kRZStringCtorVtableStore = 0x4084BD; // mov dword ptr [esi], 0xA80810
static const uint8_t kRZStringCtorVtableBytes[6] = { 0xC7, 0x06, 0x10, 0x08, 0xA8, 0x00 };
static const uint32_t kRZStringSize = 0x14;
static bool gGameStringsOk = false;

static bool BytesEqual(uintptr_t address, const uint8_t* expected, size_t count);

static cIGZString* CreateGameString(const char* text)
{
	if (!gGameStringsOk) { return nullptr; }
	typedef void* (__cdecl* OperatorNewFn)(uint32_t);
	typedef void* (__thiscall* CtorFn)(void*, const char*);
	void* memory = reinterpret_cast<OperatorNewFn>(kGameOperatorNew)(kRZStringSize);
	if (!memory) { return nullptr; }
	reinterpret_cast<CtorFn>(kRZStringCtorFromChar)(memory, text ? text : "");
	cIGZString* str = reinterpret_cast<cIGZString*>(memory);
	str->AddRef(); // refcount 1: the final Release deletes it with the game's allocator
	return str;
}

// ------------------------------------------------------------------------
// Framework access
// ------------------------------------------------------------------------

static cIGZCOM* gCOM = nullptr;
static cIGZFrameWork* gFrameWork = nullptr;
static cIGZMessageServer2* gMS2 = nullptr;
static cISC4App* gApp = nullptr;

static cISC4App* GetApp()
{
	if (!gApp && gFrameWork) {
		cIGZApp* app = gFrameWork->Application();
		if (app) {
			reinterpret_cast<cIGZUnknown*>(app)->QueryInterface(GZIID_cISC4App, reinterpret_cast<void**>(&gApp));
		}
	}
	return gApp;
}

// ------------------------------------------------------------------------
// Code patching helpers
// ------------------------------------------------------------------------

static bool BytesEqual(uintptr_t address, const uint8_t* expected, size_t count)
{
	const uint8_t* p = reinterpret_cast<const uint8_t*>(address);
	for (size_t i = 0; i < count; ++i) { if (p[i] != expected[i]) { return false; } }
	return true;
}

static bool WriteCode(uintptr_t address, const void* data, size_t count)
{
	DWORD oldProtect = 0;
	if (!VirtualProtect(reinterpret_cast<void*>(address), count, PAGE_EXECUTE_READWRITE, &oldProtect)) { return false; }
	memcpy(reinterpret_cast<void*>(address), data, count);
	DWORD ignored = 0;
	VirtualProtect(reinterpret_cast<void*>(address), count, oldProtect, &ignored);
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), count);
	return true;
}

static void WriteRel32(uintptr_t at, uint8_t opcode, uintptr_t destination, size_t totalLength)
{
	uint8_t code[8] = { opcode, 0, 0, 0, 0, 0x90, 0x90, 0x90 };
	const int32_t rel = static_cast<int32_t>(destination - (at + 5));
	memcpy(code + 1, &rel, 4);
	WriteCode(at, code, totalLength);
}

static bool IsCallTo(uintptr_t site, uintptr_t target)
{
	const uint8_t* p = reinterpret_cast<const uint8_t*>(site);
	return p[0] == 0xE8 && site + 5 + *reinterpret_cast<const int32_t*>(p + 1) == target;
}

static void RedrawView()
{
	void* renderer = *reinterpret_cast<void**>(0xB43DD0);
	typedef void (__thiscall* VoidFn)(void*);
	if (renderer) { (*reinterpret_cast<VoidFn* const*>(renderer))[20](renderer); }  // ForceFullRedraw
}
// 0.9.28 test13: the reflection that the game mixes into the water colours of the city played (an image laid on the
// whole map: the "sun" gradient, never in the photos) is off while CityScope shows neighbors: 0x756D6B
// "mov byte [esp+0xA], 1" (reflection allowed) -> 0. The water's transparency, shimmer and waves stay.
// test14: likewise its night darkening (from the hour the street lights come on, the water colours are multiplied by
// a night colour, on top of the night tint of the whole view; our photos are taken by day): 0x756D3B "mov cl, 1"
// (night) -> "mov cl, 0", for the water colours only.
// The game recomputes the water colours only when told: its own reset value of the lighting state (5, else the
// rotation 4) makes it redo the whole map at the next frame.
static const uintptr_t kReflectionFlag = 0x756D6B;
static const uint8_t kReflectionOn[5] = { 0xC6, 0x44, 0x24, 0x0A, 0x01 };
static const uint8_t kReflectionOff[5] = { 0xC6, 0x44, 0x24, 0x0A, 0x00 };
static const uintptr_t kWaterNightFlag = 0x756D3B;
static const uint8_t kWaterNightOn[6] = { 0xB1, 0x01, 0x88, 0x4C, 0x24, 0x09 };
static const uint8_t kWaterNightOff[6] = { 0xB1, 0x00, 0x88, 0x4C, 0x24, 0x09 };
static bool gReflectionOff = false;
static bool gReflectionBroken = false;  // the code is not as expected: never touched
static void RefreshTerrainWater()
{
	uint32_t* lighting = reinterpret_cast<uint32_t*>(0xB4C70C);
	if (*lighting != 5) { *lighting = 5; }
	else { *reinterpret_cast<uint32_t*>(0xB4C708) = 4; }
	RedrawView();
}
// The water part; true if it changed.
static bool SetWaterAsPhotos(bool off)
{
	if (off == gReflectionOff || gReflectionBroken) { return false; }
	const bool reflectionOk = BytesEqual(kReflectionFlag, off ? kReflectionOn : kReflectionOff, 5);
	if (!reflectionOk || !BytesEqual(kWaterNightFlag, off ? kWaterNightOn : kWaterNightOff, 6)) {	// both checked first
		gReflectionBroken = true;
		Log("Water of the city played: the game's code at 0x%08X is not as expected (another plugin?): left as it is.",
			static_cast<uint32_t>(reflectionOk ? kWaterNightFlag : kReflectionFlag));
		return false;
	}
	WriteCode(kReflectionFlag + 4, off ? &kReflectionOff[4] : &kReflectionOn[4], 1);
	WriteCode(kWaterNightFlag + 1, off ? &kWaterNightOff[1] : &kWaterNightOn[1], 1);
	gReflectionOff = off;
	return true;
}

// test15: the ground of the city played. The game's lighting manager ([0xB43DDC], vtable 0xABB530) computes from the
// hour a light colour (+0x8C) that is used twice: as the tint of the whole view (the night tint, slot 10) and, times
// [0xB0DC50] (+0x70), to light the ground's vertices (slot 28) with a second term B (+0x168, scalar +0x164). Our photos
// are lit by day without the tint (photo mode), then tinted in the game: the ground of the city played got the light
// twice, darker and darker in the evening. While the neighbors are shown, its lighting reads the noon light instead
// (the 3 "fmul [esi+0x8C/90/94]" of the update 0x7D9820 at 0x7D9DB8/C4/D0 -> "fmul [our colour]") and B as in photo
// mode (0x7D99C3 "mov al,[render properties+0x39C]" -> "mov al,1"); the tint keeps the colour of the hour. Then the
// game is told as when the hour changes the light (its "lighting changed" message, then a full redraw), so that the
// ground is lit again at once; its day/night message (street lamps) is not involved.
static const uintptr_t kLightingGlobal = 0xB43DDC;
static const uintptr_t kLightingVtable = 0xABB530;
static const uintptr_t kLightingUpdate = 0x7D9820;  // thiscall(manager)
static const int kLightingSlotSetTime = 6;           // 0x7D9DF0, thiscall(manager, float hour) -> bool
static const uintptr_t kLightingSecondTerm = 0x7D99C3;
static const uint8_t kLightingSecondOn[6] = { 0x8A, 0x82, 0x9C, 0x03, 0x00, 0x00 };
static const uint8_t kLightingSecondOff[6] = { 0xB0, 0x01, 0x90, 0x90, 0x90, 0x90 };
static const uintptr_t kLightingColourReads[3] = { 0x7D9DB8, 0x7D9DC4, 0x7D9DD0 };
static float gNoonLight[3] = { 1.0f, 1.0f, 1.0f };
static bool gGroundAsPhotos = false;
static bool gGroundBroken = false;    // the code is not as expected: never touched
static bool gGroundWarned = false;    // the lighting manager not found (logged once per city)
static uint8_t* LightingManager()
{
	uint8_t* lm = *reinterpret_cast<uint8_t**>(kLightingGlobal);
	return lm && *reinterpret_cast<const uintptr_t*>(lm) == kLightingVtable ? lm : nullptr;
}
static void LightingColourRead(int32_t i, uint8_t out[6])  // the game's "fmul dword ptr [esi+0x8C+4i]"
{
	out[0] = 0xD8; out[1] = 0x8E; out[2] = static_cast<uint8_t>(0x8C + 4 * i); out[3] = 0x00; out[4] = 0x00; out[5] = 0x00;
}
static void OurColourRead(int32_t i, uint8_t out[6])  // "fmul dword ptr [gNoonLight + 4i]"
{
	const uintptr_t at = reinterpret_cast<uintptr_t>(&gNoonLight[i]);
	out[0] = 0xD8; out[1] = 0x0D;
	memcpy(out + 2, &at, 4);
}
// The light colour (+0x8C) the game computes for an hour, its own hour put back after (the update is redone by the caller).
static void LightAt(uint8_t* lm, float hour, float out[3])
{
	float* t = reinterpret_cast<float*>(lm + 0x1C);
	const float saved = *t;
	*t = hour;
	reinterpret_cast<void(__thiscall*)(void*)>(kLightingUpdate)(lm);
	const float* a = reinterpret_cast<const float*>(lm + 0x8C);
	out[0] = a[0]; out[1] = a[1]; out[2] = a[2];
	*t = saved;
}
// As when the hour changes the light: the game's update, its "lighting changed" message (it compares the colour with the
// last one told: made different for once, put back if the game did not keep the new one).
static void RelightLikeAnHourChange(uint8_t* lm)
{
	float* told = reinterpret_cast<float*>(lm + 0xA4);
	const float saved[3] = { told[0], told[1], told[2] };
	told[0] = told[1] = told[2] = -1.0f;
	typedef bool(__thiscall* SetTimeFn)(void*, float);
	const float hour = *reinterpret_cast<const float*>(lm + 0x1C);
	(*reinterpret_cast<SetTimeFn* const*>(lm))[kLightingSlotSetTime](lm, hour);
	if (told[0] == -1.0f && told[1] == -1.0f && told[2] == -1.0f) { told[0] = saved[0]; told[1] = saved[1]; told[2] = saved[2]; }
}
// The ground part; true if it changed (refresh: the game told at once).
static bool SetGroundAsPhotos(bool off, bool refresh)
{
	if (off == gGroundAsPhotos || gGroundBroken) { return false; }
	uint8_t* lm = LightingManager();
	if (!lm) {
		if (!gGroundWarned) { gGroundWarned = true; Log("Ground of the city played: the game's lighting not found: left as the game lights it."); }
		if (off) { return false; }
	}
	uint8_t expect[3][6];
	for (int32_t i = 0; i < 3; ++i) { if (off) { LightingColourRead(i, expect[i]); } else { OurColourRead(i, expect[i]); } }
	const bool secondOk = BytesEqual(kLightingSecondTerm, kLightingSecondOn, 6) || BytesEqual(kLightingSecondTerm, kLightingSecondOff, 6);
	uintptr_t wrong = secondOk ? 0 : kLightingSecondTerm;
	for (int32_t i = 0; i < 3 && !wrong; ++i) { if (!BytesEqual(kLightingColourReads[i], expect[i], 6)) { wrong = kLightingColourReads[i]; } }
	if (wrong) {	// all checked first
		gGroundBroken = true;
		Log("Ground of the city played: the game's code at 0x%08X is not as expected (another plugin?): left as it is.", static_cast<uint32_t>(wrong));
		return false;
	}
	if (off && lm) {
		LightAt(lm, 12.0f, gNoonLight);  // the day light of the photos (the same from 6 to 18 h)
		reinterpret_cast<void(__thiscall*)(void*)>(kLightingUpdate)(lm);  // the game's values of its hour back
	}
	uint8_t code[6];
	for (int32_t i = 0; i < 3; ++i) {
		if (off) { OurColourRead(i, code); } else { LightingColourRead(i, code); }
		WriteCode(kLightingColourReads[i], code, 6);
	}
	WriteCode(kLightingSecondTerm, off ? kLightingSecondOff : kLightingSecondOn, 6);
	gGroundAsPhotos = off;
	if (refresh && lm) { RelightLikeAnHourChange(lm); }
	return true;
}

// Water and ground of the city played as in the photos while the neighbors are shown (off), or back as the game draws
// them; refresh: redone by the game at once (not when the city closes).
static void SetReflectionOff(bool off, bool refresh)
{
	const bool water = SetWaterAsPhotos(off);
	const bool ground = SetGroundAsPhotos(off, refresh);
	if (!water && !ground) { return; }
	if (gVerbose) {
		if (off) {
			Log(water && ground ? "Water and ground of the city played as in the photos (water: no reflection, no night darkening; ground: no second night darkening) while the neighbors are shown."
				: (water ? "Water of the city played as in the photos (no reflection, no night darkening) while the neighbors are shown."
					: "Ground of the city played as in the photos (no second night darkening) while the neighbors are shown."));
		}
		else {
			Log(water && ground ? "Water and ground of the city played: back as the game draws them."
				: (water ? "Water of the city played: back as the game draws it." : "Ground of the city played: back as the game lights it."));
		}
	}
	if (refresh) {
		if (water) { RefreshTerrainWater(); }  // with the full redraw
		else { RedrawView(); }
	}
}

// 0.9.28 test13: in the photos, the water keeps its transparency near the shores: the game's photo mode ends the water
// colours with a pass that makes every water vertex opaque (0x757150 "test bl,bl ; je 0x7571B4", bl = photo mode),
// skipped during our photos (je -> jmp).
static const uintptr_t kWaterOpaquePass = 0x757150;
static const uint8_t kWaterOpaqueOn[4] = { 0x84, 0xDB, 0x74, 0x60 };
static const uint8_t kWaterOpaqueSkip[4] = { 0x84, 0xDB, 0xEB, 0x60 };
static bool gWaterOpaqueSkipped = false;
static bool gWaterOpaqueWarned = false;
static void SkipWaterOpaquePass(bool skip)
{
	if (skip == gWaterOpaqueSkipped) { return; }
	if (!BytesEqual(kWaterOpaquePass, skip ? kWaterOpaqueOn : kWaterOpaqueSkip, 4)) {
		if (!gWaterOpaqueWarned) {
			gWaterOpaqueWarned = true;
			Log("Photos: the game's code at 0x%08X is not as expected (another plugin?): water left opaque in the photos.", static_cast<uint32_t>(kWaterOpaquePass));
		}
		return;
	}
	WriteCode(kWaterOpaquePass + 2, skip ? &kWaterOpaqueSkip[2] : &kWaterOpaqueOn[2], 1);
	gWaterOpaqueSkipped = skip;
}

// ------------------------------------------------------------------------
// Export state shared with the assembly stubs
// ------------------------------------------------------------------------

static bool gExportActive = false;       // our patches are applied and our render is running
static float gTargetOffsetX = 0.0f;      // metres added to the camera target (world X)
static float gTargetOffsetZ = 0.0f;      // metres added to the camera target (world Z)
static uint32_t gWidthTable[3];
static uint32_t gHeightTable[3];
static uintptr_t gSetTargetAddress = kSetTargetFunction;
static uintptr_t gTerrainContinueAddress = kTerrainRowsContinue;
static bool gTerrainFixInstalled = false;
static bool gReady = false;

struct Captured
{
	int32_t width, height;
	uint32_t* argb; // MemAlloc'ed, A8R8G8B8 as read from the game buffer
	uint32_t writerCalls;
};
static Captured gCaptured;

struct RectI { int32_t x0, y0, x1, y1; };

static void CaptureBuffer(cIGZBuffer* color)
{
	++gCaptured.writerCalls;
	if (!color) { return; }
	const RectI* r = reinterpret_cast<const RectI*>(color->GetBufferArea());
	if (!r) { return; }
	const int32_t w = r->x1 - r->x0, h = r->y1 - r->y0;
	if (w <= 0 || h <= 0 || w > 16384 || h > 16384) { return; }
	uint32_t* px = static_cast<uint32_t*>(MemAlloc(static_cast<size_t>(w) * h * 4));
	if (!px) { return; }
	if (color->Lock(0x8080)) {
		for (int32_t y = 0; y < h; ++y) {
			for (int32_t x = 0; x < w; ++x) { px[y * w + x] = color->GetPixel(static_cast<uint32_t>(x), static_cast<uint32_t>(y)); }
		}
		color->Unlock(0x8080);
	}
	MemFree(gCaptured.argb);
	gCaptured.argb = px;
	gCaptured.width = w;
	gCaptured.height = h;
}

typedef bool(__cdecl* WriterFn)(uint32_t segment, cIGZBuffer* color, cIGZBuffer* mask, cIGZBuffer* trColor, cIGZBuffer* trMask);

// Replaces both "call 0x5DDA90": during an export the images are kept and nothing is written.
extern "C" bool __cdecl CS_Writer(uint32_t segment, cIGZBuffer* color, cIGZBuffer* mask, cIGZBuffer* trColor, cIGZBuffer* trMask)
{
	if (gExportActive) {
		CaptureBuffer(color);
		return true;
	}
	return reinterpret_cast<WriterFn>(kWriterFunction)(segment, color, mask, trColor, trMask);
}

extern "C" bool __cdecl CS_WriterFallback(uint32_t segment, cIGZBuffer* color, cIGZBuffer* mask, cIGZBuffer* trColor, cIGZBuffer* trMask)
{
	if (gExportActive) {
		++gCaptured.writerCalls; // placeholder image after a failed render: ignored
		return true;
	}
	return reinterpret_cast<WriterFn>(kWriterFunction)(segment, color, mask, trColor, trMask);
}

typedef cIGZBuffer*(__cdecl* AverageFn)(cIGZBuffer** buffers);
static int32_t gAverageCopies = 0;

// Same result as 0x5DD180 given 4 identical pictures: new buffer (colour type 9, 32 bits) holding the
// RGB of `src` with the top byte cleared.
static cIGZBuffer* CopyLikeAverage(cIGZBuffer* src)
{
	const RectI* r = reinterpret_cast<const RectI*>(src->GetBufferArea());
	if (!r) { return nullptr; }
	const int32_t w = r->x1 - r->x0, h = r->y1 - r->y0;
	if (w <= 0 || h <= 0) { return nullptr; }
	void* factory = *reinterpret_cast<void**>(kBufferFactory);
	if (!factory) { return nullptr; }
	cIGZBuffer* dst = nullptr;
	typedef bool(__thiscall* CreateFn)(void*, cIGZBuffer**);
	if (!(*reinterpret_cast<CreateFn* const*>(factory))[3](factory, &dst) || !dst) { return nullptr; }
	if (!dst->Init(static_cast<uint32_t>(w), static_cast<uint32_t>(h), static_cast<cGZBufferColorType::eColorType>(9), 32)) {
		dst->Release();
		return nullptr;
	}
	bool ok = false;
	if (dst->Lock(0x8040)) {
		if (src->Lock(0x40)) {
			const uint8_t* s = reinterpret_cast<const uint8_t*>(src->GetColorSurfaceBits());
			uint8_t* d = reinterpret_cast<uint8_t*>(dst->GetColorSurfaceBits());
			const uint32_t ss = src->GetColorSurfaceStride(), ds = dst->GetColorSurfaceStride();
			if (s && d) {
				for (int32_t y = 0; y < h; ++y) {
					const uint32_t* sr = reinterpret_cast<const uint32_t*>(s + y * ss);
					uint32_t* dr = reinterpret_cast<uint32_t*>(d + y * ds);
					for (int32_t x = 0; x < w; ++x) { dr[x] = sr[x] & 0x00FFFFFF; }
				}
				ok = true;
			}
			src->Unlock(0x40);
		}
		dst->Unlock(0x8040);
	}
	if (!ok) { dst->Release(); return nullptr; }
	++gAverageCopies;
	return dst;
}

// Replaces the 4 "call 0x5DD180" of the thumbnail function.
extern "C" cIGZBuffer* __cdecl CS_Average(cIGZBuffer** buffers)
{
	if (!gExportActive) { return reinterpret_cast<AverageFn>(kAverageFunction)(buffers); }
	if (!buffers[0]) { return nullptr; }  // transport pictures: not rendered during our exports
	return CopyLikeAverage(buffers[0]);
}

// Replaces "call 0x7CD810" (thiscall, 1 argument: float[3] target): adds the tile offset.
extern "C" __declspec(naked) void CS_TargetStub(void)
{
	__asm {
		cmp byte ptr [gExportActive], 0
		je go
		mov eax, dword ptr [esp + 4]
		fld dword ptr [eax]
		fadd dword ptr [gTargetOffsetX]
		fstp dword ptr [eax]
		fld dword ptr [eax + 8]
		fadd dword ptr [gTargetOffsetZ]
		fstp dword ptr [eax + 8]
	go:
		jmp dword ptr [gSetTargetAddress]
	}
}

// memo33's region thumbnail fix, active during our renders only.
extern "C" __declspec(naked) void CS_TerrainRowsStub(void)
{
	__asm {
		cmp byte ptr [gExportActive], 0
		je store
		mov eax, 257
	store:
		mov dword ptr [edi + 0x90], eax
		jmp dword ptr [gTerrainContinueAddress]
	}
}

static void ApplyRenderPatches(int32_t zoomIndex, float magnification, int32_t rotation)
{
	// test18: push rotation ; push zoom (the game pushes 0 and 0: rotation 0, then the zoom we change)
	const uint8_t zoomPush[4] = { 0x6A, static_cast<uint8_t>(rotation & 3), 0x6A, static_cast<uint8_t>(zoomIndex) };
	WriteCode(kZoomPush, zoomPush, 4);
	WriteCode(kScalePush + 1, &magnification, 4);
	const uint32_t widthTable = reinterpret_cast<uint32_t>(&gWidthTable[0]);
	const uint32_t heightTable = reinterpret_cast<uint32_t>(&gHeightTable[0]);
	WriteCode(kWidthTableLoad + 3, &widthTable, 4);
	WriteCode(kHeightTableLoad + 3, &heightTable, 4);
	{	// a single pass, no jitter (1.0.0: the game's 4 jittered passes, Smoothing=1, removed: softer, 4 times slower)
		const uint32_t start = reinterpret_cast<uint32_t>(&gNoJitter[0]), end = start + 8;
		WriteCode(kJitterLoopStart + 4, &start, 4);
		WriteCode(kJitterLoopEnd + 1, &end, 4);
	}
	WriteRel32(kTransportPasses, 0xE9, kAfterTransportPasses, 5);
	SkipWaterOpaquePass(true);  // 0.9.28 test13: the water keeps its transparency near the shores
}

static void RestoreRenderPatches()
{
	WriteCode(kZoomPush, kZoomPushBytes, sizeof(kZoomPushBytes));
	WriteCode(kScalePush, kScalePushBytes, sizeof(kScalePushBytes));
	WriteCode(kWidthTableLoad, kWidthLoadBytes, sizeof(kWidthLoadBytes));
	WriteCode(kHeightTableLoad, kHeightLoadBytes, sizeof(kHeightLoadBytes));
	WriteCode(kJitterLoopStart, kJitterLoopStartBytes, sizeof(kJitterLoopStartBytes));
	WriteCode(kJitterLoopEnd, kJitterLoopEndBytes, sizeof(kJitterLoopEndBytes));
	WriteCode(kTransportPasses, kTransportPassesBytes, sizeof(kTransportPassesBytes));
	SkipWaterOpaquePass(false);
}

typedef bool(__cdecl* ThumbnailFn)(uint32_t segment);

// ------------------------------------------------------------------------
// Files
// ------------------------------------------------------------------------

static void GetExportRoot(char* out, size_t outSize)
{
	// "<...>\SimCity 4\Plugins\CityScope.dll" -> "<...>\SimCity 4\CityScope\"
	char path[600];
	GetPathNextToDll(path, sizeof(path), "");
	size_t n = StrLen(path);
	if (n > 0 && (path[n - 1] == '\\' || path[n - 1] == '/')) { path[--n] = '\0'; }
	while (n > 0 && path[n - 1] != '\\' && path[n - 1] != '/') { path[--n] = '\0'; }
	StrCopy(out, outSize, path);
	StrAppend(out, outSize, "CityScope\\");
	CreateDirectoryA(out, nullptr);
}

static void PngWrite(void* ctx, void* data, int size)
{
	DWORD written = 0;
	WriteFile(static_cast<HANDLE>(ctx), data, static_cast<DWORD>(size), &written, nullptr);
}

static bool WritePng(const char* path, int32_t w, int32_t h, const uint8_t* rgba)
{
	HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return false; }
	const int ok = CS_WritePngToFunc(PngWrite, f, w, h, rgba, w * 4);
	CloseHandle(f);
	return ok != 0;
}

static void WriteText(const char* path, const char* text)
{
	HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return; }
	DWORD written = 0;
	WriteFile(f, text, static_cast<DWORD>(StrLen(text)), &written, nullptr);
	CloseHandle(f);
}

// ------------------------------------------------------------------------
// The export
// ------------------------------------------------------------------------

struct Tile
{
	int32_t x, y;   // top-left in export pixels (relative to the projected city centre)
	int32_t w, h;
	uint32_t* argb;
};

static int32_t gRequestedZoom = 0; // cheat code: 1-based zoom, 0 = nothing requested
static int32_t gRequestedMap = 0;  // cheat code "CityScope map": zoom bits of the html maps to build
static int32_t gRequestedScope = -1;

static bool ContainsNoCase(const char* text, const char* word)
{
	for (; *text; ++text) {
		const char* a = text;
		const char* b = word;
		while (*a && *b && ((*a | 0x20) == (*b | 0x20))) { ++a; ++b; }
		if (!*b) { return true; }
	}
	return false;
}





struct ExportResult
{
	bool written;
	int32_t width, height;     // picture size
	int32_t centreX, centreY;  // pixel of the city centre (world altitude 0)
	int32_t cityTiles, tilePixels, pitchCentideg;
};

// Exports the open city to "<folder><baseName>.png" (and .txt when writeInfo).
// subX/subY (0..1): sub-pixel position given to the city centre, so that the pictures of a region all
// share the same pixel grid.
// toTiles: each rendered piece goes straight into the region tiles (Tiles::Composite), the city centre
// being at global pixel (originX + subX, originY + subY); nothing is assembled in memory.
// 0.9.20: width of the band along the city's edge photographed at zoom 4, in zoom 4 picture pixels at 100 % (across, down).
// 0 = the whole city. Auto: what the screen can show beyond a neighbour's edge, the largest camera limit of any city size
// and held zoom (zooms 5 and 6 in zoom 4 pixels: / 2, / 4), + 256 px.
// 0.9.23: html map at zoom 4. The cities whose zoom 4 layer is only a band are photographed whole first (zoom 4 only,
// traversal scope 4), then the map is assembled.
static bool gZoom4WholeRun = false;   // that traversal: no band
static int32_t gMapAfterTraversal = 0;  // zoom bits of the map to assemble once it is over
static bool gMapSecondPass = false;
// 0.9.24: "CityScope full": whole region, zoom 4 whole, every city at Resolution (LowResolution ignored), then the html maps
static bool gFullRun = false;
static int32_t gRequestedFull = 0;     // cheat code: zoom bits, started on idle
static bool gTraversalCancelled = false;  // the last traversal was stopped by Esc (FinishTraversal clears gCancel)
// 0.9.28: "CityScope thumbnails": every city of the region opened, saved by the game (which redraws its region thumbnail
// when it saves a city, with the player's current mods), then closed; no photo. The DLL itself writes nothing in the .sc4.
static bool gRequestedThumbs = false;   // cheat code, started on idle
static bool gThumbsRun = false;         // that traversal
static int32_t* gThumbsKeep = nullptr;  // per city: bits of the maps whose CityScope photos were current (renewed after the save)
static int32_t gThumbsStep = 0;         // in each city: 0 loader, 1 zoom 1, 2 save
static int32_t gThumbsPlayerZoom = -1;  // the zoom the city was saved with (put back before its save)
static int32_t gThumbsSaved = 0, gThumbsKept = 0;

// 0.9.26: night. The game's "Day and Night / Day Only / Night Only" choice is the first byte of its preferences
// (cISC4App::GetPreferences): read when a city opens and given to the city's 24-hour clock (View3DWin slot 56, 0x7ED184),
// written there by the game's own Day Only command (0x7F2B4B). At the end of the loading, the game lights the street lamps
// if the clock says night (0x6139D6), and they come and go with the clock's day/night messages (0xC9DA96E8 / E9). The
// cities a traversal opens are opened in Day Only: the clock never says night, nothing is lit, nothing can linger. The
// player's choice is put back when the traversal ends (and when the game quits). Nothing is saved by a traversal.
static int32_t gSavedTimeMode = -1;  // the player's choice while a traversal holds Day Only; -1 = not held
static bool gTimeModeWarned = false;
static const char* TimeModeName(int32_t m) { return m == 0 ? "day and night" : (m == 1 ? "day only" : (m == 2 ? "night only" : "?")); }
static uint8_t* TimeModePreference()
{
	cISC4App* app = GetApp();
	uint8_t* p = app ? reinterpret_cast<uint8_t*>(app->GetPreferences()) : nullptr;
	return (p && *p <= 2) ? p : nullptr;
}
static void ForceDayOnly(bool openCity = false)
{
	if (gSavedTimeMode >= 0) { return; }
	uint8_t* p = TimeModePreference();
	if (!p) {
		if (!gTimeModeWarned) { Log("Day only: the game's day/night setting was not found: cities opened as saved (lamps lit if saved at night)."); }
		gTimeModeWarned = true;
		return;
	}
	gSavedTimeMode = *p;
	if (*p != 1) {
		*p = 1;
		if (openCity) { Log("  the game's setting \"%s\" is put back before the chosen city opens.", TimeModeName(gSavedTimeMode)); }
		else { Log("Cities opened by day %s (the game's setting \"%s\" is put back at the end).", gThumbsRun ? "for their thumbnails" : "for the photos", TimeModeName(gSavedTimeMode)); }
	}
}
static void RestoreTimeMode()
{
	if (gSavedTimeMode < 0) { return; }
	uint8_t* p = TimeModePreference();
	if (p && *p != static_cast<uint8_t>(gSavedTimeMode)) {
		*p = static_cast<uint8_t>(gSavedTimeMode);
		Log("Day/night setting of the game put back: %s.", TimeModeName(gSavedTimeMode));
	}
	gSavedTimeMode = -1;
}
// 0.9.28: the game's sounds, as its own Audio Options window does it (exe 0x4F35F0, 0x4F2230). The player's settings are in
// the object at 0xB43CD8: +4 sound on (byte), +8 sound volume, +0xC music volume, +0x10 music on. Sound: the game's sound
// service (0x23CECBA0, IID 0x106077D2) slot 7 (category 0x2A5B69C0, volume, 0, 0, 0). Music: message 0xAA650860 (on,
// volume), sent by the game's function 0x4F20E0. Muted: both at 0; back: the player's values sent again, never changed.
static const uintptr_t kGameAudioSettings = 0xB43CD8, kGameSendMusicSettings = 0x4F20E0;
static const uint32_t kGameSoundServiceID = 0x23CECBA0, kGameSoundServiceIID = 0x106077D2, kGameSoundCategory = 0x2A5B69C0, kGameMusicMessage = 0xAA650860;
static bool SendGameSound(bool on)
{
	const uint8_t* s = *reinterpret_cast<const uint8_t* const*>(kGameAudioSettings);
	if (!s || !gFrameWork) { return false; }
	const bool soundOn = s[4] != 0;
	const int32_t soundVolume = *reinterpret_cast<const int32_t*>(s + 8), musicVolume = *reinterpret_cast<const int32_t*>(s + 0xC);
	const uint32_t musicOn = *reinterpret_cast<const uint32_t*>(s + 0x10);
	void* service = nullptr;
	if (gFrameWork->GetSystemService(kGameSoundServiceID, kGameSoundServiceIID, &service) && service) {
		void** vt = *reinterpret_cast<void***>(service);
		typedef bool(__thiscall* SetFn)(void*, uint32_t, int32_t, uint32_t, uint32_t, uint32_t);
		reinterpret_cast<SetFn>(vt[7])(service, kGameSoundCategory, on && soundOn ? soundVolume : 0, 0, 0, 0);
		typedef uint32_t(__thiscall* ReleaseFn)(void*);
		reinterpret_cast<ReleaseFn>(vt[2])(service);
	}
	typedef void(__cdecl* MusicFn)(uint32_t, uint32_t, int32_t);
	reinterpret_cast<MusicFn>(kGameSendMusicSettings)(kGameMusicMessage, on ? musicOn : 0u, musicVolume);
	Log(on ? "Game sound back as set by the player (sound %s, volume %d; music %s, volume %d)."
		: (gThumbsRun ? "Game sound off while the cities are opened (sound %s, volume %d; music %s, volume %d, put back at the end)."
			: "Game sound off for the photos (sound %s, volume %d; music %s, volume %d, put back at the end)."),
		soundOn ? "on" : "off", soundVolume, musicOn ? "on" : "off", musicVolume);
	return true;
}
static void MuteGameSound()
{
	if (!gMuteDuringPhotos || gMuted) { return; }
	gMuted = SendGameSound(false);
	if (!gMuted) { Log("Game sound: its settings were not found: sound left on."); }
}
static void RestoreGameSound()
{
	if (!gMuted) { return; }
	gMuted = false;
	SendGameSound(true);
}

// the open city's 24-hour clock (cISC424HourClock): visual time mode (slot 6) and night now (slot 28)
static bool CityClock(int32_t* mode, bool* night)
{
	cISC4App* app = GetApp();
	cISC4City* city = app ? app->GetCity() : nullptr;
	cISC424HourClock* clock = city ? city->Get24HourClock() : nullptr;
	if (!clock) { return false; }
	void** vt = *reinterpret_cast<void***>(clock);
	typedef int32_t(__thiscall* ModeFn)(void*);
	typedef bool(__thiscall* NightFn)(void*);
	if (mode) { *mode = reinterpret_cast<ModeFn>(vt[6])(clock); }
	if (night) { *night = reinterpret_cast<NightFn>(vt[28])(clock); }
	return true;
}
// test24: the lights of the buildings. Each building keeps its lights on or off in the .sc4 (cISC4BuildingOccupant slot 16:
// bit 0 of its byte +0x55): a city saved at night opens with its buildings lit. The game puts them out on two events only:
// the clock's day/night change (gradually, in Day and Night) or the player choosing Day Only in the city. Then the city's
// lot developer (cISC4City slot 79, vtable 0xAB1B98; its list of buildings, read from the .sc4, is a deque: start iterator
// at +0x64, end at +0x74, nodes of 0x80 bytes) calls 0x6CBE50(1), all at once (its message handler at 0x6CD9BE:
// "push eax / lea ecx,[edi-4] / call 0x6CBE50"), then posts kSC4MessagePostViewRefresh. A city opened directly in Day Only
// (the traversals) gets neither event: after it opens, the same call and the same message. Nothing is saved by a traversal.
static const uintptr_t kLotDeveloperVtable = 0xAB1B98;
static const uintptr_t kLotLightsSet = 0x6CBE50;          // thiscall(lot developer, int32_t mode): 2 = on, other = off
static const uintptr_t kLotLightsDayOnlyCall = 0x6CD9BE;
static const uint8_t kLotLightsDayOnlyBytes[5] = { 0x50, 0x8D, 0x4F, 0xFC, 0xE8 };
static const uint32_t kMsgPostViewRefresh = 0xA6B79621;   // kSC4MessagePostViewRefresh
static bool gLotLightsBroken = false;
// The buildings of the lot developer's list, and those lit; false if the list does not look as expected.
static bool CountLitBuildings(const uint8_t* lotDev, int32_t& all, int32_t& lit)
{
	all = lit = 0;
	const uint8_t* cur = *reinterpret_cast<const uint8_t* const*>(lotDev + 0x64);
	const uint8_t* last = *reinterpret_cast<const uint8_t* const*>(lotDev + 0x6C);
	const uint8_t* const* node = *reinterpret_cast<const uint8_t* const* const*>(lotDev + 0x70);
	const uint8_t* const end = *reinterpret_cast<const uint8_t* const*>(lotDev + 0x74);
	typedef uint32_t(__thiscall* LitFn)(void*);
	while (cur != end) {
		if (!cur || !node || all >= 1000000) { return false; }
		void* building = *reinterpret_cast<void* const*>(cur);
		if (building) {
			++all;
			if (reinterpret_cast<LitFn>((*reinterpret_cast<void***>(building))[16])(building) & 1) { ++lit; }
		}
		cur += 4;
		if (cur == last) { ++node; cur = *node; last = cur + 0x80; }  // as the game walks it (0x6CBEC1)
	}
	return true;
}
// After a city opens in a photo traversal: its lit buildings put out as the game does when Day Only is chosen. Writes the
// end of the clock line in out ("" if the lights could not be looked at).
static void PutOutBuildingLights(char* out)
{
	out[0] = 0;
	if (gLotLightsBroken) { return; }
	cISC4App* app = GetApp();
	cISC4City* city = app ? app->GetCity() : nullptr;
	uint8_t* lotDev = city ? reinterpret_cast<uint8_t*>(city->GetLotDeveloper()) : nullptr;
	if (!lotDev) { return; }
	const int32_t rel = *reinterpret_cast<const int32_t*>(kLotLightsDayOnlyCall + 5);
	int32_t all = 0, lit = 0;
	if (*reinterpret_cast<const uintptr_t*>(lotDev) != kLotDeveloperVtable || !BytesEqual(kLotLightsDayOnlyCall, kLotLightsDayOnlyBytes, 5)
		|| kLotLightsDayOnlyCall + 9 + static_cast<uintptr_t>(rel) != kLotLightsSet || !CountLitBuildings(lotDev, all, lit)) {
		gLotLightsBroken = true;
		Log("Building lights: the game's code is not as expected (another plugin?): cities photographed with their lights as saved.");
		return;
	}
	if (lit == 0) { wsprintfA(out, "; building lights: none on (%d buildings)", all); return; }
	reinterpret_cast<void(__thiscall*)(void*, int32_t)>(kLotLightsSet)(lotDev, 1);
	int32_t after = 0, still = 0;
	CountLitBuildings(lotDev, after, still);
	cIGZMessage2Standard* msg = nullptr;  // the view refreshed, as the game does after it
	if (gCOM && gMS2 && gCOM->GetClassObject(GZCLSID_cRZMessage2Standard, GZIID_cIGZMessage2Standard, reinterpret_cast<void**>(&msg)) && msg) {
		msg->SetType(kMsgPostViewRefresh);
		gMS2->MessagePost(msg, false);
		msg->Release();
	}
	if (still) { wsprintfA(out, "; building lights: %d of %d on, %d still on after putting them out", lit, all, still); }
	else { wsprintfA(out, "; building lights: %d of %d on, put out", lit, all); }
}
// 1.1.0: the open city set to Day Only where it is, for its photo before leaving, as the cities of a traversal are
// opened (it has just been saved, and is left without being saved again: nothing done here is kept). As the game's own Day Only command does it
// (exe 0x7F2B4B): the clock's day/night notifications on (slot 29), its visual time mode "day only" (slot 5, 0x445780:
// visual time 12:00). The game then does the rest from its messages: the clock tells the lot developer (0x44778234:
// buildings put out at once) and the view (0x44778233: its lighting set to the hour, 0x7E6E40), whose lighting manager,
// turning to day, posts "end of night" 0xC9DA96E8 (0x7D9F0F): street lamps put out at once (0x613950), vehicles, night
// props in 8 batches on the animation ticks (0x6F0EC0). Only setting the light of the photos at noon is not enough: the
// game's photo function puts the real hour back after leaving photo mode (0x5DE884, 0x5DE895), at night its lighting
// then posts "night" again after every photo.
static bool SetCityDayOnly()
{
	cISC4App* app = GetApp();
	cISC4City* city = app ? app->GetCity() : nullptr;
	cISC424HourClock* clock = city ? city->Get24HourClock() : nullptr;
	if (!clock) { return false; }
	ForceDayOnly(true);  // the game's preference, as its command writes it (the player's put back by FinishTraversal)
	void** vt = *reinterpret_cast<void***>(clock);
	reinterpret_cast<void(__thiscall*)(void*, bool)>(vt[29])(clock, true);   // EnableDayNightTransitionNotifications
	reinterpret_cast<void(__thiscall*)(void*, int32_t)>(vt[5])(clock, 1);    // SetVisualTimeMode(day only)
	return true;
}
// The light the game's lighting manager last told the game about (+0x98 kept at +0xB0, even in photo mode): day when its
// red is at least the game's own threshold [0xB0DC70] (0.8), the one that decides "end of night" / "night".
static const uintptr_t kLightingNightThreshold = 0xB0DC70;
static bool LightingSaysDay(int32_t* redPercent)
{
	uint8_t* lm = LightingManager();
	if (!lm) { if (redPercent) { *redPercent = -1; } return false; }
	const float red = *reinterpret_cast<const float*>(lm + 0xB0);
	if (redPercent) { *redPercent = static_cast<int32_t>(red * 100.0f + 0.5f); }
	return red >= *reinterpret_cast<const float*>(kLightingNightThreshold);
}
// The night props of the open city: the game turns them to day in batches after "end of night"; its 0x6F10E0(false)
// sets them all at once and ends that transition, as it does when a city opens (call checked at 0x6F5059: "push 0 /
// call 0x6F10E0"). They belong to the city's prop developer (1.1.0: cISC4City slot 41 GetPropDeveloper, the city's
// [+0x14C], made with the interface 0xE9A1F4B6 at exe 0x45AC3D; not slot 35, the prop manager [+0x130], another
// object: "not as expected"): vtable 0xAB29F8, its props from +0xA20 to +0xA24.
// Returns the number of props, -1 if the game's code is not as expected, -2 without a prop developer.
static const uintptr_t kPropDeveloperVtable = 0xAB29F8;
static const uintptr_t kPropsNightSet = 0x6F10E0;  // thiscall(prop developer, bool night)
static const uintptr_t kPropsDayCall = 0x6F5059;
static int32_t PutOutNightProps()
{
	cISC4App* app = GetApp();
	cISC4City* city = app ? app->GetCity() : nullptr;
	uint8_t* pm = city ? reinterpret_cast<uint8_t*>(city->GetPropDeveloper()) : nullptr;
	if (!pm) { return -2; }
	const uint8_t* call = reinterpret_cast<const uint8_t*>(kPropsDayCall);
	if (*reinterpret_cast<const uintptr_t*>(pm) != kPropDeveloperVtable || call[0] != 0x6A || call[1] != 0x00 || !IsCallTo(kPropsDayCall + 2, kPropsNightSet)) { return -1; }
	const uint8_t* first = *reinterpret_cast<uint8_t* const*>(pm + 0xA20);
	const uint8_t* end = *reinterpret_cast<uint8_t* const*>(pm + 0xA24);
	const int32_t count = end > first ? static_cast<int32_t>((end - first) / 4) : 0;
	reinterpret_cast<void(__thiscall*)(void*, bool)>(kPropsNightSet)(pm, false);
	return count;
}

static void Zoom4Band(int32_t& bx, int32_t& by)
{
	bx = by = 0;
	if (gZoom4Border == 0 || gZoom4WholeRun) { return; }
	if (gZoom4Border > 0) { bx = by = gZoom4Border; return; }
	int32_t mx = 0, my = 0;
	bool held = false;
	for (int32_t z = 0; z < 3; ++z) {
		if (!(gCameraZooms & (1u << (z + 3))) || (z > 0 && !gZoom5FromZoom4)) { continue; }
		held = true;
		for (int32_t k = 0; k < 3; ++k) {
			const int32_t* l = gCameraLimit[z][k];
			const int32_t h = ((l[0] > l[2] ? l[0] : l[2]) + (1 << z) - 1) >> z, v = ((l[1] > l[3] ? l[1] : l[3]) + (1 << z) - 1) >> z;
			if (h > mx) { mx = h; }
			if (v > my) { my = v; }
		}
	}
	if (!held || (gCameraZooms & (1u << 3)) == 0) { return; }  // the camera free at zoom 4: the whole city
	bx = mx + 256;
	by = my + 256;
}

static int32_t gExportSkipped = 0;  // pieces left out by the zoom 4 band in the last export

static bool RunExport(int32_t zoom, const char* folder, const char* baseName, bool writeInfo, ExportResult* result,
	float subX = 0.0f, float subY = 0.0f, bool toTiles = false, int32_t originX = 0, int32_t originY = 0, int32_t renderResolution = 0,
	int32_t rotation = 0)
{
	// renderResolution (toTiles only): this city's own resolution (lower than the map's for a city with no connection);
	// its layer stays at that resolution, enlarged only when it is shown
	const int32_t renderRes = renderResolution > 0 && toTiles ? renderResolution : gResolution;
	const bool upscale = false;
	const float renderSubX = subX, renderSubY = subY;
	ExportResult dummy;
	ExportResult& res = result ? *result : dummy;
	memset(&res, 0, sizeof(res));
	const int64_t start = [] { int64_t t = 0; QueryPerformanceCounter(&t); return t; }();
	if (rotation == 0) { Log("=== Export requested at zoom %d ===", zoom); }
	else { Log("=== Export requested at zoom %d, rotation %d ===", zoom, rotation + 1); }
	if (!gReady) { Log("Export impossible: the plugin is not active (see the start of the log)."); return false; }
	if (zoom < 1 || zoom > kMaxZoom) { Log("Zoom %d not available in this version (zooms 1 to %d only).", zoom, kMaxZoom); return false; }

	cISC4App* app = GetApp();
	cISC4City* city = app ? app->GetCity() : nullptr;
	if (!city) { Log("No city loaded."); return false; }

	const uint8_t* view = *reinterpret_cast<uint8_t* const*>(kViewGlobal);
	if (!view) { Log("3D view not found."); return false; }
	const int32_t screenW = *reinterpret_cast<const int32_t*>(view + 0x28);
	const int32_t screenH = *reinterpret_cast<const int32_t*>(view + 0x2C);
	if (screenW < 640 || screenH < 480 || screenW > 16384 || screenH > 16384) {
		Log("Invalid or too small display size: %d x %d.", screenW, screenH);
		return false;
	}

	const int32_t zoomIndex = zoom - 1;
	const float magnification = static_cast<float>(renderRes) / 100.0f;
	const float tilePixels = static_cast<float>(reinterpret_cast<const int32_t*>(kZoomPixelTable)[zoomIndex]) * magnification;
	const float pitch = reinterpret_cast<const float*>(kZoomPitchTable)[zoomIndex];
	float yawCos = 0, yawSin = 0;
	YawCosSin(rotation, yawCos, yawSin);  // test18: the view rotation of the photo
	const float cityTiles = city->SizeX() / 16.0f;
	const float sinPitch = Sin(pitch);

	// Screen vectors of one city tile (16 m) along world X and Z (a square city keeps the same outline on the screen in
	// every rotation: same frame, same pieces).
	const float edge = tilePixels / (AbsF(yawCos) + AbsF(yawSin));
	float ax = edge * yawCos, ay = edge * yawSin * sinPitch;
	float bx = -edge * yawSin, by = edge * yawCos * sinPitch;
	const float signX = 1.0f;
	const float det = ax * by - ay * bx;

	// Capture frame: as large as the screen, minus a margin.
	const int32_t frameW = (screenW - 16) & ~1;           // = t1 + 2
	const int32_t t1 = frameW - 2;
	const int32_t left = screenW / 2 - t1 / 2 - 1;
	const int32_t frameH = screenH - 8;                   // capture rows 0 .. frameH-1
	const int32_t t2 = frameH - screenH / 2;
	for (int i = 0; i < 3; ++i) { gWidthTable[i] = static_cast<uint32_t>(t1); gHeightTable[i] = static_cast<uint32_t>(t2); }

	const int32_t halfW = RoundToInt(cityTiles * tilePixels / 2.0f) + 4;
	const int32_t bottom = RoundToInt(cityTiles * tilePixels * sinPitch / 2.0f) + 8;
	const int32_t diamondTop = -RoundToInt(cityTiles * tilePixels * sinPitch / 2.0f);
	const int32_t columns = CeilDiv(2 * halfW, frameW);
	const int32_t maxRows = 64;

	Log("City of %d tiles, zoom %d (index %d), %d px per tile, pitch %d/100 deg, screen %d x %d",
		RoundToInt(cityTiles), zoom, zoomIndex, RoundToInt(tilePixels), RoundToInt(pitch * 18000.0f / kPi), screenW, screenH);
	Log("Capture frame %d x %d (t1 %d, t2 %d), %d columns, exported width %d", frameW, frameH, t1, t2, columns, columns * frameW);

	// 0.9.20: zoom 4 photographed along the edge only. A piece is left out when its frame lies inside the city outline
	// (at the usual land altitude, as the neighbours are shown) shrunk by the band: it can never be seen (the city itself is
	// drawn by the game, a neighbour shows only the band along its edge).
	float bandN[4][3];
	bool band = false;
	int32_t bandX = 0, bandY = 0;
	gExportSkipped = 0;
	if (toTiles && zoom == 4) {
		Zoom4Band(bandX, bandY);
		if (bandX > 0 && bandY > 0) {
			band = true;
			const float sbx = static_cast<float>(bandX) * magnification, sby = static_cast<float>(bandY) * magnification;
			const float run = static_cast<float>(gNeighbourTerrain) * Cos(pitch) / sinPitch;  // metres
			const float shX = -run * yawSin / 16.0f, shZ = -run * yawCos / 16.0f;         // in city tiles
			const float h = cityTiles / 2.0f, cx[4] = { -h, h, h, -h }, cz[4] = { -h, -h, h, h };
			float px[4], py[4], mx = 0, my = 0;
			for (int i = 0; i < 4; ++i) {
				const float tX = cx[i] + shX, tZ = cz[i] + shZ;
				px[i] = tX * ax + tZ * bx;
				py[i] = tX * ay + tZ * by;
				mx += px[i] * 0.25f; my += py[i] * 0.25f;
			}
			for (int i = 0; i < 4; ++i) {	// outward normal, shrunk by the band: n.p <= d - (|nx| band x + |ny| band y)
				const int j = (i + 1) & 3;
				float nx = py[j] - py[i], ny = px[i] - px[j], d = nx * px[i] + ny * py[i];
				if (nx * mx + ny * my > d) { nx = -nx; ny = -ny; d = -d; }
				bandN[i][0] = nx; bandN[i][1] = ny; bandN[i][2] = d - ((nx < 0 ? -nx : nx) * sbx + (ny < 0 ? -ny : ny) * sby);
			}
		}
	}

	Tile* tiles = static_cast<Tile*>(MemAlloc(sizeof(Tile) * columns * maxRows));
	if (!tiles) { Log("Out of memory."); return false; }
	int32_t tileCount = 0, failures = 0, piecesWithContent = 0;

	gCaptured.writerCalls = 0;
	ApplyRenderPatches(zoomIndex, magnification, rotation);
	gExportActive = true;

	int32_t rowsDone = 0;
	for (int32_t row = 0; row < maxRows; ++row) {
		const int32_t rowTop = bottom - (row + 1) * frameH;
		bool rowHasContent = false;
		for (int32_t col = 0; col < columns; ++col) {
			const int32_t captureLeft = -halfW + col * frameW;
			if (band) {	// 0.9.20: frame entirely inside the shrunk outline: never seen
				bool inside = true;
				for (int i = 0; i < 4 && inside; ++i) {
					for (int k = 0; k < 4 && inside; ++k) {
						const float qx = static_cast<float>(captureLeft + ((k & 1) ? frameW : 0)), qy = static_cast<float>(rowTop + ((k & 2) ? frameH : 0));
						inside = bandN[i][0] * qx + bandN[i][1] * qy <= bandN[i][2];
					}
				}
				if (inside) { ++gExportSkipped; rowHasContent = true; continue; }
			}
			// export point that must appear at the screen centre
			const float ox = static_cast<float>(captureLeft - left + screenW / 2) - renderSubX;
			const float oy = static_cast<float>(rowTop + screenH / 2) - renderSubY;
			const float dX = (ox * by - oy * bx) / det;  // in city tiles
			const float dZ = (ax * oy - ay * ox) / det;
			gTargetOffsetX = signX * dX * 16.0f;
			gTargetOffsetZ = signX * dZ * 16.0f;

			MemFree(gCaptured.argb);
			gCaptured.argb = nullptr;
			gCaptured.width = gCaptured.height = 0;
			bool ok = reinterpret_cast<ThumbnailFn>(kThumbnailFunction)(0);
			if (!ok || !gCaptured.argb) {
				ok = reinterpret_cast<ThumbnailFn>(kThumbnailFunction)(0); // one retry
			}
			if (!ok || !gCaptured.argb) {
				++failures;
				Log("    piece (%d, %d): render failed", col, row);
				continue;
			}
			Tile& t = tiles[tileCount++];
			t.w = gCaptured.width;
			t.h = gCaptured.height;
			t.x = captureLeft;
			t.y = rowTop + frameH - t.h; // bottom-anchored
			t.argb = gCaptured.argb;
			gCaptured.argb = nullptr;
			bool pieceHasContent = false;
			for (int32_t i = 0; i < t.w * t.h && !pieceHasContent; ++i) { pieceHasContent = (t.argb[i] >> 24) != 0; }
			rowHasContent |= pieceHasContent;
			if (pieceHasContent) { ++piecesWithContent; }
			if (toTiles && !upscale) {
				if (pieceHasContent) { Tiles::Composite(originX + t.x, originY + t.y, t.w, t.h, t.argb); }
				MemFree(t.argb);
				t.argb = nullptr;
			}
			else if (toTiles && !pieceHasContent) {
				MemFree(t.argb);
				t.argb = nullptr;
			}
		}
		rowsDone = row + 1;
		if (!rowHasContent && rowTop < diamondTop) { break; }
	}

	gExportActive = false;
	RestoreRenderPatches();
	gTargetOffsetX = gTargetOffsetZ = 0.0f;

	if (toTiles) {
		if (renderRes != gResolution) { Log("    rendered at %d %% (low resolution, enlarged only when shown)", renderRes); }
		for (int32_t i = 0; i < tileCount; ++i) { MemFree(tiles[i].argb); }
		MemFree(tiles);
		res.written = piecesWithContent > 0;
		res.cityTiles = RoundToInt(cityTiles);
		res.tilePixels = RoundToInt(tilePixels);
		res.pitchCentideg = RoundToInt(pitch * 18000.0f / kPi);
		int64_t tEnd = 0, tFreq = 0;
		QueryPerformanceCounter(&tEnd);
		QueryPerformanceFrequency(&tFreq);
		if (band) {
			Log("    zoom 4 along the edge only (band %d x %d px): %d of %d pieces photographed", bandX, bandY, tileCount + failures, tileCount + failures + gExportSkipped);
		}
		Log("=== Export done: %d pieces (%d not empty), %d failure(s), %d rows, %d ms ===",
			tileCount, piecesWithContent, failures, rowsDone,
			static_cast<int32_t>(static_cast<double>(tEnd - start) * 1000.0 / static_cast<double>(tFreq)));
		return res.written;
	}

	// Assemble.
	int32_t minY = 0x7FFFFFFF;
	for (int32_t i = 0; i < tileCount; ++i) { if (tiles[i].y < minY) { minY = tiles[i].y; } }
	const int32_t outW = columns * frameW;
	const int32_t outH = bottom - minY;
	char path[800], info[2048];
	bool written = false;
	if (tileCount > 0 && outW > 0 && outH > 0) {
		uint8_t* rgba = static_cast<uint8_t*>(MemAlloc(static_cast<size_t>(outW) * outH * 4));
		if (rgba) {
			for (int32_t i = 0; i < tileCount; ++i) {
				const Tile& t = tiles[i];
				for (int32_t y = 0; y < t.h; ++y) {
					const int32_t cy = t.y - minY + y;
					if (cy < 0 || cy >= outH) { continue; }
					for (int32_t x = 0; x < t.w; ++x) {
						const int32_t cx = t.x + halfW + x;
						if (cx < 0 || cx >= outW) { continue; }
						const uint32_t c = t.argb[y * t.w + x];
						if ((c >> 24) == 0) { continue; }
						uint8_t* d = rgba + (static_cast<size_t>(cy) * outW + cx) * 4;
						d[0] = static_cast<uint8_t>(c >> 16); d[1] = static_cast<uint8_t>(c >> 8); d[2] = static_cast<uint8_t>(c); d[3] = static_cast<uint8_t>(c >> 24);
					}
				}
			}
			// crop to the visible content (the centre coordinates are adjusted accordingly)
			int32_t bx0 = outW, by0 = outH, bx1 = -1, by1 = -1;
			for (int32_t y = 0; y < outH; ++y) {
				for (int32_t x = 0; x < outW; ++x) {
					if (rgba[(static_cast<size_t>(y) * outW + x) * 4 + 3] != 0) {
						if (x < bx0) { bx0 = x; } if (x > bx1) { bx1 = x; }
						if (y < by0) { by0 = y; } if (y > by1) { by1 = y; }
					}
				}
			}
			int32_t cropW = outW, cropH = outH, centreX = halfW, centreY = -minY;
			if (bx1 >= bx0 && by1 >= by0) {
				cropW = bx1 - bx0 + 1;
				cropH = by1 - by0 + 1;
				for (int32_t y = 0; y < cropH; ++y) {
					memmove(rgba + static_cast<size_t>(y) * cropW * 4, rgba + (static_cast<size_t>(y + by0) * outW + bx0) * 4, static_cast<size_t>(cropW) * 4);
				}
				centreX -= bx0;
				centreY -= by0;
			}
			StrCopy(path, sizeof(path), folder); StrAppend(path, sizeof(path), baseName); StrAppend(path, sizeof(path), ".png");
			written = WritePng(path, cropW, cropH, rgba);
			Log("Image %s: %d x %d -> %s", written ? "written" : "NOT written", cropW, cropH, path);
			res.written = written;
			res.width = cropW; res.height = cropH;
			res.centreX = centreX; res.centreY = centreY;
			res.cityTiles = RoundToInt(cityTiles); res.tilePixels = RoundToInt(tilePixels);
			res.pitchCentideg = RoundToInt(pitch * 18000.0f / kPi);
			wsprintfA(info,
				"CityScope %s\r\nzoom=%d\r\nzoomIndex=%d\r\ncityTiles=%d\r\ntilePixels=%d\r\npitch_centideg=%d\r\n"
				"imageWidth=%d\r\nimageHeight=%d\r\ncentreX=%d\r\ncentreY=%d\r\nscreen=%dx%d\r\nframe=%dx%d\r\ntiles=%d\r\n",
				PLUGIN_VERSION, zoom, zoomIndex, RoundToInt(cityTiles), RoundToInt(tilePixels), RoundToInt(pitch * 18000.0f / kPi),
				cropW, cropH, centreX, centreY, screenW, screenH, frameW, frameH, tileCount);
			StrCopy(path, sizeof(path), folder); StrAppend(path, sizeof(path), baseName); StrAppend(path, sizeof(path), ".txt");
			if (writeInfo) { WriteText(path, info); }
			MemFree(rgba);
		}
		else {
			Log("Out of memory to assemble %d x %d.", outW, outH);
		}
	}
	for (int32_t i = 0; i < tileCount; ++i) { MemFree(tiles[i].argb); }
	MemFree(tiles);

	int64_t end = 0, freq = 0;
	QueryPerformanceCounter(&end);
	QueryPerformanceFrequency(&freq);
	const int32_t ms = static_cast<int32_t>(static_cast<double>(end - start) * 1000.0 / static_cast<double>(freq));
	Log("=== Export done: %d pieces, %d failure(s), %d rows, %d write calls intercepted, %d ms ===",
		tileCount, failures, rowsDone, gCaptured.writerCalls, ms);
	return written;
}

// Single export of the open city (cheat code typed in a city): "<SimCity 4>\CityScope\City_<date>_zoomN.png"
static void RunSingleExport(int32_t zoom)
{
	char folder[600];
	GetExportRoot(folder, sizeof(folder));
	SYSTEMTIME_ st;
	GetLocalTime(&st);
	char name[96];
	wsprintfA(name, "City_%04u%02u%02u_%02u%02u%02u_zoom%d_res%d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, zoom, gResolution);
	RunExport(zoom, folder, name, true, nullptr);
}

// ------------------------------------------------------------------------
// Region traversal (step 2)
// ------------------------------------------------------------------------

struct RegionCity
{
	int32_t x, z, size;     // region grid position and size in region units (1, 2 or 4)
	bool established;
	int32_t connections;    // with the neighbours (roads, rails, pipes, power...), as listed by this city
	int32_t linkedX, linkedZ, linkedBy;  // 0.9.11: cities whose connections end here (the game lists a connection
	                                     // only in the city that built it); linkedBy = how many, the first one's position
	bool render;            // to export in this traversal
	int32_t need;           // 0.9.24: bits of the maps (index in gMapZooms) to photograph; only these zooms are redone
	bool exported;
	bool fileOk;            // save file found, time below valid
	uint32_t fileTime[2], fileSize;
	ExportResult picture;
	char name[96];
	char path[264];         // save file
};


// 1.1.0: position of a city of the region. The game's cISC4RegionalCity::GetPosition (0x4ABA70) writes x and z but does
// not set al: the bool it returns is the low byte of z, false on the northernmost row (z = 0), where the open city was
// then "unknown" (no neighbours shown, no photo of the open city, not remembered as the last city played). Its return
// value is not used: the position is read from what it wrote (both start out of range).
static bool RegionalCityPosition(cISC4RegionalCity* rc, int32_t& x, int32_t& z)
{
	if (!rc) { return false; }
	int32_t px = -0x40000000, pz = -0x40000000;
	rc->GetPosition(px, pz);
	if (px < 0 || pz < 0 || px > 0xFFFF || pz > 0xFFFF) { return false; }
	x = px;
	z = pz;
	return true;
}

// Connections of a city with its neighbours (cISC4RegionalCity::GetAllConnections into an SC4List: one pointer to a
// root node {next, prev, value} made with the game's allocator). The values are not ours to release.
static int32_t CountConnections(cISC4RegionalCity* rc, int32_t* otherSide = nullptr, int32_t otherCap = 0, int32_t* otherCount = nullptr)
{
	struct Node { Node* next; Node* prev; void* value; };
	cIGZUnknown* allocator = nullptr;
	if (!rc || !gFrameWork->GetSystemService(kAllocatorServiceID, kAllocatorIID, reinterpret_cast<void**>(&allocator)) || !allocator) { return 0; }
	typedef void* (__thiscall* AllocateFn)(void*, uint32_t);
	typedef bool (__thiscall* DeallocateFn)(void*, void*);
	AllocateFn allocate = (*reinterpret_cast<AllocateFn* const*>(allocator))[3];
	DeallocateFn deallocate = (*reinterpret_cast<DeallocateFn* const*>(allocator))[4];
	int32_t count = 0;
	Node* root = static_cast<Node*>(allocate(allocator, sizeof(Node)));
	if (root) {
		root->next = root->prev = root;
		root->value = nullptr;
		struct { Node* root; } list = { root };
		rc->GetAllConnections(*reinterpret_cast<SC4List<cISC4NeighborConnection*>*>(&list));
		Node* n = list.root->next;
		while (n && n != list.root && count < 100000) {
			Node* next = n->next;
			++count;
			// cISC4NeighborConnection slot 9: GetCityOnOtherSideOfConnection
			typedef cISC4RegionalCity* (__thiscall* OtherSideFn)(void*);
			cISC4RegionalCity* other = (otherSide && otherCount && n->value)
				? (*reinterpret_cast<OtherSideFn* const*>(n->value))[9](n->value) : nullptr;
			int32_t ox = 0, oz = 0;
			if (other && other != rc && RegionalCityPosition(other, ox, oz) && *otherCount < otherCap) {
				otherSide[*otherCount * 2] = ox;
				otherSide[*otherCount * 2 + 1] = oz;
				++*otherCount;
			}
			deallocate(allocator, n);
			n = next;
		}
		deallocate(allocator, list.root);
	}
	allocator->Release();
	return count;
}

enum class Traversal { Idle, LoadPending, InCity, Returning, Finalizing };

static char* ReadTextFile(const char* path);
// Resolution of a city's layer in a map folder: 0 = no layer, else resolution.txt (layers before 0.9.3: the map's).
static int32_t StoredLayerResolution(const char* folder, int32_t x, int32_t z)
{
	char path[760];
	wsprintfA(path, "%slayers\\%d_%d", folder, x, z);
	if (GetFileAttributesA(path) == 0xFFFFFFFF) { return 0; }
	StrAppend(path, sizeof(path), "\\resolution.txt");
	int32_t r = 0;
	if (char* text = ReadTextFile(path)) {
		for (const char* p = text; *p >= '0' && *p <= '9'; ++p) { r = r * 10 + (*p - '0'); }
		MemFree(text);
	}
	return (r >= 10 && r <= 100) ? r : gResolution;
}

// 0.9.20: band of the city's zoom 4 layer, "<map folder>borders\<x>_<z>.txt" = "across down" (zoom 4 px at 100 %);
// no file = the whole city (layers before 0.9.20, or Zoom4Border=0).
static void BorderPath(char* path, size_t cap, const char* folder, int32_t x, int32_t z)
{
	StrCopy(path, cap, folder);
	StrAppend(path, cap, "borders");
	CreateDirectoryA(path, nullptr);
	char leaf[32];
	wsprintfA(leaf, "\\%d_%d.txt", x, z);
	StrAppend(path, cap, leaf);
}
static void SaveBorder(const char* folder, int32_t x, int32_t z)
{
	int32_t bx = 0, by = 0;
	Zoom4Band(bx, by);
	char path[760];
	BorderPath(path, sizeof(path), folder, x, z);
	if (bx <= 0 || by <= 0) { DeleteFileA(path); return; }
	char text[32];
	wsprintfA(text, "%d %d", bx, by);
	WriteText(path, text);
}
// 0.9.23: the city's zoom 4 layer is only a band (not the whole city)
static bool HasBorder(const char* folder, int32_t x, int32_t z)
{
	char path[760];
	BorderPath(path, sizeof(path), folder, x, z);
	return GetFileAttributesA(path) != 0xFFFFFFFF;
}

// true when the city's zoom 4 layer is only a band narrower than what the current camera limits need
static bool BorderTooNarrow(const char* folder, int32_t x, int32_t z)
{
	char path[760];
	BorderPath(path, sizeof(path), folder, x, z);
	char* text = ReadTextFile(path);
	if (!text) { return false; }  // the whole city
	int32_t v[2] = { 0, 0 }, n = 0;
	for (const char* p = text; *p && n < 2;) {
		while (*p && (*p < '0' || *p > '9')) { ++p; }
		if (!*p) { break; }
		while (*p >= '0' && *p <= '9') { v[n] = v[n] * 10 + (*p - '0'); ++p; }
		++n;
	}
	MemFree(text);
	int32_t bx = 0, by = 0;
	Zoom4Band(bx, by);
	if (bx <= 0 || by <= 0) { return true; }  // the whole city is needed now
	return v[0] < bx || v[1] < by;
}

static int32_t CityResolution(const RegionCity& c)
{
	// 0.9.4: any connection -> full resolution; 0.9.11: also the connections that other cities built towards this one
	// 0.9.24: "CityScope full": every city at full resolution (a finer layer is then kept by the next traversals)
	if (gFullRun) { return gResolution; }
	return gResolutionLow > 0 && c.connections == 0 && c.linkedBy == 0 ? gResolutionLow : gResolution;
}

// ---- measures (log only): how long the game takes to load a city, the pauses, the return to the region ----
static uint32_t gMeasureLoadTick = 0, gMeasureReturnTick = 0;


// ---- the game's background loader (models of buildings, trees... created a few per frame after LoadCity) ----------
// View3DWin +0xF8: owner (vtable 0xA8EDF8), +0xB8 enabled (pref backgroundLoader), +0xBC: loader (vtable 0xA8ED5C):
//   +0x14 state (2 = everything loaded), +0x74 list of commands (empty: next == itself), +0xC0 spiral over the cells
//   (0 not started, 1 running, 2 done), +0xC8/+0xCC items being loaded (8 bytes each), +0x184 speed.
struct LoaderState { bool found; int32_t state, spiral, pending; bool commands; };

static void* GetView3D()
{
	cISC4App* app = GetApp();
	void* main = app ? app->GetMainWindow() : nullptr;
	typedef void* (__thiscall* ChildFn)(void*, uint32_t);
	typedef bool (__thiscall* QIFn)(void*, uint32_t, void**);
	void* sc4 = main ? (*reinterpret_cast<ChildFn* const*>(main))[34](main, 0x6104489A) : nullptr;
	void* win = sc4 ? (*reinterpret_cast<ChildFn* const*>(sc4))[34](sc4, 0x9A47B417) : nullptr;
	void* view = nullptr;
	if (!win || !(*reinterpret_cast<QIFn* const*>(win))[0](win, 0xFA47B3F9, &view) || !view) { return nullptr; }
	typedef uint32_t (__thiscall* ReleaseFn)(void*);
	(*reinterpret_cast<ReleaseFn* const*>(view))[2](view);  // the window keeps it
	return view;
}

static LoaderState ReadLoader()
{
	LoaderState l = { false, 0, 0, 0, false };
	const uint8_t* view = static_cast<const uint8_t*>(GetView3D());
	const uint8_t* owner = view ? *reinterpret_cast<const uint8_t* const*>(view + 0xF8) : nullptr;
	if (!owner || *reinterpret_cast<const uint32_t*>(owner) != 0xA8EDF8) { return l; }
	const uint8_t* loader = *reinterpret_cast<const uint8_t* const*>(owner + 0xBC);
	if (!loader || *reinterpret_cast<const uint32_t*>(loader) != 0xA8ED5C) { return l; }
	l.found = true;
	l.state = *reinterpret_cast<const int32_t*>(loader + 0x14);
	l.spiral = loader[0xC0];
	const uintptr_t b = *reinterpret_cast<const uintptr_t*>(loader + 0xC8), e = *reinterpret_cast<const uintptr_t*>(loader + 0xCC);
	l.pending = e >= b ? static_cast<int32_t>((e - b) / 8) : -1;
	const uint8_t* const* head = *reinterpret_cast<const uint8_t* const* const*>(loader + 0x74);
	l.commands = head && *head != reinterpret_cast<const uint8_t*>(head);
	return l;
}

static bool LoaderDone(const LoaderState& l) { return l.found && l.state == 2 && l.pending == 0 && !l.commands; }

// Zoom index (0 = zoom 1) of the game's view: camera control of the renderer (cSC43DRender* at 0xB43DD0, +0x8C), +0x108.
static int32_t ViewZoomIndex()
{
	const uint8_t* renderer = *reinterpret_cast<const uint8_t* const*>(0xB43DD0);
	const uint8_t* camera = renderer ? *reinterpret_cast<const uint8_t* const*>(renderer + 0x8C) : nullptr;
	return camera ? *reinterpret_cast<const int32_t*>(camera + 0x108) : -1;
}

// cISC4View3DWin::SetZoom (slot 8, zoom index clamped by the game to its limits).
static bool SetViewZoom(int32_t index)
{
	void* view = GetView3D();
	if (!view || index < 0) { return false; }
	typedef int32_t (__thiscall* SetZoomFn)(void*, int32_t);
	(*reinterpret_cast<SetZoomFn* const*>(view))[8](view, index);
	return true;
}

// test18: view rotation of the game (camera control +0x10C, 0 = the default view) and cISC4View3DWin::SetRotation (slot 14,
// 0x7E61D0 -> renderer slot 38 -> camera 0x7CD540: the game's own rotation, the loader told that the view changed).
static int32_t ViewRotation()
{
	const uint8_t* renderer = *reinterpret_cast<const uint8_t* const*>(0xB43DD0);
	const uint8_t* camera = renderer ? *reinterpret_cast<const uint8_t* const*>(renderer + 0x8C) : nullptr;
	return camera ? *reinterpret_cast<const int32_t*>(camera + 0x10C) : -1;
}
static bool SetViewRotation(int32_t rotation)
{
	void* view = GetView3D();
	if (!view || rotation < 0 || rotation > 3) { return false; }
	typedef bool (__thiscall* SetRotationFn)(void*, int32_t);
	(*reinterpret_cast<SetRotationFn* const*>(view))[14](view, rotation);
	return true;
}

static void LoaderText(const LoaderState& l, char* out, size_t cap)
{
	if (!l.found) { StrCopy(out, cap, "loader not found"); return; }
	static const char* const kSpiral[3] = { "not started", "running", "done" };
	wsprintfA(out, "loader: state %d, spiral %s, %d in progress%s%s", l.state, l.spiral >= 0 && l.spiral <= 2 ? kSpiral[l.spiral] : "?", l.pending,
		l.commands ? ", commands pending" : "", LoaderDone(l) ? " -> DONE" : "");
}

// ---- test26/27: the area of the game's loader, the whole city during the photos -------------------------------------
// The loader gives the buildings the models of the view's zoom only in an area of cells (owner +0x8C x0, +0x90 z0, +0x94 x1,
// +0x98 z1) set by owner 0x48F660: the cells on the screen plus a small margin (0x48CA40), clamped to the city (owner +0x28,
// +0x2C cells). Outside it a building keeps the model it had: zoom 4 buildings in a photo at zoom 5. test26 made the margin
// larger than the city, but needed 6 pieces of the game's code as expected, and one differed in the player's game (another
// plugin?): nothing was changed. test27: once the game has taken the zoom and rotation of the photo (owner +0x10C zoom,
// +0x110 rotation, set by its handler 0x495B00), the whole city is sent to the loader by the game's own restart, 0x48DAE0
// (thiscall loader; zoom, rotation, &area, &centre: the call of 0x495C15 / 0x495DF5), then the centre is copied to owner
// +0xA8/+0xAC and +0xA4 = 1 as the game does. Only 0x48DAE0 must be as expected, or detoured by another plugin (then called
// through the detour, like the game's own calls). Nothing to put back: the game's area comes back at the next camera move.
// 1.0.0: the information lines on the pieces test26 relied on (they served their purpose) removed.
namespace LoaderArea {
static const uintptr_t kRestartFn = 0x48DAE0;  // thiscall(loader, int32_t zoom, int32_t rotation, const int32_t* area, const int32_t* centre)
static const uint32_t kMinFreeMB = 400;        // address space left below which the game's area is kept (test28: 256 before, also watched while loading)
static const uint32_t kPendingMs = 3000;       // the game takes the photo's zoom and rotation within this time, or nothing is sent
struct Code { uintptr_t at; uint8_t count; const char* what; uint8_t bytes[68]; };
static const Code kRestart = { 0x48DAE0, 15, "the loader's restart",
	{ 0x83, 0xEC, 0x34, 0x53, 0x55, 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x6C, 0x8D, 0x4E, 0x6C, 0x57 } };
static int32_t gCodeState = -1;     // -1 not checked yet, 0 not as expected (logged once), 1 as expected, 2 detoured (called through)
static bool gLowLogged = false;     // this city keeps the game's area (address space), logged once per city
static int32_t gPendingZoom = -1, gPendingRotation = -1;
static uint32_t gPendingTick = 0;
static bool gSent = false;          // the whole city sent to the loader for the coming photo
static int32_t gGameW = 0, gGameH = 0;  // the game's area at that zoom, before
static int32_t gGameArea[4] = {};   // test28: the game's area itself (sent back if the address space runs low while loading)
static bool gBackedOff = false;     // test28: the game's area sent back during the loading of the whole city
static uint32_t gBackOffMB = 0;
static char gNotSent[112] = "";     // why the whole city was not sent (photo's line)

// The view's owner and loader, the loader running in the background (game preference).
static bool Parts(uint8_t*& owner, uint8_t*& loader)
{
	uint8_t* view = static_cast<uint8_t*>(GetView3D());
	owner = view ? *reinterpret_cast<uint8_t* const*>(view + 0xF8) : nullptr;
	loader = owner && *reinterpret_cast<const uint32_t*>(owner) == 0xA8EDF8 ? *reinterpret_cast<uint8_t* const*>(owner + 0xBC) : nullptr;
	return loader && *reinterpret_cast<const uint32_t*>(loader) == 0xA8ED5C && owner[0xB8];
}
static void CitySize(const uint8_t* owner, int32_t& cx, int32_t& cz)
{
	cx = *reinterpret_cast<const int32_t*>(owner + 0x28);
	cz = *reinterpret_cast<const int32_t*>(owner + 0x2C);
}
static void Area(const uint8_t* owner, int32_t& w, int32_t& h)
{
	const int32_t* r = reinterpret_cast<const int32_t*>(owner + 0x8C);
	w = r[2] - r[0] + 1;
	h = r[3] - r[1] + 1;
}
static uint32_t FreeMB()  // address space left to the game (32-bit process)
{
	MEMORYSTATUS ms;
	ms.dwLength = sizeof(ms);
	GlobalMemoryStatus(&ms);
	return static_cast<uint32_t>(ms.dwAvailVirtual >> 20);
}

extern "C" __declspec(dllimport) size_t __stdcall VirtualQuery(const void*, void*, size_t);
struct AreaMemInfo { void* base; void* allocBase; DWORD allocProtect; size_t size; DWORD state, protect, type; };
static bool Readable(uintptr_t p, size_t n)  // committed and readable (no guard page) from p to p + n
{
	AreaMemInfo mi;
	if (!p || VirtualQuery(reinterpret_cast<const void*>(p), &mi, sizeof(mi)) != sizeof(mi) || mi.state != 0x1000) { return false; }
	if ((mi.protect & 0xEE) == 0 || (mi.protect & 0x100)) { return false; }  // readable kinds: 0x02 0x04 0x08 0x20 0x40 0x80; 0x100 guard
	return p + n <= reinterpret_cast<uintptr_t>(mi.base) + mi.size;
}
static const size_t kPathMax = 260;
// "SomePlugin.dll" (file name only) for an address, "no module" for memory allocated outside any module.
static bool ModuleOf(uintptr_t address, char* out, size_t cap)
{
	HMODULE m = nullptr;
	char path[kPathMax];
	if (!GetModuleHandleExA(0x4 /* FROM_ADDRESS */ | 0x2 /* UNCHANGED_REFCOUNT */, reinterpret_cast<const char*>(address), &m) || !m
		|| !GetModuleFileNameA(m, path, sizeof(path))) {
		StrCopy(out, cap, "no module");
		return false;
	}
	const char* name = path;
	for (const char* q = path; *q; ++q) { if (*q == '\\' || *q == '/') { name = q + 1; } }
	StrCopy(out, cap, name);
	return true;
}
// A jmp / call rel32 or jmp [address] at p: its target (0 if none).
static uintptr_t JumpTarget(uintptr_t p)
{
	const uint8_t* b = reinterpret_cast<const uint8_t*>(p);
	if (b[0] == 0xE9 || b[0] == 0xE8) { return p + 5 + *reinterpret_cast<const int32_t*>(b + 1); }
	if (b[0] == 0xFF && b[1] == 0x25) {
		const uintptr_t cell = *reinterpret_cast<const uint32_t*>(b + 2);
		return Readable(cell, 4) ? *reinterpret_cast<const uint32_t*>(cell) : 0;
	}
	if (b[0] == 0x68 && b[5] == 0xC3) { return *reinterpret_cast<const uint32_t*>(b + 1); }  // push address ; ret
	return 0;
}
// "; jump to 0x... in X.dll" for a jump at or just before the first different byte (one more jump followed: relays).
static void JumpText(uintptr_t at, size_t first, char* out, size_t cap)
{
	out[0] = 0;
	for (size_t j = first >= 4 ? first - 4 : 0; j <= first; ++j) {
		uintptr_t t = JumpTarget(at + j);
		if (!Readable(t, 6)) { continue; }
		char m[kPathMax];
		if (!ModuleOf(t, m, sizeof(m))) {
			const uintptr_t t2 = JumpTarget(t);
			if (Readable(t2, 1)) { t = t2; ModuleOf(t, m, sizeof(m)); }
		}
		wsprintfA(out, "; jump to 0x%08X in %s", static_cast<uint32_t>(t), m);
		return;
	}
}
static void Hex(const uint8_t* b, size_t n, char* out)  // out: 3 x n + 1 chars
{
	static const char kDigits[] = "0123456789ABCDEF";
	char* o = out;
	for (size_t i = 0; i < n; ++i) { if (i) { *o++ = ' '; } *o++ = kDigits[b[i] >> 4]; *o++ = kDigits[b[i] & 15]; }
	*o = 0;
}
// Compares a piece of the game's code; when it differs, one line: what is found there, what was expected, where a jump leads.
static bool SameCode(const Code& c, bool log, const char* prefix)
{
	const uint8_t* p = reinterpret_cast<const uint8_t*>(c.at);
	size_t first = 0;
	while (first < c.count && p[first] == c.bytes[first]) { ++first; }
	if (first == c.count) { return true; }
	if (log) {
		const size_t from = first >= 4 ? first - 4 : 0;
		const size_t n = c.count - from < 16 ? c.count - from : 16;
		char found[52], expected[52], jump[kPathMax + 40];
		Hex(p + from, n, found);
		Hex(c.bytes + from, n, expected);
		JumpText(c.at, first, jump, sizeof(jump));
		Log("%sgame code at 0x%08X+%u (%s): found %s, expected %s%s", prefix, static_cast<uint32_t>(c.at), static_cast<uint32_t>(from), c.what,
			found, expected, jump);
	}
	return false;
}

static bool CodeOk()
{
	if (gCodeState < 0) {
		if (SameCode(kRestart, false, "")) { gCodeState = 1; }
		else if (*reinterpret_cast<const uint8_t*>(kRestart.at) == 0xE9) {
			gCodeState = 2;
			char jump[kPathMax + 40];
			JumpText(kRestart.at, 0, jump, sizeof(jump));
			Log("Loader area: the game's loader restart (0x48DAE0) is detoured by another plugin%s: called through it, as the game's own calls are.",
				jump);
		}
		else {
			gCodeState = 0;
			Log("Loader area: the game's code is not as expected (another plugin?): photos with the game's own loader area (buildings far "
				"from the view may keep the models of another zoom).");
			SameCode(kRestart, true, "  ");
		}
	}
	return gCodeState >= 1;
}

// A new city: nothing pending, nothing sent.
static void NewCity()
{
	gLowLogged = false;
	gPendingZoom = -1;
	gSent = false;
	gBackedOff = false;
}

// The view put at zoom index z, rotation r for a photo: the whole city is to be sent to the loader once the game has taken them.
static void Ask(int32_t z, int32_t r, uint32_t now)
{
	gSent = false;
	gBackedOff = false;
	gPendingZoom = -1;
	gGameW = gGameH = 0;
	gNotSent[0] = 0;
	if (z < 0 || z > 4 || r < 0 || r > 3) { StrCopy(gNotSent, sizeof(gNotSent), "no zoom or rotation"); return; }
	uint8_t* owner = nullptr;
	uint8_t* loader = nullptr;
	if (!Parts(owner, loader)) { StrCopy(gNotSent, sizeof(gNotSent), "no background loader"); return; }
	if (!CodeOk()) { StrCopy(gNotSent, sizeof(gNotSent), "the game's code not as expected"); return; }
	const uint32_t freeMB = FreeMB();
	if (freeMB < kMinFreeMB) {
		if (!gLowLogged) {
			gLowLogged = true;
			Log("  loader area: only %u MB of address space left (less than %u): the game's own area for this city", freeMB, kMinFreeMB);
		}
		wsprintfA(gNotSent, "only %u MB of address space left", freeMB);
		return;
	}
	gPendingZoom = z;
	gPendingRotation = r;
	gPendingTick = now;
}
static bool Pending() { return gPendingZoom >= 0; }

// The area a[4] written in the owner and sent to the loader by the game's restart, then what the game does after it.
static void Send(uint8_t* owner, uint8_t* loader, const int32_t* a)
{
	int32_t* area = reinterpret_cast<int32_t*>(owner + 0x8C);
	for (int32_t i = 0; i < 4; ++i) { area[i] = a[i]; }
	const int32_t oz = *reinterpret_cast<const int32_t*>(owner + 0x10C), orot = *reinterpret_cast<const int32_t*>(owner + 0x110);
	const int32_t* centre = reinterpret_cast<const int32_t*>(owner + 0x9C);
	typedef void(__thiscall* RestartFn)(void*, int32_t, int32_t, const int32_t*, const int32_t*);
	reinterpret_cast<RestartFn>(kRestartFn)(loader, oz, orot, area, centre);
	*reinterpret_cast<int32_t*>(owner + 0xA8) = centre[0];
	*reinterpret_cast<int32_t*>(owner + 0xAC) = centre[1];
	owner[0xA4] = 1;
}

// true: the whole city has just been sent to the loader (the wait for the loader starts again). Waits for the game to take
// the zoom and rotation (its own restart would replace ours) and for its view to be free (+0xC0, +0xC3: as 0x495B00 / 0x495D90).
static bool TrySend(uint32_t now)
{
	if (gPendingZoom < 0) { return false; }
	uint8_t* owner = nullptr;
	uint8_t* loader = nullptr;
	if (!Parts(owner, loader)) { gPendingZoom = -1; StrCopy(gNotSent, sizeof(gNotSent), "the game's view or loader is gone"); return false; }
	const int32_t oz = *reinterpret_cast<const int32_t*>(owner + 0x10C), orot = *reinterpret_cast<const int32_t*>(owner + 0x110);
	if (oz != gPendingZoom || orot != gPendingRotation || owner[0xC0] || owner[0xC3]) {
		if (now - gPendingTick >= kPendingMs) {
			wsprintfA(gNotSent, "the game's view not ready after %u ms (zoom %d, rotation %d, states %d %d)", now - gPendingTick, oz + 1, orot + 1,
				owner[0xC0], owner[0xC3]);
			gPendingZoom = -1;
		}
		return false;
	}
	int32_t cx = 0, cz = 0;
	CitySize(owner, cx, cz);
	gPendingZoom = -1;
	if (cx <= 0 || cz <= 0 || cx > 4096 || cz > 4096) { wsprintfA(gNotSent, "city of %d x %d cells?", cx, cz); return false; }
	Area(owner, gGameW, gGameH);
	for (int32_t i = 0; i < 4; ++i) { gGameArea[i] = reinterpret_cast<const int32_t*>(owner + 0x8C)[i]; }
	const int32_t whole[4] = { 0, 0, cx - 1, cz - 1 };
	Send(owner, loader, whole);
	gSent = true;
	return true;
}

// test28: while the whole city is loading, the address space left watched at each idle; below kMinFreeMB the game's own
// area is sent back (the loader stops taking the rest of the city; the models already loaded stay, the game never drops
// them). true: sent back (the wait for the loader starts again).
static bool Watch()
{
	if (!gSent || gBackedOff) { return false; }
	const uint32_t freeMB = FreeMB();
	if (freeMB >= kMinFreeMB) { return false; }
	uint8_t* owner = nullptr;
	uint8_t* loader = nullptr;
	if (!Parts(owner, loader)) { return false; }
	Send(owner, loader, gGameArea);
	gSent = false;
	gBackedOff = true;
	gBackOffMB = freeMB;
	Log("  loader area: only %u MB of address space left while the whole city was loading (less than %u): the game's own area sent "
		"back to the loader (buildings far from the view may keep the models of another zoom)", freeMB, kMinFreeMB);
	return true;
}

// Log of a photo: the area sent to the loader, the game's at this zoom, the address space left.
static void LogPhoto(int32_t z)
{
	if (!gVerbose || z < 0 || z > 4) { return; }
	uint8_t* owner = nullptr;
	uint8_t* loader = nullptr;
	if (!Parts(owner, loader)) { return; }
	int32_t cx = 0, cz = 0, w = 0, h = 0;
	CitySize(owner, cx, cz);
	Area(owner, w, h);
	const uint32_t freeMB = FreeMB();
	if (gSent && w >= cx && h >= cz) {
		Log("  loader area at zoom %d: whole city, %d x %d cells sent (the game's: %d x %d); %u MB of address space left", z + 1, cx, cz, gGameW,
			gGameH, freeMB);
	}
	else if (gSent) {
		Log("  loader area at zoom %d: whole city sent, now %d x %d cells of %d x %d (view moved; the game's: %d x %d); %u MB of address space left",
			z + 1, w, h, cx, cz, gGameW, gGameH, freeMB);
	}
	else if (gBackedOff) {
		Log("  loader area at zoom %d: the game's, %d x %d cells of %d x %d (whole city sent, then the game's area sent back: %u MB of address "
			"space left while loading); %u MB of address space left", z + 1, w, h, cx, cz, gBackOffMB, freeMB);
	}
	else {
		Log("  loader area at zoom %d: the game's, %d x %d cells of %d x %d (whole city not sent: %s); %u MB of address space left", z + 1, w, h,
			cx, cz, gNotSent[0] ? gNotSent : "?", freeMB);
	}
}
}  // namespace LoaderArea

// ---- test28: the game's memory during the traversals and the html maps ----------------------------------------------------
// Windows keeps the peaks of the process itself (K32GetProcessMemoryInfo: peak private memory = PeakPagefileUsage, peak
// physical memory = PeakWorkingSetSize, since the game started); the address space (the limit of a 32-bit game) is sampled
// at each idle of a traversal or an assembly, its lowest kept with where it was.
namespace MemWatch {
struct Counters { DWORD cb, faults; size_t peakWorkingSet, workingSet, quotaPeakPaged, quotaPaged, quotaPeakNonPaged, quotaNonPaged, pagefile, peakPagefile; };
typedef BOOL(WINAPI* GetMemoryInfoFn)(HANDLE, Counters*, DWORD);
static GetMemoryInfoFn gGetMemoryInfo = nullptr;
static bool gLooked = false;
static uint32_t gLeastFreeMB = 0xFFFFFFFFu;
static char gLeastWhere[112] = "";
static char gWhere[112] = "";  // what is going on: a city of the traversal, the assembly

static void Where(const char* what) { StrCopy(gWhere, sizeof(gWhere), what); }
static void Reset() { gLeastFreeMB = 0xFFFFFFFFu; gLeastWhere[0] = 0; }
static void Sample()
{
	const uint32_t freeMB = LoaderArea::FreeMB();
	if (freeMB < gLeastFreeMB) { gLeastFreeMB = freeMB; StrCopy(gLeastWhere, sizeof(gLeastWhere), gWhere); }
}
// One line: the peaks since the game started, the address space now and its least free since the last Reset (then Reset).
static void LogPeaks(const char* when)
{
	MEMORYSTATUS ms;
	ms.dwLength = sizeof(ms);
	GlobalMemoryStatus(&ms);
	const uint32_t totalMB = static_cast<uint32_t>(ms.dwTotalVirtual >> 20), freeMB = static_cast<uint32_t>(ms.dwAvailVirtual >> 20);
	if (!gLooked) {
		gLooked = true;
		HMODULE k = GetModuleHandleA("kernel32.dll");
		gGetMemoryInfo = k ? reinterpret_cast<GetMemoryInfoFn>(GetProcAddress(k, "K32GetProcessMemoryInfo")) : nullptr;
	}
	char peaks[160];
	Counters c;
	memset(&c, 0, sizeof(c));
	c.cb = sizeof(c);
	if (gGetMemoryInfo && gGetMemoryInfo(GetCurrentProcess(), &c, sizeof(c))) {
		wsprintfA(peaks, "peak private memory %u MB, peak physical memory %u MB since the game started (now %u MB and %u MB)",
			static_cast<uint32_t>(c.peakPagefile >> 20), static_cast<uint32_t>(c.peakWorkingSet >> 20), static_cast<uint32_t>(c.pagefile >> 20),
			static_cast<uint32_t>(c.workingSet >> 20));
	}
	else { StrCopy(peaks, sizeof(peaks), "peaks unknown (no K32GetProcessMemoryInfo)"); }
	char least[180] = "";
	if (gLeastFreeMB != 0xFFFFFFFFu) { wsprintfA(least, "; least free during it %u MB (%s)", gLeastFreeMB, gLeastWhere[0] ? gLeastWhere : "?"); }
	Log("  memory %s: %s; address space %u MB used of %u MB, %u MB free%s", when, peaks, totalMB - freeMB, totalMB, freeMB, least);
	Reset();
}
}  // namespace MemWatch

static uint32_t gLoaderDoneMs = 0;  // since the load, 0 = not yet

// Every idle of a city of the traversal: notes when the loader is done (logged only if it is not when leaving the city).
static void LoaderMeasureIdle()
{
	if (gLoaderDoneMs == 0 && LoaderDone(ReadLoader())) { gLoaderDoneMs = GetTickCount() - gMeasureLoadTick; }
}


static Traversal gTraversal = Traversal::Idle;
static RegionCity* gCities = nullptr;
static int32_t gCityCount = 0, gCityIndex = 0, gCitiesExported = 0, gCitiesFailed = 0;
static int32_t gRenderCount = 0, gRenderDone = 0;
static int32_t gStartScope = -1;  // with gStartTraversalZoom: -1 = from the ini, 0 = whole region, 1 = neighbours,
                                  // 3 = the city selected in the region view (gSelectedX/Z) and its neighbours
static int32_t gSelectedX = -1, gSelectedZ = -1;
static bool gLastPlayedValid = false;
static int32_t gLastPlayedX = 0, gLastPlayedZ = 0;
static char gLastPlayedRegion[128];
static int32_t gTraversalZoom = 1;
static int32_t gTraversalRotation = 0;  // test18: view rotation of the current map (0 = the default view)
static int32_t gStartTraversalZoom = 0;  // requested by the button or the region cheat, started on idle
static bool gCancel = false;
static bool gLoadPosted = false;
static bool gRestorePopups = false;
static uint32_t gCityLoadedTick = 0;
static uint32_t gCityIdleCount = 0;
static uint32_t gTraversalStartTick = 0;
static char gRegionFolder[600];
static char gRegionName[128];
// Maps written by the traversal: one per zoom (e.g. zoom 2 and zoom 3), filled during the same visit of each city.
// test18: one per zoom and view rotation (Rotations), the rotations of a zoom one after the other.
const int32_t kMaxMaps = 20;  // test25: 5 zooms x 4 view rotations
static int32_t gMapCount = 0, gMapIndex = 0, gMapZooms[kMaxMaps], gMapRotations[kMaxMaps];
static char gMapFolders[kMaxMaps][600];
// "zoom 3", or "zoom 3 rotation 2" (rotations named 1 to 4 as in the ini)
static const char* MapLabel(int32_t k)
{
	static char text[4][32];
	static int32_t next = 0;
	char* out = text[next++ & 3];
	if (gMapRotations[k] == 0) { wsprintfA(out, "zoom %d", gMapZooms[k]); }
	else { wsprintfA(out, "zoom %d rotation %d", gMapZooms[k], gMapRotations[k] + 1); }
	return out;
}
// Map folder, under the CityScope folder (test20: in the region's own folder): "<Region>\zoom<z>_res<R>\" (the default
// view), "<Region>\zoom<z>_rot<n>_res<R>\" (n = 2 to 4). Before test20: "<Region>_zoom<z>[_rot<n>]_res<R>\" (moved, RegionDir).
static void MapLeafName(char* out, int32_t zoom, int32_t rotation, int32_t resolution)  // "zoom3_rot2_res100"
{
	if (rotation == 0) { wsprintfA(out, "zoom%d_res%d", zoom, resolution); }
	else { wsprintfA(out, "zoom%d_rot%d_res%d", zoom, rotation + 1, resolution); }
}
static void MapLeaf(char* out, const char* safeRegion, int32_t zoom, int32_t rotation, int32_t resolution)
{
	char name[40];
	MapLeafName(name, zoom, rotation, resolution);
	wsprintfA(out, "%s\\%s\\", safeRegion, name);
}

// test20: "<CityScope folder><Region>\" (created). Each time: the region's folders of before, side by side at the root
// ("<Region>_zoom3_res100", "<Region>_zoom3_rot2_res100", "<Region>_cities"), moved into it as they are ("zoom3_res100",
// ..., "cities"): same disk, nothing copied, nothing to photograph again. A folder already there is left (logged).
static const char* LogText(const char* in, char* out, size_t cap);
static void RegionDir(char* out, size_t cap, const char* safeRegion, bool create = true)
{
	char root[600];
	GetExportRoot(root, sizeof(root));
	StrCopy(out, cap, root);
	StrAppend(out, cap, safeRegion);
	StrAppend(out, cap, "\\");
	if (create) { CreateDirectoryA(out, nullptr); }  // not for a region that CityScope never photographed (city opened)
	char pattern[800];
	wsprintfA(pattern, "%s%s_*", root, safeRegion);
	CS_FIND_DATA fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h == INVALID_HANDLE_VALUE) { return; }
	const size_t prefix = StrLen(safeRegion) + 1;
	int32_t moved = 0, kept = 0, failed = 0;
	bool waited = false;
	do {
		if (!(fd.attr & 0x10) || StrLen(fd.name) <= prefix) { continue; }
		const char* rest = fd.name + prefix;  // "zoom3_res100", "zoom3_rot2_res100", "cities"
		const bool map = rest[0] == 'z' && rest[1] == 'o' && rest[2] == 'o' && rest[3] == 'm' && rest[4] >= '1' && rest[4] <= '9';
		if (!map && !StrEqualsNoCase(rest, "cities")) { continue; }
		char from[900], to[900];
		wsprintfA(from, "%s%s", root, fd.name);
		wsprintfA(to, "%s%s", out, rest);
		if (GetFileAttributesA(to) != 0xFFFFFFFF) {
			++kept;
			Log("  %s left where it is: %s already exists.", fd.name, to);
			continue;
		}
		if (!waited) { Tiles::WaitWrites(); CreateDirectoryA(out, nullptr); waited = true; }
		if (MoveFileA(from, to)) { ++moved; } else { ++failed; Log("  %s could not be moved into %s (error %u): left where it is.", fd.name, out, GetLastError()); }
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	if (moved + kept + failed > 0) {
		char logName[200];
		Log("Folders of the region \"%s\" moved into its own folder %s: %d moved, %d left (photos and maps kept as they are).",
			LogText(safeRegion, logName, sizeof(logName)), out, moved, kept + failed);
	}
}
// 0.9.25: "CityScope city": html map of the city selected in the region view, alone
static int32_t gRequestedCity = 0;              // zoom bits, started on idle
static int32_t gCityMapX = -1, gCityMapZ = -1;  // selection read when the cheat code was typed
static int32_t gCityMapIndex = -1;              // that city in gCities (set by the traversal)
static int32_t gCityMapAfterTraversal = 0;      // zoom bits of its maps, assembled once its photos are done
static bool gCityMapRun = false;                // the maps being assembled are that city's
static char gCityLayerRoots[kMaxMaps][600];     // region map folders whose layers the city maps read
static int32_t gAssemblyMap = 0;   // next map to assemble at the end of the traversal
static int32_t gZoomStep = 0;      // in a city: zooms already photographed
static int32_t gFirstZoomStep = 0; // 0.9.24: the first zoom this city needs (the others it does not need are skipped)
static void SkipUnneededZooms(const RegionCity& c);
// 0.9.12: before each photo, the game's own view is put at that zoom, so that the game loads that zoom's models
// (a photo at a zoom the view is not at uses whatever models the game holds: blurry, blocky buildings).
static int32_t gZoomSetFor = -1;   // zoom step the view was set for (-1 = not yet)
static bool gZoomChanged = false;  // the view had to change zoom: wait for the game to load
static uint32_t gZoomSetTick = 0;
static int32_t gZoomSetIdles = 0;
// 0.9.28: the wait on the game's loader goes on as long as it shows progress. WaitMs = longest wait WITHOUT any change
// of the loader (state, spiral, items in progress, commands); kLoaderHardLimitMs = longest wait in any case.
static const uint32_t kLoaderHardLimitMs = 60000;
static const uint32_t kLoaderWholeCityLimitMs = 300000;  // test27: the whole city sent to the loader (zoom 5 of a large city)
static LoaderState gWaitLast = { false, -1, -1, -1, false };
static uint32_t gWaitStartTick = 0, gWaitProgressTick = 0;
static int32_t gWaitDoneIdles = 0;
static int32_t gPhotosWhileLoading = 0;  // this traversal: photos taken while the game was still loading
// 0.9.28: measure of each wait (frames; test9 showed the game's loader thread nearly idle and its main thread busy, and
// no loading at all while the city view is hidden).
static int32_t gWaitIdles = 0;
extern "C" __declspec(dllimport) DWORD WINAPI GetCurrentThreadId(void);
// The game's loader thread: its thread object at loader+0x60 (vtable 0xACFB90), +4 -> +4 = Win32 handle (sc4.exe 0x92064A).
static HANDLE LoaderThreadHandle()
{
	const uint8_t* view = static_cast<const uint8_t*>(GetView3D());
	const uint8_t* owner = view ? *reinterpret_cast<const uint8_t* const*>(view + 0xF8) : nullptr;
	if (!owner || *reinterpret_cast<const uint32_t*>(owner) != 0xA8EDF8) { return nullptr; }
	const uint8_t* loader = *reinterpret_cast<const uint8_t* const*>(owner + 0xBC);
	if (!loader || *reinterpret_cast<const uint32_t*>(loader) != 0xA8ED5C) { return nullptr; }
	if (*reinterpret_cast<const uint32_t*>(loader + 0x60) != 0xACFB90) { return nullptr; }
	const uint8_t* inner = *reinterpret_cast<const uint8_t* const*>(loader + 0x64);
	return inner ? *reinterpret_cast<HANDLE const*>(inner + 4) : nullptr;
}
static void LoaderWaitStart(uint32_t now)
{
	gWaitLast.found = false; gWaitLast.state = gWaitLast.spiral = gWaitLast.pending = -1; gWaitLast.commands = false;
	gWaitStartTick = gWaitProgressTick = now;
	gWaitDoneIdles = 0;
	gWaitIdles = 0;
}
// End of a wait: the measures in the log.
static void LoaderWaitEnd(const char* what)
{
	if (!gVerbose) { return; }
	const uint32_t elapsed = GetTickCount() - gWaitStartTick;
	Log("  loader wait (%s): %u ms, %d frame(s) of %u ms", what, elapsed,
		gWaitIdles, gWaitIdles > 0 ? elapsed / static_cast<uint32_t>(gWaitIdles) : 0u);
}
// One idle of the wait begun by LoaderWaitStart: 1 = loader done (seen on 2 idles in a row), 0 = keep waiting, -1 = no
// progress for WaitMs, -2 = hard limit reached. WaitMs=0: never waits.
static int32_t LoaderWaitStep(const LoaderState& l, uint32_t now)
{
	++gWaitIdles;
	if (l.found != gWaitLast.found || l.state != gWaitLast.state || l.spiral != gWaitLast.spiral || l.pending != gWaitLast.pending
		|| l.commands != gWaitLast.commands) {
		gWaitLast = l;
		gWaitProgressTick = now;
	}
	gWaitDoneIdles = (!l.found || LoaderDone(l)) ? gWaitDoneIdles + 1 : 0;
	if (gWaitDoneIdles >= 2) { return 1; }
	if (gWaitMs <= 0) { return -1; }
	if (gWaitDoneIdles == 1) { return 0; }  // done: confirmed at the next idle
	if (now - gWaitProgressTick >= static_cast<uint32_t>(gWaitMs)) { return -1; }
	if (now - gWaitStartTick >= (LoaderArea::gSent ? kLoaderWholeCityLimitMs : kLoaderHardLimitMs)) { return -2; }
	return 0;
}
static int32_t gViewZoomBeforePhoto = -1;  // change of city: the player's zoom, put back before saving
static int32_t gViewRotationBeforePhoto = -1;  // test18: and the player's view rotation
static bool gPhotoForSwitch = false;      // the traversal photographs the open city before a change of city
static bool gPhotoForSwitchDone = false;
static void SelectMap(int32_t k, bool openTiles);
static void AssembleNextMap();
static cIGZMessageTarget2* gSelfTarget = nullptr;

static bool IsValidUtf8(const char* s)
{
	const uint8_t* p = reinterpret_cast<const uint8_t*>(s);
	while (p && *p) {
		int extra = 0;
		if (*p < 0x80) { ++p; continue; }
		else if ((*p & 0xE0) == 0xC0) { extra = 1; }
		else if ((*p & 0xF0) == 0xE0) { extra = 2; }
		else if ((*p & 0xF8) == 0xF0) { extra = 3; }
		else { return false; }
		++p;
		for (int i = 0; i < extra; ++i, ++p) { if ((*p & 0xC0) != 0x80) { return false; } }
	}
	return true;
}

// Windows-1252 bytes 0x80..0x9F (the rest of the upper half is Latin-1)
static const uint16_t kCp1252High[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178 };

// Text for the log (UTF-8): names in the Windows code page are converted.
static const char* LogText(const char* in, char* out, size_t cap)
{
	if (IsValidUtf8(in)) { return in; }
	size_t n = 0;
	for (; *in && n + 4 < cap; ++in) {
		const uint8_t c = static_cast<uint8_t>(*in);
		const uint32_t u = c < 0x80 ? c : (c < 0xA0 ? kCp1252High[c - 0x80] : c);
		if (u < 0x80) { out[n++] = static_cast<char>(u); }
		else if (u < 0x800) { out[n++] = static_cast<char>(0xC0 | (u >> 6)); out[n++] = static_cast<char>(0x80 | (u & 0x3F)); }
		else { out[n++] = static_cast<char>(0xE0 | (u >> 12)); out[n++] = static_cast<char>(0x80 | ((u >> 6) & 0x3F)); out[n++] = static_cast<char>(0x80 | (u & 0x3F)); }
	}
	out[n] = '\0';
	return out;
}

// JSON string; text that is not UTF-8 (region folder names are in the Windows code page) is converted.
// test20: quotes optional, so that "Region - City" is written in two parts, each one converted on its own
static void AppendJsonString(char* out, size_t cap, const char* s, bool open = true, bool close = true)
{
	const bool utf8 = IsValidUtf8(s);
	size_t n = StrLen(out);
	if (open && n + 1 < cap) { out[n++] = '"'; }
	for (; s && *s && n + 8 < cap; ++s) {
		const uint8_t c = static_cast<uint8_t>(*s);
		if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = static_cast<char>(c); }
		else if (c < 0x20) { out[n++] = ' '; }
		else if (c >= 0x80 && !utf8) {
			const uint32_t u = c < 0xA0 ? kCp1252High[c - 0x80] : c;
			char esc[8];
			wsprintfA(esc, "\\u%04x", u);
			for (int i = 0; esc[i]; ++i) { out[n++] = esc[i]; }
		}
		else { out[n++] = static_cast<char>(c); }
	}
	if (close && n + 1 < cap) { out[n++] = '"'; }
	out[n] = '\0';
}

// onlyCity >= 0 (0.9.25): manifest of that city's own html map (title "Region - City", that city only)
static void WriteManifestFile(const char* folder, int32_t zoom, int32_t resolution, bool finished, int32_t onlyCity, int32_t rotation = 0)
{
	const size_t cap = 8192 + static_cast<size_t>(gCityCount) * 256;
	char* buf = static_cast<char*>(MemAlloc(cap));
	if (!buf) { return; }
	buf[0] = '\0';
	char line[1024];
	const int32_t zoomIndex = zoom - 1;
	// pixels per city tile at the chosen resolution, written with 3 decimals
	const int32_t tilePixelsMilli = reinterpret_cast<const int32_t*>(kZoomPixelTable)[zoomIndex] * resolution * 10;
	const int32_t pitch = RoundToInt(reinterpret_cast<const float*>(kZoomPitchTable)[zoomIndex] * 18000.0f / kPi);
	StrAppend(buf, cap, "// CityScope " PLUGIN_VERSION " - manifest read by viewer.html\r\nwindow.CITYSCOPE = {\r\n  \"version\": 2,\r\n  \"region\": ");
	if (onlyCity >= 0) {
		// the region name (Windows code page) and the city name (maybe UTF-8) are converted each on its own
		AppendJsonString(buf, cap, gRegionName, true, false);
		AppendJsonString(buf, cap, " - ", false, false);
		AppendJsonString(buf, cap, gCities[onlyCity].name[0] ? gCities[onlyCity].name : "City", false, true);
	}
	else { AppendJsonString(buf, cap, gRegionName); }
	// test18: the angle of the screen's right-hand axis of the map's view rotation (22.5 deg less 90 per rotation)
	// test19: "rotation" 1-4 (as in the ini), "rotations": how many the setting photographs (the viewer names the rotation then)
	{
		int32_t count = 0;
		for (int32_t r = 0; r < 4; ++r) { if (gRotationMask & (1 << r)) { ++count; } }
		wsprintfA(line, ",\r\n  \"rotation\": %d,\r\n  \"rotations\": %d", (rotation & 3) + 1, count);
		StrAppend(buf, cap, line);
	}
	wsprintfA(line, ",\r\n  \"zoom\": %d,\r\n  \"resolution\": %d,\r\n  \"tilePixels\": %d.%03d,\r\n  \"pitchCentideg\": %d,\r\n  \"yawCentideg\": %d,\r\n"
		"  \"finished\": %s,\r\n  \"cancelled\": %s,\r\n  \"citiesInRegion\": %d,\r\n  \"cities\": [\r\n",
		zoom, resolution, tilePixelsMilli / 1000, tilePixelsMilli % 1000, pitch, 2250 - 9000 * (rotation & 3), finished ? "true" : "false",
		gCancel && onlyCity < 0 ? "true" : "false", onlyCity >= 0 ? 1 : gCityCount);
	StrAppend(buf, cap, line);
	bool first = true;
	for (int32_t i = 0; i < gCityCount; ++i) {
		const RegionCity& c = gCities[i];
		if (onlyCity >= 0 ? i != onlyCity : !Tiles::HasLayer(c.x, c.z)) { continue; }
		StrAppend(buf, cap, first ? "    {\"name\": " : ",\r\n    {\"name\": ");
		first = false;
		AppendJsonString(buf, cap, c.name);
		wsprintfA(line, ", \"x\": %d, \"z\": %d, \"size\": %d, \"established\": %s}", c.x, c.z, c.size, c.established ? "true" : "false");
		StrAppend(buf, cap, line);
	}
	StrAppend(buf, cap, "\r\n  ]\r\n};\r\n");
	char path[700];
	StrCopy(path, sizeof(path), folder);
	StrAppend(path, sizeof(path), "manifest.js");
	WriteText(path, buf);
	MemFree(buf);
}

// test20: the region's viewer (one for every map, zoom and rotation chosen in it) and maps.js, the maps found in the region's
// folder: "zoom<z>[_rot<n>]_res<r>" with a tiles.js, one per zoom and rotation (the ini resolution, else the finest).
static char gRegionDir[600];
static void WriteRegionViewer(const char* regionDir)
{
	if (!regionDir[0]) { return; }
	char path[800];
	StrCopy(path, sizeof(path), regionDir);
	StrAppend(path, sizeof(path), "viewer.html");
	WriteText(path, kViewerHtml);
	int32_t best[6][4] = {};  // [zoom 1 to 5][rotation]
	char pattern[800];
	wsprintfA(pattern, "%szoom*", regionDir);
	CS_FIND_DATA fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (!(fd.attr & 0x10)) { continue; }
			const char* p = fd.name + 4;
			if (*p < '1' || *p > '5') { continue; }
			const int32_t z = *p++ - '0';
			int32_t r = 1, res = 0;
			if (p[0] == '_' && p[1] == 'r' && p[2] == 'o' && p[3] == 't') { p += 4; if (*p < '2' || *p > '4') { continue; } r = *p++ - '0'; }
			if (!(p[0] == '_' && p[1] == 'r' && p[2] == 'e' && p[3] == 's')) { continue; }
			p += 4;
			while (*p >= '0' && *p <= '9') { res = res * 10 + (*p++ - '0'); }
			if (*p || res < 10 || res > 100) { continue; }
			char probe[900];
			wsprintfA(probe, "%s%s\\tiles.js", regionDir, fd.name);
			if (GetFileAttributesA(probe) == 0xFFFFFFFF) { continue; }
			int32_t& b = best[z][r - 1];
			if (b != gResolution && (res == gResolution || res > b)) { b = res; }
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	char buf[4096];
	StrCopy(buf, sizeof(buf), "// CityScope " PLUGIN_VERSION " - the maps of the region, read by viewer.html\r\nwindow.CITYSCOPE_MAPS = {\r\n  \"region\": ");
	AppendJsonString(buf, sizeof(buf), gRegionName);
	StrAppend(buf, sizeof(buf), ",\r\n  \"maps\": [");
	int32_t n = 0;
	for (int32_t z = 1; z <= 5; ++z) {
		for (int32_t r = 1; r <= 4; ++r) {
			if (!best[z][r - 1]) { continue; }
			char name[40], line[200];
			MapLeafName(name, z, r - 1, best[z][r - 1]);
			wsprintfA(line, "%s\r\n    { \"folder\": \"%s\", \"zoom\": %d, \"rotation\": %d, \"resolution\": %d }", n ? "," : "", name, z, r, best[z][r - 1]);
			StrAppend(buf, sizeof(buf), line);
			++n;
		}
	}
	StrAppend(buf, sizeof(buf), "\r\n  ]\r\n};\r\n");
	StrCopy(path, sizeof(path), regionDir);
	StrAppend(path, sizeof(path), "maps.js");
	WriteText(path, buf);
}

static void WriteManifest(bool finished) { WriteManifestFile(gRegionFolder, gTraversalZoom, gTraversalResolution, finished, -1, gTraversalRotation); }

// Posts kMsgLoadNextCity to ourselves: LoadCity must run from a message, NOT from the idle loop (crash).
// Note: the game's GeneralMessagePostToTarget (0x92EA00) returns no meaningful value, so it is ignored.
static bool PostLoadNextCity()
{
	if (gLoadPosted) { return true; }
	cIGZMessage2Standard* msg = nullptr;
	if (gCOM && gMS2 && gSelfTarget
		&& gCOM->GetClassObject(GZCLSID_cRZMessage2Standard, GZIID_cIGZMessage2Standard, reinterpret_cast<void**>(&msg)) && msg) {
		msg->SetType(kMsgLoadNextCity);
		gMS2->GeneralMessagePostToTarget(msg, gSelfTarget);
		msg->Release();
		gLoadPosted = true;
		return true;
	}
	Log("ERROR: cannot create the internal load message: traversal stopped.");
	return false;
}


static uint32_t gFinalizeStartTick = 0;
static uint32_t gFinalizeLogTick = 0;
static bool gAssemblyLogged = false;

static void StartAssembly()
{
	char rotation[16] = "";
	if (gTraversalRotation != 0) { wsprintfA(rotation, " rotation %d", gTraversalRotation + 1); }  // test19
	Log("Assembling the zoom %d%s %smap IN PROGRESS (from the layers, %s files): the map is not ready yet.",
		gTraversalZoom, rotation, gCityMapRun ? "city " : "", gTilesJpeg ? "JPEG" : "PNG");
	Tiles::FinalizeStart(gTilesJpeg, gJpegQuality, 0x11161B, gAllCoresAssembly, gResolution);
	gFinalizeStartTick = gFinalizeLogTick = GetTickCount();
	MemWatch::Where("the assembly of the html map");  // test28
	gAssemblyLogged = false;
	gTraversal = Traversal::Finalizing;
}

// Assembles the maps of the traversal one after the other (the tile store holds one map at a time).
static void AssembleNextMap()
{
	if (gAssemblyMap < gMapCount) {
		if (gCityMapRun) {	// 0.9.25: that city's map folder, its layer read in the region map folder (nothing copied)
			const int32_t k = gAssemblyMap;
			StrCopy(gRegionFolder, sizeof(gRegionFolder), gMapFolders[k]);
			gTraversalZoom = gMapZooms[k];
			gTraversalRotation = gMapRotations[k];
			Tiles::OpenMap(gMapFolders[k], gTileCacheSlots, gCityLayerRoots[k]);
			const RegionCity& c = gCities[gCityMapIndex];
			const int32_t order[3] = { c.x, c.z, 0 };
			Tiles::SetCityOrder(order, 1);
		}
		else { SelectMap(gAssemblyMap, true); }
		StartAssembly();
		return;
	}
	if (gCityMapRun) { Log("Html map of the city: done (one viewer.html per zoom, see above)."); }
	gCityMapRun = false;
	gTraversal = Traversal::Idle;
	gCancel = false;
}

static void FinalizeIdle()
{
	int32_t done = 0, total = 0;
	const bool finished = Tiles::FinalizePoll(&done, &total);
	if (!gAssemblyLogged && (finished || done > 0 || GetTickCount() - gFinalizeStartTick > 2000)) {
		gAssemblyLogged = true;
		Log("  %d background thread(s); the game may use %d core(s) of %d%s.", Tiles::WorkerCount(), Tiles::AllowedCores(),
			Tiles::SystemCores(), Tiles::UsedAllCores() ? ", all opened during the assembly" : "");
	}
	if (!finished) {
		if (GetTickCount() - gFinalizeLogTick > 10000) {
			gFinalizeLogTick = GetTickCount();
			Log("  assembly: %d %%", total > 0 ? done * 100 / total : 0);
		}
		return;
	}
	const uint32_t seconds = (GetTickCount() - gFinalizeStartTick) / 1000;
	Log("=== Map done in %u min %02u s: %d levels, %d tiles at level 0 ===", seconds / 60, seconds % 60,
		Tiles::LevelCount(), Tiles::LevelTileCount(0));
	if (Tiles::UsedAllCores()) {
		Log("  game limit of %d core(s) restored; the game's own threads were kept on its cores (%d put back).", Tiles::AllowedCores(),
			Tiles::AssemblyThreadsPutBack());
		Tiles::LogThreadsPutBack();  // test10
	}
	for (int32_t l = 0; l < Tiles::LevelCount(); ++l) { Log("  level %d: %d tiles", l, Tiles::LevelTileCount(l)); }
	Log("  preparation %u ms, tiles %u ms, top levels %u ms", Tiles::StageMs(0), Tiles::StageMs(1), Tiles::StageMs(2));
	MemWatch::LogPeaks("at the end of the map");  // test28
	if (gCityMapRun) { Log("Viewer: %sviewer.html", gRegionFolder); }
	else {	// test20: the region's viewer, its list of maps up to date
		WriteRegionViewer(gRegionDir);
		Log("Viewer: %sviewer.html#zoom%d-rot%d", gRegionDir, gTraversalZoom, gTraversalRotation + 1);
	}
	Tiles::Close();
	++gAssemblyMap;
	AssembleNextMap();
}


// End of the city loop: the map is assembled on background threads (files only), see FinalizeIdle.
static void FinishTraversal()
{
	RestoreTimeMode();  // 0.9.26: the player's day/night setting
	RestoreGameSound();  // 0.9.28
	if (Loading::IsShown() && !gSwitchScreen) { Loading::Hide(); Log("Loading screen hidden."); }  // 0.9.27 (0.9.28: kept for a change of city)
	cISC4App* app = GetApp();
	if (gRestorePopups && app) { app->SetPopupDialogsEnabled(true); }
	gRestorePopups = false;
	if (gThumbsRun) {	// 0.9.28: no photo, nothing written in the CityScope maps but the state of the photos kept current
		const uint32_t seconds = (GetTickCount() - gTraversalStartTick) / 1000;
		Log("=== Region thumbnails %s: %d city(ies) saved by the game, %d failure(s), of %d, in %u min %02u s ===",
			gCancel ? "INTERRUPTED (Esc)" : "done", gThumbsSaved, gCitiesFailed, gRenderCount, seconds / 60, seconds % 60);
		if (gThumbsKept) { Log("  CityScope photos kept up to date for %d of them (they showed the city as it was saved).", gThumbsKept); }
		gThumbsRun = false;
		MemFree(gThumbsKeep);
		gThumbsKeep = nullptr;
		gTraversalCancelled = gCancel;
		gTraversal = Traversal::Idle;
		gCancel = false;
		return;
	}
	for (int32_t k = 0; k < gMapCount; ++k) { SelectMap(k, true); WriteManifest(true); Tiles::Close(); }
	{
		const int32_t pending = Tiles::PendingWrites();
		const uint32_t waited = Tiles::WaitWrites();  // every layer on disk before saying they are up to date
		if (gVerbose && pending > 0) { Log("  end of layer writing: %d tile(s), %u ms", pending, waited); }
		Tiles::WriterCoreEnd();  // the game's core limit is back
		if (gAllCoresAssembly) {
			Log("  game threads kept on the game's cores during the traversal: %d put back in all.", Tiles::ThreadsPutBack());
			Tiles::LogThreadsPutBack();  // test10: the threads that took a lent core again
		}
	}
	const uint32_t seconds = (GetTickCount() - gTraversalStartTick) / 1000;
	Log("=== Cities %s: %d exported, %d failure(s), of %d planned, in %u min %02u s ===",
		gCancel ? "INTERRUPTED (Esc)" : "done", gCitiesExported, gCitiesFailed, gRenderCount, seconds / 60, seconds % 60);
	Log("Photos taken while the game was still loading: %d%s", gPhotosWhileLoading, gPhotosWhileLoading ? " (see \"photo taken anyway\" above)" : ".");
	MemWatch::LogPeaks("at the end of the traversal");  // test28
	if (gMapAfterTraversal == 0 && gCityMapAfterTraversal == 0) { Log("Layers up to date. Html map: cheat code \"CityScope map\" whenever you want to see it."); }
	gTraversalCancelled = gCancel;  // 0.9.24: kept for the html map that may follow (gCancel is cleared here)
	gTraversal = Traversal::Idle;
	gCancel = false;
}

// test18: a city rectangle in the frame where view rotation r looks like rotation 0 (the region turned instead of the
// camera: a quarter turn of the camera = the region turned by a quarter turn the other way).
static void ViewFrame(int32_t x, int32_t z, int32_t size, int32_t rotation, int32_t& vx, int32_t& vz)
{
	switch (rotation & 3) {
	case 0: vx = x; vz = z; break;
	case 1: vx = z; vz = -x - size; break;
	case 2: vx = -x - size; vz = -z - size; break;
	default: vx = -z - size; vz = x; break;
	}
}

// Painter's order (back to front) in view rotation r: a city comes after the cities it hides, so that its pictures are
// composited over theirs. Same rule as the viewer. order[n] = index in gCities of the n-th city drawn.
static bool PainterOrder(int32_t rotation, int32_t* order)
{
	int32_t* behind = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * gCityCount));
	bool* done = static_cast<bool*>(MemAlloc(gCityCount));
	int32_t* frame = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * 2 * gCityCount));
	if (!behind || !done || !frame) { MemFree(behind); MemFree(done); MemFree(frame); return false; }
	for (int32_t i = 0; i < gCityCount; ++i) { ViewFrame(gCities[i].x, gCities[i].z, gCities[i].size, rotation, frame[i * 2], frame[i * 2 + 1]); }
	auto inFront = [&](int32_t b, int32_t a) {  // b hides part of a
		const int32_t ax = frame[a * 2], az = frame[a * 2 + 1], as = gCities[a].size, bx = frame[b * 2], bz = frame[b * 2 + 1], bs = gCities[b].size;
		const bool zOverlap = az < bz + bs && bz < az + as;
		const bool xOverlap = ax < bx + bs && bx < ax + as;
		return (bx >= ax + as && zOverlap) || (bz >= az + as && xOverlap);
	};
	auto depth = [&](int32_t i) {  // screen depth of the centre, any positive scale
		const float yaw = 22.5f * kPi / 180.0f;
		return (static_cast<float>(frame[i * 2]) + gCities[i].size * 0.5f) * Sin(yaw) + (static_cast<float>(frame[i * 2 + 1]) + gCities[i].size * 0.5f) * Cos(yaw);
	};
	for (int32_t i = 0; i < gCityCount; ++i) {
		for (int32_t j = 0; j < gCityCount; ++j) { if (i != j && inFront(j, i)) { ++behind[j]; } }
	}
	for (int32_t n = 0; n < gCityCount; ++n) {
		int32_t pick = -1;
		for (int32_t k = 0; k < gCityCount; ++k) {
			if (!done[k] && behind[k] == 0 && (pick < 0 || depth(k) < depth(pick))) { pick = k; }
		}
		if (pick < 0) {  // cycle: fall back on depth
			for (int32_t k = 0; k < gCityCount; ++k) { if (!done[k] && (pick < 0 || depth(k) < depth(pick))) { pick = k; } }
		}
		done[pick] = true;
		order[n] = pick;
		for (int32_t j = 0; j < gCityCount; ++j) { if (!done[j] && inFront(j, pick)) { --behind[j]; } }
	}
	MemFree(behind); MemFree(done); MemFree(frame);
	return true;
}

// gCities sorted in the painter's order of the default view (the traversal goes through them in that order).
static void SortCitiesBackToFront()
{
	if (gCityCount < 2) { return; }
	RegionCity* sorted = static_cast<RegionCity*>(MemAlloc(sizeof(RegionCity) * gCityCount));
	int32_t* order = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * gCityCount));
	if (sorted && order && PainterOrder(0, order)) {
		for (int32_t n = 0; n < gCityCount; ++n) { sorted[n] = gCities[order[n]]; }
		memcpy(gCities, sorted, sizeof(RegionCity) * gCityCount);
	}
	MemFree(sorted); MemFree(order);
}

static void StartMapBuild(int32_t zoomMask);
static void SanitizeForPath(char* out, size_t cap, const char* in)
{
	size_t n = 0;
	for (; in && *in && n + 1 < cap; ++in) {
		const char c = *in;
		const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ' ';
		out[n++] = ok ? c : '_';
	}
	if (n == 0 && cap > 6) { StrCopy(out, cap, "Region"); return; }
	out[n] = '\0';
}

// ---- per-map state: date and size of each city's save file when it was exported ----------------------
static bool GetFileStamp(const char* path, uint32_t* time, uint32_t* size)
{
	struct { DWORD attr; DWORD created[2], accessed[2], written[2]; DWORD sizeHigh, sizeLow; } data;
	if (!GetFileAttributesExA(path, 0, &data)) { return false; }
	time[0] = data.written[0];
	time[1] = data.written[1];
	*size = data.sizeLow;
	return true;
}

static const char* ParseInt(const char* p, int32_t* v)
{
	while (*p && !(*p == '-' || (*p >= '0' && *p <= '9'))) { if (*p == '\n') { return nullptr; } ++p; }
	if (!*p) { return nullptr; }
	const bool neg = *p == '-';
	if (neg) { ++p; }
	uint32_t n = 0;
	while (*p >= '0' && *p <= '9') { n = n * 10 + static_cast<uint32_t>(*p++ - '0'); }
	*v = neg ? -static_cast<int32_t>(n) : static_cast<int32_t>(n);
	return p;
}

static char* ReadTextFile(const char* path)
{
	HANDLE f = CreateFileA(path, 0x80000000, FILE_SHARE_READ, nullptr, 3, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return nullptr; }
	DWORD size = GetFileSize(f, nullptr), read = 0;
	char* text = size < (1u << 24) ? static_cast<char*>(MemAlloc(size + 1)) : nullptr;
	if (text && !(ReadFile(f, text, size, &read, nullptr) && read == size)) { MemFree(text); text = nullptr; }
	if (text) { text[size] = '\0'; }
	CloseHandle(f);
	return text;
}

// state.txt: "x z timeLow timeHigh size" per exported city.
struct StateEntry { int32_t x, z; uint32_t time[2], size; };

static int32_t LoadState(StateEntry* out, int32_t cap)
{
	char path[700];
	StrCopy(path, sizeof(path), gRegionFolder);
	StrAppend(path, sizeof(path), "state.txt");
	char* text = ReadTextFile(path);
	if (!text) { return 0; }
	int32_t n = 0;
	for (const char* line = text; line && *line && n < cap;) {
		int32_t v[5];
		const char* p = line;
		bool ok = true;
		for (int32_t k = 0; k < 5 && ok; ++k) { p = ParseInt(p, &v[k]); ok = p != nullptr; }
		if (ok) {
			out[n].x = v[0]; out[n].z = v[1];
			out[n].time[0] = static_cast<uint32_t>(v[2]); out[n].time[1] = static_cast<uint32_t>(v[3]); out[n].size = static_cast<uint32_t>(v[4]);
			++n;
		}
		while (*line && *line != '\n') { ++line; }
		if (*line) { ++line; }
	}
	MemFree(text);
	return n;
}

static StateEntry* gState = nullptr;
static int32_t gStateCount = 0;

static void SaveState()
{
	char* text = static_cast<char*>(MemAlloc(static_cast<size_t>(gStateCount) * 64 + 128));
	if (!text) { return; }
	size_t len = static_cast<size_t>(wsprintfA(text, "CityScope - city files photographed (x z date date size)\r\n"));
	for (int32_t i = 0; i < gStateCount; ++i) {
		const StateEntry& e = gState[i];
		len += static_cast<size_t>(wsprintfA(text + len, "%d %d %d %d %d\r\n", e.x, e.z, static_cast<int32_t>(e.time[0]),
			static_cast<int32_t>(e.time[1]), static_cast<int32_t>(e.size)));
	}
	char path[700];
	StrCopy(path, sizeof(path), gRegionFolder);
	StrAppend(path, sizeof(path), "state.txt");
	WriteText(path, text);
	MemFree(text);
}

static void UpdateState(const RegionCity& c)
{
	for (int32_t i = 0; i < gStateCount; ++i) {
		if (gState[i].x == c.x && gState[i].z == c.z) {
			gState[i].time[0] = c.fileTime[0]; gState[i].time[1] = c.fileTime[1]; gState[i].size = c.fileSize;
			SaveState();
			return;
		}
	}
	StateEntry& e = gState[gStateCount++];
	e.x = c.x; e.z = c.z; e.time[0] = c.fileTime[0]; e.time[1] = c.fileTime[1]; e.size = c.fileSize;
	SaveState();
}

// Per map: its state (date and size of each photographed file).
static StateEntry* gStates[kMaxMaps];
static int32_t gStateCounts[kMaxMaps];

// Makes map k the current one: folder, state, zoom of the manifest; openTiles: opens it in the tile store too.
static void SelectMap(int32_t k, bool openTiles)
{
	if (gMapIndex >= 0 && gMapIndex < kMaxMaps && gState == gStates[gMapIndex]) { gStateCounts[gMapIndex] = gStateCount; }
	gMapIndex = k;
	StrCopy(gRegionFolder, sizeof(gRegionFolder), gMapFolders[k]);
	gState = gStates[k];
	gStateCount = gStateCounts[k];
	gTraversalZoom = gMapZooms[k];
	gTraversalRotation = gMapRotations[k];
	if (openTiles) { Tiles::OpenMap(gRegionFolder, gTileCacheSlots); }
}

static bool MapHasLayer(int32_t k, int32_t x, int32_t z)
{
	char dir[760];
	wsprintfA(dir, "%slayers\\%d_%d", gMapFolders[k], x, z);
	const DWORD attr = GetFileAttributesA(dir);
	return attr != 0xFFFFFFFF && (attr & 0x10);
}

// ---- last city played (centre of the "neighbours" mode) ----------------------------------------------
static void LastPlayedPath(char* out, size_t cap)
{
	GetExportRoot(out, cap);
	StrAppend(out, cap, "last_city.txt");
}

static void RememberPlayedCity()
{
	cISC4App* app = GetApp();
	cISC4RegionalCity* rc = app ? app->GetRegionalCity() : nullptr;
	cISC4Region* region = app ? app->GetRegion() : nullptr;
	if (!rc || !region) { return; }
	int32_t x = 0, z = 0;
	if (!RegionalCityPosition(rc, x, z)) { return; }
	const SC4String* name = region->GetName();
	const char* raw = name ? reinterpret_cast<const cIGZString*>(name)->ToChar() : nullptr;
	gLastPlayedValid = true;
	gLastPlayedX = x;
	gLastPlayedZ = z;
	StrCopy(gLastPlayedRegion, sizeof(gLastPlayedRegion), raw ? raw : "");
	char text[300], path[700];
	wsprintfA(text, "%d %d %s\r\n", x, z, gLastPlayedRegion);
	LastPlayedPath(path, sizeof(path));
	WriteText(path, text);
	char logName[400];
	Log("City played: (%d, %d) in \"%s\" (centre of the \"neighbors\" scope).", x, z, LogText(gLastPlayedRegion, logName, sizeof(logName)));
}

static void LoadLastPlayedCity()
{
	if (gLastPlayedValid) { return; }
	char path[700];
	LastPlayedPath(path, sizeof(path));
	char* text = ReadTextFile(path);
	if (!text) { return; }
	int32_t x = 0, z = 0;
	const char* p = ParseInt(text, &x);
	if (p) { p = ParseInt(p, &z); }
	if (p) {
		while (*p == ' ') { ++p; }
		size_t n = 0;
		while (p[n] && p[n] != '\r' && p[n] != '\n' && n + 1 < sizeof(gLastPlayedRegion)) { gLastPlayedRegion[n] = p[n]; ++n; }
		gLastPlayedRegion[n] = '\0';
		gLastPlayedX = x;
		gLastPlayedZ = z;
		gLastPlayedValid = true;
	}
	MemFree(text);
}

static bool Touches(const RegionCity& a, const RegionCity& b)  // share a side or a corner
{
	return b.x <= a.x + a.size && a.x <= b.x + b.size && b.z <= a.z + a.size && a.z <= b.z + b.size;
}

// scope: -1 = from the ini, 0 = whole region, 1 = neighbours of the last city played
// 0.9.20: the open city has its pictures in every map, at its resolution (and a wide enough zoom 4 band), its file on
// disk is the one they show, and nothing was built or removed since it was opened.
static bool OpenCityUnchanged(RegionCity& c, char* why, size_t cap)
{
	if (!gOccCounting) { StrCopy(why, cap, "changes not watched: the city was still loading"); return false; }
	if (OccupantChanges() > 0) {
		char other[48] = "";
		if (gOccCount[4] > 0) { wsprintfA(other, ", %d other (type 0x%08X...)", gOccCount[4], gOccOtherType); }
		wsprintfA(why, "added or removed: %d building(s), %d network piece(s), %d prop(s), %d tree(s)%s",
			gOccCount[0], gOccCount[1], gOccCount[2], gOccCount[3], other);
		return false;
	}
	if (!c.fileOk) { StrCopy(why, cap, "its file was not found"); return false; }
	for (int32_t k = 0; k < gMapCount; ++k) {
		SelectMap(k, false);
		if (!MapHasLayer(k, c.x, c.z)) { wsprintfA(why, "no %s picture yet", MapLabel(k)); return false; }
		if (StoredLayerResolution(gMapFolders[k], c.x, c.z) < CityResolution(c)) { wsprintfA(why, "%s picture at a lower resolution", MapLabel(k)); return false; }
		if (gMapZooms[k] == 4 && BorderTooNarrow(gMapFolders[k], c.x, c.z)) { StrCopy(why, cap, "zoom 4 band narrower than the camera limits need"); return false; }
		bool same = false;
		for (int32_t e = 0; e < gStateCount && !same; ++e) {
			const StateEntry& st = gState[e];
			same = st.x == c.x && st.z == c.z && st.time[0] == c.fileTime[0] && st.time[1] == c.fileTime[1] && st.size == c.fileSize;
		}
		if (!same && Fingerprint::Compare(gRegionFolder, c.x, c.z, c.name, c.path) != 0) {
			wsprintfA(why, "its file changed since its %s picture (saved or played without a photo)", MapLabel(k));
			return false;
		}
	}
	return true;
}

// 0.9.24: returns -1 refused (nothing started), 0 nothing to photograph (layers up to date, or the open city unchanged),
// 1 started.
// The game's dialogs off (put back by FinishTraversal): during a traversal, and (1.1.0) during the photo of the
// open city before leaving it.
static void PopupsOff(cISC4App* app)
{
	if (app && app->GetPopupDialogsEnabled()) {
		app->SetPopupDialogsEnabled(false);
		gRestorePopups = true;
	}
}
// The simulation of the open city paused: a city opened by a traversal, and (1.1.0) the open city photographed
// before leaving it (saved before; left without being saved again).
static void PauseCitySimulation(cISC4App* app)
{
	cISC4City* city = app ? app->GetCity() : nullptr;
	if (city) {
		cISC4Simulator* sim = city->GetSimulator();
		if (sim && !sim->IsPaused()) { sim->Pause(); }
	}
}

// The layer writing on a core of its own (the game limited to one core): during a traversal, and (1.1.0) during
// the photo of the open city before leaving it. Given back by FinishTraversal (Tiles::WriterCoreEnd).
static void LendWriterCore(const char* during)
{
	if (!gAllCoresAssembly) { return; }
	const int32_t lent = Tiles::WriterCoreBegin();
	if (lent > 0) {
		Log("Layer writing on a core of its own during the %s (the game's main thread stays on its core).", during);
		// 0.9.28: Windows gives the widened mask to every thread of the game: they are put back on its cores
		Log("  the game's own threads stay on its cores: %d had been given the lent core too, put back.", Tiles::WriterFirstPutBack());
	}
	else if (lent < 0) { Log("Layer writing: no extra core (the game's cores are shared)."); }
}

static int32_t StartTraversal(int32_t zoomMask, int32_t scope)
{
	const bool openCity = scope == 2;  // the open city only, photographed where it is (change of city)
	const bool cityOnly = scope == 5;  // 0.9.25: the city selected in the region view, alone ("CityScope city")
	const bool selected = !openCity && (scope == 3 || cityOnly);  // 0.9.14: centre = the city selected in the region view
	const bool whole4 = scope == 4;  // 0.9.23: the cities of the zoom 4 map that are only a band, made whole
	const bool neighbours = !openCity && !whole4 && (scope < 0 ? gScopeNeighbours : (scope == 1 || scope == 3));
	char zoomText[12];
	ZoomText(zoomMask, zoomText);
	if (openCity) { Log("=== Photo of the open city before leaving it: zoom %s at %d %% ===", zoomText, gResolution); }
	else if (gThumbsRun) { Log("=== Region thumbnails: every city of the region opened, saved by the game (which redraws its thumbnail), then closed; no photo ==="); }
	else {
		Log("=== Traversal requested: zoom %s at %d %%, %s%s ===", zoomText, gResolution,
			whole4 ? "cities photographed along the edge only, now whole (for the html map)" :
			cityOnly ? "the city selected in the region view alone, whole (for its html map)" :
			(selected ? "the city selected in the region view and its neighbors" : (neighbours ? "neighbors of the last city played" : "whole region")),
			gOnlyChanged && !whole4 ? ", changed cities only" : "");
	}
	gTraversalCancelled = false;
	cISC4App* app = GetApp();
	if (!gReady || !app) { Log("Impossible: the plugin is not active."); return -1; }
	if (!gGameStringsOk) { Log("Impossible: game string functions not found (see the start of the log)."); return -1; }
	if (gTraversal != Traversal::Idle) { Log("A traversal or an assembly is already running."); return -1; }
	if (!openCity && app->GetCity()) { Log("Impossible: a city is open (the traversal starts from the region view)."); return -1; }
	int32_t openX = -1, openZ = -1;
	if (openCity) {
		cISC4RegionalCity* rc = app->GetRegionalCity();
		if (!app->GetCity() || !rc || !RegionalCityPosition(rc, openX, openZ)) { Log("Impossible: no city open."); return -1; }
	}
	if (!(zoomMask & 0x3E)) { Log("Zoom not available in this version (zooms 1 to %d only).", kMaxZoom); return -1; }
	cISC4Region* region = app->GetRegion();
	if (!region) { Log("Region not found."); return -1; }

	// City locations (the vector is allocated by the game: freed with its allocator service).
	struct Location { uint32_t x, z, sizeType; };
	struct { Location* start; Location* end; Location* capacity; } locations = { nullptr, nullptr, nullptr };
	region->GetCityLocations(*reinterpret_cast<SC4Vector<cISC4Region::cLocation>*>(&locations));
	int32_t count = (locations.start && locations.end > locations.start) ? static_cast<int32_t>(locations.end - locations.start) : 0;
	if (count > 4096) { count = 4096; }

	MemFree(gCities);
	gCities = static_cast<RegionCity*>(MemAlloc(sizeof(RegionCity) * (count > 0 ? count : 1)));
	gCityCount = 0;
	const int32_t kOtherCap = 8192;
	int32_t* others = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * 3 * kOtherCap));  // (x, z) of the other side, city index
	int32_t otherCount = 0;
	for (int32_t i = 0; gCities && i < count; ++i) {
		const Location& loc = locations.start[i];
		cISC4RegionalCity** pp = region->GetCity(loc.x, loc.z);
		if (!pp || !*pp) { continue; }
		cISC4RegionalCity* rc = *pp;
		RegionCity& c = gCities[gCityCount++];
		memset(&c, 0, sizeof(c));
		c.x = static_cast<int32_t>(loc.x);
		c.z = static_cast<int32_t>(loc.z);
		c.size = loc.sizeType <= 2 ? (1 << loc.sizeType) : 1;
		c.established = rc->GetEstablished();
		{
			int32_t pairs[2 * 64];
			int32_t pairCount = 0;
			c.connections = CountConnections(rc, pairs, 64, &pairCount);
			for (int32_t p = 0; others && p < pairCount && otherCount < kOtherCap; ++p, ++otherCount) {
				others[otherCount * 3] = pairs[p * 2];
				others[otherCount * 3 + 1] = pairs[p * 2 + 1];
				others[otherCount * 3 + 2] = gCityCount - 1;
			}
		}
		FixedString name("");
		rc->GetCityName(name);
		StrCopy(c.name, sizeof(c.name), name.ToChar());
		FixedString path("");
		rc->GetCitySaveFilePath(path);
		c.fileOk = path.Strlen() > 0 && GetFileStamp(path.ToChar(), c.fileTime, &c.fileSize);
		StrCopy(c.path, sizeof(c.path), c.fileOk ? path.ToChar() : "");
	}
	if (locations.start) {
		cIGZUnknown* allocator = nullptr;
		if (gFrameWork->GetSystemService(kAllocatorServiceID, kAllocatorIID, reinterpret_cast<void**>(&allocator)) && allocator) {
			typedef bool(__thiscall* DeallocateFn)(void*, void*);
			(*reinterpret_cast<DeallocateFn* const*>(allocator))[4](allocator, locations.start);
			allocator->Release();
		}
	}
	for (int32_t o = 0; o < otherCount; ++o) {  // the other end of each connection is connected too
		const RegionCity& from = gCities[others[o * 3 + 2]];
		for (int32_t j = 0; j < gCityCount; ++j) {
			RegionCity& to = gCities[j];
			if (to.x != others[o * 3] || to.z != others[o * 3 + 1] || &to == &from) { continue; }
			if (to.linkedBy++ == 0) { to.linkedX = from.x; to.linkedZ = from.z; }
		}
	}
	MemFree(others);
	if (gCityCount == 0) { Log("No city in this region."); return -1; }

	// Map folder of this region / zoom / resolution, kept from one traversal to the next.
	const SC4String* regionName = region->GetName();
	const char* rawName = regionName ? reinterpret_cast<const cIGZString*>(regionName)->ToChar() : nullptr;
	StrCopy(gRegionName, sizeof(gRegionName), rawName ? rawName : "Region");
	char safeName[128];
	SanitizeForPath(safeName, sizeof(safeName), gRegionName);
	if (!gThumbsRun) { RegionDir(gRegionDir, sizeof(gRegionDir), safeName); WriteRegionViewer(gRegionDir); }  // test20
	else { RegionDir(gRegionDir, sizeof(gRegionDir), safeName); }
	SortCitiesBackToFront();
	// One map per zoom, kept from one traversal to the next. test18: and per view rotation of the setting Rotations.
	gMapCount = 0;
	int32_t* rotatedOrder = gRotationMask != 1 ? static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * gCityCount)) : nullptr;
	for (int32_t mapSlot = 0; mapSlot < kMaxZoom * 4; ++mapSlot) {
		const int32_t z = 1 + mapSlot / 4, rotation = mapSlot % 4;
		if (!(zoomMask & (1 << z)) || !(gRotationMask & (1 << rotation))) { continue; }
		const int32_t k = gMapCount++;
		gMapZooms[k] = z;
		gMapRotations[k] = rotation;
		char leaf[200];
		MapLeaf(leaf, safeName, z, rotation, gResolution);
		GetExportRoot(gMapFolders[k], sizeof(gMapFolders[k]));
		StrAppend(gMapFolders[k], sizeof(gMapFolders[k]), leaf);
		if (!gThumbsRun) { CreateDirectoryA(gMapFolders[k], nullptr); }
		MemFree(gStates[k]);
		gStates[k] = static_cast<StateEntry*>(MemAlloc(sizeof(StateEntry) * (gCityCount + 1)));
		gState = gStates[k];
		gMapIndex = k;
		StrCopy(gRegionFolder, sizeof(gRegionFolder), gMapFolders[k]);
		gStateCounts[k] = gState ? LoadState(gState, gCityCount) : 0;
		gStateCount = gStateCounts[k];
		if (gThumbsRun) { continue; }  // the CityScope maps are only read (which photos are current)
		Tiles::OpenMap(gRegionFolder, gTileCacheSlots);
		int32_t* order = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * 3 * gCityCount));
		if (order) {
			// test18: the painter's order of this map's rotation (gCities is in the default view's order)
			const bool rotated = rotation != 0 && rotatedOrder && PainterOrder(rotation, rotatedOrder);
			for (int32_t n = 0; n < gCityCount; ++n) {
				const int32_t i = rotated ? rotatedOrder[n] : n;
				order[n * 3] = gCities[i].x; order[n * 3 + 1] = gCities[i].z; order[n * 3 + 2] = n;
			}
			Tiles::SetCityOrder(order, gCityCount);
			MemFree(order);
		}
	}
	MemFree(rotatedOrder);
	Tiles::Close();

	// What to export: scope, then (OnlyChanged) the cities whose content changed since their picture, in any of the maps.
	// The date and size of the .sc4 file sort out the untouched cities quickly; for the others, the entries of the file
	// are compared with their fingerprint taken after the last picture. Saving a city makes the game rewrite the files
	// of its neighbours (only their directory entry changes, unless a connection was made): those stay as they are.
	// 0.9.24: per city, bits of the maps whose picture is missing or older than the city's content
	int32_t* changed = openCity ? nullptr : static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * gCityCount));
	int32_t changedCount = 0, rewrittenOnly = 0;
	for (int32_t k = 0; k < gMapCount && changed; ++k) {
		SelectMap(k, false);
		if (!gThumbsRun) { Log("Content of the .sc4 files (%s map):", MapLabel(k)); }
		int32_t noFingerprint = 0;
		for (int32_t i = 0; i < gCityCount; ++i) {
			RegionCity& c = gCities[i];
			bool same = false;
			for (int32_t e = 0; e < gStateCount && !same; ++e) {
				const StateEntry& st = gState[e];
				same = st.x == c.x && st.z == c.z && c.fileOk && st.time[0] == c.fileTime[0] && st.time[1] == c.fileTime[1] && st.size == c.fileSize;
			}
			const bool layer = MapHasLayer(k, c.x, c.z);
			bool modified = !same;
			if (same && c.fileOk && !Fingerprint::Has(gRegionFolder, c.x, c.z)) { Fingerprint::Save(gRegionFolder, c.x, c.z, c.path); }  // file untouched since its picture
			if (!same && c.fileOk) {
				const int32_t content = Fingerprint::Compare(gRegionFolder, c.x, c.z, c.name, c.path);
				if (content == -2) { ++noFingerprint; }
				if (content == 0 && layer) {
					modified = false;
					++rewrittenOnly;
					UpdateState(c);  // the file was only rewritten by the game: nothing to redo, new date and size kept
					Fingerprint::Save(gRegionFolder, c.x, c.z, c.path);
				}
			}
			if (modified || !layer) { changed[i] |= 1 << k; }
		}
		if (noFingerprint && !gThumbsRun) { Log("  %d city(ies) without a fingerprint yet in this map: their content counts as changed.", noFingerprint); }
	}
	for (int32_t i = 0; changed && i < gCityCount; ++i) { if (changed[i] != 0) { ++changedCount; } }
	if (rewrittenOnly && !gThumbsRun) { Log("  %d file(s) only rewritten by the game: nothing to redo.", rewrittenOnly); }
	if (gThumbsRun) {
		MemFree(gThumbsKeep);
		gThumbsKeep = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * gCityCount));
		gThumbsSaved = gThumbsKept = 0;
	}
	int32_t centre = -1;
	if (selected) {
		for (int32_t i = 0; i < gCityCount; ++i) {
			const RegionCity& c = gCities[i];
			if (gSelectedX >= c.x && gSelectedX < c.x + c.size && gSelectedZ >= c.z && gSelectedZ < c.z + c.size) { centre = i; }
		}
		char logName[400];
		if (centre < 0 && cityOnly) {
			Log("Selected city (%d, %d) not found in the region: no html map.", gSelectedX, gSelectedZ);
			MemFree(changed);
			return -1;
		}
		if (centre < 0) { Log("Selected city (%d, %d) not found in the region: the whole region is taken instead.", gSelectedX, gSelectedZ); }
		if (cityOnly) { gCityMapIndex = centre; }
		else {
			Log("Centre: \"%s\" (%d, %d), selected in the region view%s.", LogText(gCities[centre].name, logName, sizeof(logName)), gCities[centre].x, gCities[centre].z,
				cityOnly ? "" : " (its neighbors only: it is photographed before leaving it, or with them later)");
		}
	}
	else if (neighbours) {
		LoadLastPlayedCity();
		for (int32_t i = 0; i < gCityCount && gLastPlayedValid; ++i) {
			const RegionCity& c = gCities[i];
			if (gLastPlayedX >= c.x && gLastPlayedX < c.x + c.size && gLastPlayedZ >= c.z && gLastPlayedZ < c.z + c.size
				&& StrEqualsNoCase(gLastPlayedRegion, gRegionName)) { centre = i; }
		}
		if (centre < 0) { Log("No known city played in this region: the whole region is taken instead."); }
		else { Log("Centre: \"%s\" (%d, %d).", gCities[centre].name, gCities[centre].x, gCities[centre].z); }
	}
	gRenderCount = 0;
	int32_t skippedUnestablished = 0, skippedUnchanged = 0;
	int32_t openIndex = -1, resolutionChanges = 0, narrowBands = 0;
	const int32_t allMaps = (1 << gMapCount) - 1;
	for (int32_t i = 0; i < gCityCount; ++i) {
		RegionCity& c = gCities[i];
		c.need = 0;
		if (gThumbsRun) {	// every city, opened then saved by the game; its photos current in these maps stay so
			c.render = true;
			++gRenderCount;
			if (gThumbsKeep) { gThumbsKeep[i] = changed ? (allMaps & ~changed[i]) : 0; }
			continue;
		}
		if (openCity) {
			c.render = c.x == openX && c.z == openZ;
			if (c.render) { c.need = allMaps; openIndex = i; ++gRenderCount; }
			continue;
		}
		if (whole4) {
			for (int32_t k = 0; k < gMapCount; ++k) {
				if (gMapZooms[k] == 4 && MapHasLayer(k, c.x, c.z) && HasBorder(gMapFolders[k], c.x, c.z)) { c.need |= 1 << k; }
			}
			c.render = c.need != 0;
			if (c.render) { ++gRenderCount; }
			continue;
		}
		if (cityOnly && i != centre) { c.render = false; continue; }  // 0.9.25: no other city (not even their narrow bands)
		// 0.9.28: the city selected for the button: only its neighbors (its own picture is never seen while it is played; it
		// is photographed before leaving it for a neighbor, or by a later traversal of which it is a neighbor)
		if (selected && !cityOnly && i == centre) { c.render = false; continue; }
		const bool inScope = centre < 0 || i == centre || Touches(gCities[centre], c);
		const bool eligible = cityOnly || !(gOnlyEstablished && !c.established);
		if (inScope) {
			c.need = (gOnlyChanged && changed) ? changed[i] : allMaps;  // the neighbours of a modified city are no longer redone
			if (gOnlyChanged && changed && changed[i] == 0) { ++skippedUnchanged; }
			if (c.need && !eligible) { c.need = 0; ++skippedUnestablished; }
		}
		// redone even outside the scope of this traversal, at the zooms concerned only:
		//  - photographed at a lower resolution than its class asks now (first connection, LowResolution raised...); 0.9.24: a
		//    finer picture (made by "CityScope full") is kept;
		//  - 0.9.20: its zoom 4 band is narrower than the camera limits need now (0.9.24 "full": a band where the whole city is needed)
		int32_t lowRes = 0, narrow = 0;
		for (int32_t k = 0; k < gMapCount; ++k) {
			const int32_t stored = StoredLayerResolution(gMapFolders[k], c.x, c.z);
			if (stored > 0 && stored < CityResolution(c)) { lowRes |= 1 << k; }
			if (gMapZooms[k] == 4 && stored > 0 && BorderTooNarrow(gMapFolders[k], c.x, c.z)) { narrow |= 1 << k; }
		}
		if (eligible && narrow) { ++narrowBands; c.need |= narrow; }
		if (eligible && (lowRes & ~c.need)) { ++resolutionChanges; }
		if (eligible) { c.need |= lowRes; }
		c.render = c.need != 0;
		if (c.render) { ++gRenderCount; }
		if (gVerbose && (inScope || lowRes || narrow)) {
			char linked[64] = "", zooms[200] = "";
			if (c.linkedBy > 0) { wsprintfA(linked, ", connected by (%d, %d)%s", c.linkedX, c.linkedZ, c.linkedBy > 1 ? " and others" : ""); }
			if (c.render && c.need != allMaps) {
				if (gRotationMask == 1) {
					int32_t mask = 0;
					for (int32_t k = 0; k < gMapCount; ++k) { if (c.need & (1 << k)) { mask |= 1 << gMapZooms[k]; } }
					char zt[12];
					ZoomText(mask, zt);
					wsprintfA(zooms, " at zoom %s only", zt);
				}
				else {	// test18: "at zoom 3 rotations 1+2, zoom 4 rotation 2 only"
					StrCopy(zooms, sizeof(zooms), " at");
					bool first = true;
					for (int32_t z = 1; z <= kMaxZoom; ++z) {
						int32_t rot = 0;
						for (int32_t k = 0; k < gMapCount; ++k) { if ((c.need & (1 << k)) && gMapZooms[k] == z) { rot |= 1 << gMapRotations[k]; } }
						if (!rot) { continue; }
						char rt[12], part[48];
						RotationText(rot, rt);
						wsprintfA(part, "%s zoom %d rotation%s %s", first ? "" : ",", z, (rot & (rot - 1)) ? "s" : "", rt);
						StrAppend(zooms, sizeof(zooms), part);
						first = false;
					}
					StrAppend(zooms, sizeof(zooms), " only");
				}
			}
			Log("  city (%d, %d) size %d %s, %d connection(s)%s \"%s\"%s%s%s%s", c.x, c.z, c.size, c.established ? "founded" : "not founded", c.connections, linked, c.name,
				changed && changed[i] ? " [changed]" : "", c.render ? " -> to photograph" : "", zooms,
				c.render && CityResolution(c) < gResolution ? " (low resolution)" : "");
			if (lowRes) { Log("    (photographed at a lower resolution: redone at %d %%)", CityResolution(c)); }
		}
	}
	MemFree(changed);
	if (resolutionChanges > 0) { Log("%d city(ies) redone because their pictures are at a lower resolution than they need now.", resolutionChanges); }
	if (narrowBands > 0) {
		if (gZoom4WholeRun) { Log("%d city(ies) photographed whole at zoom 4 (only their band along the edge was there).", narrowBands); }
		else { Log("%d city(ies) redone at zoom 4: their band along the edge is narrower than the camera limits need now.", narrowBands); }
	}

	gTraversalResolution = gResolution;
	gCityIndex = 0;
	gRenderDone = 0;
	gCitiesExported = 0;
	gCitiesFailed = 0;
	gPhotosWhileLoading = 0;
	gCancel = false;
	gTraversalStartTick = GetTickCount();
	MemWatch::Reset();  // test28
	char logName[400];
	if (gThumbsRun) {
		int32_t current = 0;
		for (int32_t i = 0; gThumbsKeep && i < gCityCount; ++i) { if (gThumbsKeep[i]) { ++current; } }
		Log("Region \"%s\": %d city(ies) to open and save (%d with CityScope photos up to date: they stay so).",
			LogText(gRegionName, logName, sizeof(logName)), gRenderCount, current);
	}
	else {
		char rotations[40] = "";
		if (gRotationMask != 1) { char rt[12]; RotationText(gRotationMask, rt); wsprintfA(rotations, ", view rotations %s", rt); }  // test18
		Log("Region \"%s\": %d city(ies), %d changed since the last map, %d to photograph (%d unchanged, %d not founded skipped), zoom %s%s",
			LogText(gRegionName, logName, sizeof(logName)), gCityCount, changedCount, gRenderCount, skippedUnchanged, skippedUnestablished, zoomText, rotations);
		for (int32_t k = 0; k < gMapCount; ++k) { Log("  %s map: folder %s", MapLabel(k), gMapFolders[k]); }
	}
	if (openCity) {
		if (openIndex < 0) { Log("Open city not found in the region: no photo."); return -1; }
		if (gCheckUnchanged) {	// 0.9.20: change of city: no photo if nothing changed and its pictures are current
			char why[200];
			if (OpenCityUnchanged(gCities[openIndex], why, sizeof(why))) {
				Log("Photo before leaving: not needed (nothing built or removed since the city was opened, its pictures are current).");
				gSwitchUnchanged = openIndex;
				return 0;
			}
			Log("Photo before leaving: needed (%s).", why);
		}
		gCityIndex = openIndex;
		// 1.1.0: as in a traversal: the game's dialogs and sound off during the photo, a core of its own for
		// the layer writing (all put back by FinishTraversal)
		PopupsOff(app);
		MuteGameSound();
		LendWriterCore("photo");
		gTraversal = Traversal::InCity;
		gCityLoadedTick = GetTickCount() - 600000;  // already loaded: no wait before the first zoom
		gCityIdleCount = 0;
		gZoomStep = 0;
		gZoomSetFor = -1; gZoomChanged = false;
		LoaderArea::NewCity();  // test26/27
		gPhotoForSwitch = true;
		gViewZoomBeforePhoto = ViewZoomIndex();
		gViewRotationBeforePhoto = ViewRotation();  // test18
		gMeasureLoadTick = GetTickCount();  // 0.9.24: the measures of this photo count from now (was 0: "+634544453 ms")
		gLoaderDoneMs = 0;
		gFirstZoomStep = 0;
		return 1;
	}
	if (gRenderCount == 0) {  // 0.9.12: no html map assembled here either (only on request, cheat code "CityScope map")
		for (int32_t k = 0; k < gMapCount; ++k) { SelectMap(k, true); WriteManifest(true); Tiles::Close(); }
		Log(gZoom4WholeRun ? "Nothing to photograph: layers up to date (the html map follows)." : "Nothing to photograph: layers up to date. Html map: cheat code \"CityScope map\" whenever you want to see it.");
		return 0;
	}
	if (!gThumbsRun) { LendWriterCore("traversal"); }
	Log(gThumbsRun ? "Cities are opened, saved by the game, then closed. Esc key: stop after the current city."
		: "Cities are opened then closed WITHOUT saving. Esc key: stop after the current city.");
	PopupsOff(app);
	gTraversal = Traversal::LoadPending;
	gLoadPosted = false;
	if (!PostLoadNextCity()) { gCancel = true; FinishTraversal(); return -1; }
	return 1;
}

// Loads the next city (from the message posted to ourselves, in the region view).
static void LoadNextCity()
{
	gLoadPosted = false;
	if (gTraversal != Traversal::LoadPending) { return; }
	cISC4App* app = GetApp();
	if (!app) { FinishTraversal(); return; }
	if (app->GetCity()) { Log("A city is already open: load skipped."); return; }
	while (gCityIndex < gCityCount && !gCancel) {
		RegionCity& c = gCities[gCityIndex];
		if (!c.render) { ++gCityIndex; continue; }
		const int32_t number = gRenderDone + 1;
		cISC4Region* region = app->GetRegion();
		cISC4RegionalCity** pp = region ? region->GetCity(static_cast<uint32_t>(c.x), static_cast<uint32_t>(c.z)) : nullptr;
		if (!pp || !*pp) { Log("City %d/%d (%d, %d) not found: skipped.", number, gRenderCount, c.x, c.z); ++gCitiesFailed; ++gRenderDone; ++gCityIndex; continue; }
		FixedString path("");
		(*pp)->GetCitySaveFilePath(path);
		if (path.Strlen() == 0) { Log("City %d/%d (%d, %d) without a file: skipped.", number, gRenderCount, c.x, c.z); ++gCitiesFailed; ++gRenderDone; ++gCityIndex; continue; }
		Log("City %d/%d (%d, %d) \"%s\": loading %s", number, gRenderCount, c.x, c.z, c.name, path.ToChar());
		{ char where[112]; wsprintfA(where, "city %d/%d \"%.60s\"", number, gRenderCount, c.name); MemWatch::Where(where); }  // test28
		cIGZString* gamePath = CreateGameString(path.ToChar());
		if (!gamePath) { Log("  cannot create the path for the game: traversal stopped."); gCancel = true; break; }
		gMeasureLoadTick = GetTickCount();
		gLoaderDoneMs = 0;
		if (gLoadingScreen) {	// 0.9.27: the loading screen hides the cities opening and closing
			const bool wasShown = Loading::IsShown();
			if (wasShown || Loading::Show(gFrameWork, app)) {
				char line[96];
				wsprintfA(line, gThumbsRun ? "Updating the thumbnail of city %d of %d, Esc to stop" : "Photographing city %d of %d, Esc to stop", number, gRenderCount);
				Loading::SetText("Preparing your region", line);
				Loading::Keep(app);
				if (!wasShown) { Log("Loading screen shown."); }
			}
			else if (!gLoadingWarned) {
				gLoadingWarned = true;
				Log("Loading screen: its window is missing from CityScope.dat (old file in Plugins?): cities shown as they open.");
			}
		}
		MuteGameSound();  // 0.9.28
		ForceDayOnly();  // 0.9.26: opened by day, whatever the hour it was saved at
		const bool loaded = app->LoadCity(*gamePath, reinterpret_cast<intptr_t>(pp));
		if (gVerbose) { Log("  measure: LoadCity returned in %u ms", GetTickCount() - gMeasureLoadTick); }
		Tiles::NoteGameThreads(GetCurrentThreadId(), LoaderThreadHandle(), gVerbose);  // test10: the threads the game created
		Tiles::KeepGameThreadsOnTheirCores();                                          // while loading, put back at once
		gamePath->Release();
		if (loaded) {
			int32_t mode = -1;
			bool night = false;
			char lights[96];
			lights[0] = 0;
			if (!gThumbsRun) { PutOutBuildingLights(lights); }  // test24; the thumbnails run saves the cities: not there
			if (CityClock(&mode, &night)) { Log("  clock: %s, night %s%s", TimeModeName(mode), night ? "YES (street lamps may be lit)" : "no", lights); }
			else if (lights[0]) { Log("  %s", lights + 2); }
		}
		if (!loaded) {
			Log("  load refused by the game: city skipped.");
			++gCitiesFailed;
			++gRenderDone;
			++gCityIndex;
			continue;
		}
		PauseCitySimulation(app);
		gTraversal = Traversal::InCity;
		gCityLoadedTick = GetTickCount();
		gCityIdleCount = 0;
		gZoomStep = 0;
		SkipUnneededZooms(c);
		gFirstZoomStep = gZoomStep;
		gZoomSetFor = -1; gZoomChanged = false;
		LoaderArea::NewCity();  // test26/27
		gThumbsStep = 0;
		return;
	}
	FinishTraversal();
}

// 0.9.24: past the zooms (maps) this city does not need
static void SkipUnneededZooms(const RegionCity& c)
{
	while (gZoomStep < gMapCount && !(c.need & (1 << gZoomStep))) { ++gZoomStep; }
}

// Called on idle while a city of the traversal is open: wait, export, go back to the region.
// Called on idle while a city of the traversal is open: wait, photograph it at each zoom (one map per zoom, a short
// pause between two zooms so that the game can load the models of the next one), go back to the region.
// Projected position of the city centre in the region image at `resolution` (region origin = pixel 0, 0), in view
// rotation `rotation` (test18).
static void CityCentrePixel(const RegionCity& c, int32_t zoom, int32_t resolution, float& px, float& py, int32_t rotation = 0)
{
	const int32_t zoomIndex = zoom - 1;
	const float tilePixels = static_cast<float>(reinterpret_cast<const int32_t*>(kZoomPixelTable)[zoomIndex]) * static_cast<float>(resolution) / 100.0f;
	const float sinPitch = Sin(reinterpret_cast<const float*>(kZoomPitchTable)[zoomIndex]);
	float yc = 0, ys = 0;
	YawCosSin(rotation, yc, ys);
	const float edge = tilePixels / (AbsF(yc) + AbsF(ys));
	const float centreTilesX = static_cast<float>(c.x * 64 + c.size * 32);
	const float centreTilesZ = static_cast<float>(c.z * 64 + c.size * 32);
	px = centreTilesX * edge * yc - centreTilesZ * edge * ys;
	py = (centreTilesX * edge * ys + centreTilesZ * edge * yc) * sinPitch;
}


// 0.9.28 "CityScope thumbnails": in each city, the game's loader done, its view at zoom 1 (the scale of the region
// thumbnails) and loaded, the zoom the city was saved with put back, then the game's own save (it redraws the city's region
// thumbnail), back to the region. The city's CityScope photos that were current stay so (new date and fingerprint).
static void ThumbsCityIdle(cISC4App* app)
{
	RegionCity& c = gCities[gCityIndex];
	const uint32_t now = GetTickCount();
	if (gCityIdleCount < 1) { return; }
	if (!app->GetCity()) { Log("  no city open: thumbnail not updated."); ++gCitiesFailed; gThumbsStep = 3; }
	if (gThumbsStep == 0) {	// the game's loader done after the load
		static uint32_t armedFor = 0;
		if (armedFor != gCityLoadedTick || gCityIdleCount == 1) { armedFor = gCityLoadedTick; LoaderWaitStart(now); }
		const int32_t r = LoaderWaitStep(ReadLoader(), now);
		if (r == 0) { return; }
		LoaderWaitEnd("after loading");
		gThumbsPlayerZoom = ViewZoomIndex();
		gZoomChanged = gThumbsPlayerZoom > 0 && SetViewZoom(0);
		gZoomSetTick = now;
		gZoomSetIdles = 0;
		LoaderWaitStart(now);
		gThumbsStep = 1;
		return;
	}
	if (gThumbsStep == 1) {	// at zoom 1 and loaded (same test as before a photo)
		if (gZoomChanged) {
			++gZoomSetIdles;
			int32_t r = LoaderWaitStep(ReadLoader(), now);
			if (r == 1 && (gZoomSetIdles < 2 || now - gZoomSetTick < 200)) { r = 0; }
			if (r == 0) { return; }
			LoaderWaitEnd("zoom 1");
			gZoomChanged = false;
		}
		if (gThumbsPlayerZoom > 0) { SetViewZoom(gThumbsPlayerZoom); }  // saved with the zoom it had; the save at the next idle
		gThumbsStep = 2;
		return;
	}
	if (gThumbsStep == 2) {	// the game's save
		Watchdog::Arm(false);  // a long save is not a freeze
		const uint32_t t0 = GetTickCount();
		if (!app->SaveCity(false)) { Log("  the game's save failed: thumbnail not updated."); ++gCitiesFailed; }
		else {
			++gThumbsSaved;
			const int32_t keep = gThumbsKeep ? gThumbsKeep[gCityIndex] : 0;
			c.fileOk = c.path[0] && GetFileStamp(c.path, c.fileTime, &c.fileSize);
			for (int32_t k = 0; k < gMapCount && c.fileOk; ++k) {
				if (!(keep & (1 << k))) { continue; }
				SelectMap(k, false);
				UpdateState(c);
				Fingerprint::Save(gRegionFolder, c.x, c.z, c.path);
			}
			if (keep && c.fileOk) { ++gThumbsKept; }
			Log("  saved by the game in %u ms (region thumbnail redrawn)%s", GetTickCount() - t0, keep && c.fileOk ? "; its CityScope photos stay up to date." : ".");
		}
	}
	gThumbsStep = 0;
	++gCityIndex;
	++gRenderDone;
	gTraversal = Traversal::Returning;
	Log("  back to the region");
	gMeasureReturnTick = GetTickCount();
	if (!app->RequestGoToRegionView(false)) {
		Log("  the game refuses to go back to the region: stopped (go back to the region yourself).");
		gCancel = true;
		FinishTraversal();
	}
}

static void TraversalCityIdle()
{
	LoaderMeasureIdle();
	if (gDaylightHold) { return; }  // 1.1.0: the city is saved, then set to Day Only, before its first zoom (SwitchIdle)
	cISC4App* app = GetApp();
	if (!app) { return; }
	++gCityIdleCount;
	if (gThumbsRun) { ThumbsCityIdle(app); return; }
	RegionCity& c = gCities[gCityIndex];
	// 0.9.7: no fixed wait. Before the first photo, the game's background loader must have finished (a fraction of a
	// second after LoadCity), WaitMs being only a ceiling in case it never says so; the next zooms follow at the next idle
	// (photos taken at once proved as complete as late ones: their differences are animations).
	if (!gCancel && gCityIdleCount < 1) { return; }
	if (!gCancel && gZoomStep == gFirstZoomStep && gZoomSetFor != gZoomStep) {
		// 0.9.28: as long as the loader shows progress (WaitMs without any change at most, 60 s in all)
		const LoaderState l = ReadLoader();
		const uint32_t now = GetTickCount();
		static uint32_t armedFor = 0;  // gCityLoadedTick of the load this wait was started for
		if (armedFor != gCityLoadedTick || gCityIdleCount == 1) { armedFor = gCityLoadedTick; LoaderWaitStart(now); }
		const int32_t r = LoaderWaitStep(l, now);
		if (r == 0) { return; }
		LoaderWaitEnd("after loading");
		if (r < 0 && gWaitMs > 0) {
			++gPhotosWhileLoading;
			Log("  game loader not done after %u ms (%s): photo taken anyway", now - gWaitStartTick,
				r == -1 ? "no progress for WaitMs" : "60 s limit");
		}
	}
	// 0.9.12: the game's view at the zoom of the photo, then wait until the game has loaded it (WaitMs at most)
	if (!gCancel && app->GetCity() && gZoomStep < gMapCount) {
		const int32_t want = gMapZooms[gZoomStep] - 1;
		const int32_t wantRotation = gMapRotations[gZoomStep];  // test18: the view rotation of the photo too
		const bool rotations = gRotationMask != 1;
		char asked[40];
		if (rotations) { wsprintfA(asked, "zoom %d rotation %d", want + 1, wantRotation + 1); } else { wsprintfA(asked, "zoom %d", want + 1); }
		const uint32_t now = GetTickCount();
		if (gZoomSetFor != gZoomStep) {
			const int32_t current = ViewZoomIndex(), currentRotation = ViewRotation();
			if (gZoomStep == gFirstZoomStep && gVerbose) {
				if (rotations || currentRotation != 0) { Log("  view of the game at zoom %d, rotation %d", current + 1, currentRotation + 1); }
				else { Log("  view of the game at zoom %d", current + 1); }
			}
			gZoomSetFor = gZoomStep;
			const bool zoomChanged = current >= 0 && current != want && SetViewZoom(want);
			const bool rotationChanged = currentRotation >= 0 && currentRotation != wantRotation && SetViewRotation(wantRotation);
			LoaderArea::Ask(want, wantRotation, now);  // test27: the whole city to the game's loader, once the game has taken them
			const bool sent = LoaderArea::TrySend(now);
			gZoomChanged = zoomChanged || rotationChanged || sent || LoaderArea::Pending();
			gZoomSetTick = now;
			gZoomSetIdles = 0;
			LoaderWaitStart(now);
			if (gZoomChanged) { return; }
		}
		if (gZoomChanged) {
			if (LoaderArea::Pending()) {  // test27: the game has not taken the zoom and rotation yet
				if (LoaderArea::TrySend(now)) {  // whole city sent: the wait for the loader starts again from the next idle
					gZoomSetTick = now;
					gZoomSetIdles = 0;
					LoaderWaitStart(now);
					return;
				}
				if (LoaderArea::Pending()) { return; }
			}
			if (LoaderArea::Watch()) {  // test28: the address space ran low: the game's area sent back, its loading waited for
				gZoomSetTick = now;
				gZoomSetIdles = 0;
				LoaderWaitStart(now);
				return;
			}
			// 0.9.28: the same complete test as before the first photo (state 2, nothing in progress, no command), seen on 2
			// idles in a row, as long as the loader shows progress (WaitMs without any change at most, 60 s in all). Before,
			// a fixed ceiling of WaitMs: large cities were photographed while still loading (models of a lower zoom).
			++gZoomSetIdles;
			const LoaderState l = ReadLoader();
			const uint32_t waited = now - gZoomSetTick;
			int32_t r = LoaderWaitStep(l, now);
			if (r == 1 && (gZoomSetIdles < 2 || waited < 200)) { r = 0; }
			if (r == 0) { return; }
			LoaderWaitEnd(asked);
			const int32_t atZoom = ViewZoomIndex(), atRotation = ViewRotation();
			char at[40];
			if (rotations) { wsprintfA(at, "zoom %d rotation %d (asked %s)", atZoom + 1, atRotation + 1, asked); } else { wsprintfA(at, "zoom %d (asked %d)", atZoom + 1, want + 1); }
			if (r < 0 && gWaitMs > 0) {
				++gPhotosWhileLoading;
				char text[160];
				LoaderText(l, text, sizeof(text));
				Log("  view at %s: game still loading after %u ms (%s; %s), photo taken anyway", at, waited,
					r == -1 ? "no progress for WaitMs" : (LoaderArea::gSent ? "5 min limit" : "60 s limit"), text);
			}
			else if (gVerbose) { Log("  view at %s: game ready after %u ms", at, waited); }
			gZoomChanged = false;
		}
	}
	if (!gCancel && app->GetCity() && gZoomStep < gMapCount) {
		const int32_t k = gZoomStep;
		SelectMap(k, true);
		char base[48];
		wsprintfA(base, "city_%03d_%03d", c.x, c.z);
		// projected position of the city centre in the region image (region origin = pixel 0, 0)
		const int32_t resolution = CityResolution(c);  // the city's own pixel grid (the region grid at this resolution)
		float px = 0, py = 0;
		CityCentrePixel(c, gTraversalZoom, resolution, px, py, gTraversalRotation);
		const int32_t ix = FloorToInt(px), iy = FloorToInt(py);
		Tiles::BeginCity(c.x, c.z, resolution);
		LoaderArea::LogPhoto(gMapZooms[k] - 1);  // test26
		const bool ok = RunExport(gTraversalZoom, gRegionFolder, base, false, &c.picture, px - static_cast<float>(ix), py - static_cast<float>(iy),
			true, ix, iy, resolution, gTraversalRotation);
		const int32_t layerTiles = Tiles::EndCity();  // written in the background (finished before the end of the traversal)
		if (ok && c.fileOk) { UpdateState(c); Fingerprint::Save(gRegionFolder, c.x, c.z, c.path); }
		if (ok && gTraversalZoom == 4) { SaveBorder(gRegionFolder, c.x, c.z); }
		if (gVerbose) { Log("  %s: city layer %d tiles", MapLabel(k), layerTiles); }
		Tiles::Close();
		c.exported = (k == gFirstZoomStep || c.exported) && ok;
		++gZoomStep;
		SkipUnneededZooms(c);
		if (gZoomStep < gMapCount) {  // next zoom after a short pause
			gCityLoadedTick = GetTickCount();
			gCityIdleCount = 0;
			return;
		}
		if (c.exported) { ++gCitiesExported; } else { ++gCitiesFailed; }
	}
	if (gPhotoForSwitch) {  // change of city: the rest (save, departure) is done by SwitchIdle
		gPhotoForSwitch = false;
		gPhotoForSwitchDone = true;
		++gRenderDone;
		gTraversal = Traversal::Idle;
		return;
	}
	if (gVerbose) {	// only what is out of the ordinary
		const LoaderState l = ReadLoader();
		if (!l.found) { Log("  measure: summary: no background loader in this city (-backgroundLoader:off option?)"); }
		else if (!gLoaderDoneMs) { Log("  measure: summary: loader NOT done when leaving the city"); }
		const uint32_t blocked = Tiles::TakeWriteBlockedMs();
		if (blocked) { Log("  measure: layers: photos held %u ms (tile memory full, waiting for the writer)", blocked); }
	}
	++gCityIndex;
	++gRenderDone;
	gTraversal = Traversal::Returning;
	Log("  back to the region without saving");
	gMeasureReturnTick = GetTickCount();
	if (!app->RequestGoToRegionView(false)) {
		Log("  the game refuses to go back to the region: traversal stopped (go back to the region yourself, WITHOUT saving).");
		gCancel = true;
		FinishTraversal();
	}
}

static void OnRegionReady()
{
	if (gTraversal != Traversal::Returning) { return; }
	if (gVerbose) { Log("  measure: back to the region in %u ms", GetTickCount() - gMeasureReturnTick); }
	if (gCancel || gRenderDone >= gRenderCount) { FinishTraversal(); return; }
	gTraversal = Traversal::LoadPending;
	if (!PostLoadNextCity()) { gCancel = true; FinishTraversal(); }
}


// ------------------------------------------------------------------------
// Change of city: query tool click on a neighbour -> confirmation -> photo (optional) -> save -> region -> load
// ------------------------------------------------------------------------
enum class Switch { None, Ask, Asking, Photo, SaveFirst, Daylight, Photographing, Save, Leave, Leaving, LoadPosted };
static Switch gSwitch = Switch::None;
static int32_t gDaylightStep = 0;    // 1.1.0: 0 Day Only to set, 1 waiting for the game's day, 2 a few idles more, 3 the water redone
static uint32_t gDaylightTick = 0;
static int32_t gDaylightIdles = 0;
static Neighbours::City gSwitchTarget;
static int32_t gSwitchCity = -1;   // index of the city left in gCities (photo done), else -1
static uint32_t gSwitchTick = 0;

// From the query tool's mouse handler: only notes the request.
static void OnNeighbourClicked(const Neighbours::City& c)
{
	if (gSwitch != Switch::None) { return; }
	if (gTraversal != Traversal::Idle && gTraversal != Traversal::Finalizing) { Log("No change of city during a traversal."); return; }
	gSwitchTarget = c;
	gSwitch = Switch::Ask;
}

static void EndSwitchScreen()
{
	if (!gSwitchScreen) { return; }
	gSwitchScreen = false;
	if (Loading::IsShown()) { Loading::Hide(); Log("Loading screen hidden (change of city)."); }
}

static void CancelSwitch(const char* why)
{
	Log("Change of city cancelled: %s", why);
	gDaylightHold = false;
	EndSwitchScreen();
	if (gViewZoomBeforePhoto >= 0) { SetViewZoom(gViewZoomBeforePhoto); gViewZoomBeforePhoto = -1; }
	if (gViewRotationBeforePhoto >= 0 && ViewRotation() != gViewRotationBeforePhoto) { SetViewRotation(gViewRotationBeforePhoto); }  // test18
	gViewRotationBeforePhoto = -1;
	if (Confirm::IsOpen()) { Confirm::Close(); }
	if (gSwitchCity >= 0 || gPhotoForSwitchDone) { gPhotoForSwitchDone = false; gSwitchCity = -1; FinishTraversal(); }
	gSwitch = Switch::None;
}

// 1.1.0: end of the photo before leaving: the city was saved before it, so it is left without being saved again,
// whatever happened (Esc, photo impossible): nothing done to it for the photo is kept. complete: every zoom photographed.
static void EndPhotoAndLeave(bool complete)
{
	if (complete && gSwitchCity >= 0 && gSwitchCity < gCityCount) {
		// its pictures show the city as saved before the photo: date and fingerprint of that file for every map
		RegionCity& c = gCities[gSwitchCity];
		c.fileOk = c.path[0] && GetFileStamp(c.path, c.fileTime, &c.fileSize);
		for (int32_t k = 0; k < gMapCount && c.fileOk; ++k) {
			SelectMap(k, false);
			UpdateState(c);
			Fingerprint::Save(gRegionFolder, c.x, c.z, c.path);
		}
	}
	gDaylightHold = false;
	gPhotoForSwitch = gPhotoForSwitchDone = false;
	gViewZoomBeforePhoto = gViewRotationBeforePhoto = -1;  // not put back: the city is not saved again
	gSwitchCity = -1;
	FinishTraversal();  // the player's day/night setting back; the maps are assembled in the background meanwhile
	Log("Back to the region without saving again (the city was saved before its photo).");
	gSwitch = Switch::Leave;
	gSwitchTick = GetTickCount();
}

static void SwitchIdle()
{
	if (gSwitch == Switch::None || gSwitch == Switch::Leaving || gSwitch == Switch::LoadPosted) { return; }
	cISC4App* app = GetApp();
	if (!app || !app->GetCity()) { CancelSwitch("no city open any more."); return; }
	char name[128];
	if (gSwitchTarget.name[0]) { StrCopy(name, sizeof(name), gSwitchTarget.name); } else { wsprintfA(name, "(%d, %d)", gSwitchTarget.x, gSwitchTarget.z); }
	switch (gSwitch) {
	case Switch::Ask: {
		char question[200];
		wsprintfA(question, "Go to \"%s\"?", name);
		const bool nothing = gOccCounting && OccupantChanges() == 0;
		const bool assembling = gTraversal != Traversal::Idle;  // 0.9.26: no more silent wait for the end of an assembly
		const char* photoLine = assembling ? "A map is being assembled: no photo possible now."
			: (nothing ? "Nothing built or removed: photo only if outdated." : "A photo updates its picture for CityScope.");
		// 0.9.28: save and go / save, photograph and go / go without saving / cancel
		const char* lines[5] = { "Change city", "", question, photoLine, "Without saving, the unsaved changes are lost." };
		const char* buttons[4] = { "Save and go", "Save, photograph and go", "Go without saving", "Cancel" };
		if (!Confirm::Open(gFrameWork, app, lines, buttons)) {
			CancelSwitch("confirmation window not found (CityScope.dat missing from Plugins?).");
			return;
		}
		char logName[400];
		Log("Change of city to (%d, %d) \"%s\": confirmation asked.", gSwitchTarget.x, gSwitchTarget.z, LogText(name, logName, sizeof(logName)));
		gSwitch = Switch::Asking;
		return;
	}
	case Switch::Asking: {
		int32_t r = Confirm::Result();
		if (r == 0 && (GetAsyncKeyState(0x1B) & 0x8000) != 0) { r = 4; }  // Esc: Cancel
		if (r == 0) { return; }
		Confirm::Close();
		if (r == 4) { Log("Change of city: \"Cancel\"."); gSwitch = Switch::None; return; }
		if (r == 3) {	// 0.9.28: the changes since the last save are dropped: no save, no photo (the pictures show the saved file)
			Log("Change of city: \"Go without saving\" (no save, no photo).");
			gViewZoomBeforePhoto = -1;
			gViewRotationBeforePhoto = -1;
			gSwitchCity = gSwitchUnchanged = -1;
			gSwitch = Switch::Leave;
			gSwitchTick = GetTickCount();
			return;
		}
		if (r == 1) { Log("Change of city: \"Save and go\" (no photo)."); gSwitch = Switch::Save; return; }
		Log("Change of city: \"Save, photograph and go\".");
		gSwitch = Switch::Photo;
		return;
	}
	case Switch::Photo: {
		// 0.9.26: a map still being assembled (its threads read the layers a photo would rewrite): no photo, no waiting
		if (gTraversal != Traversal::Idle) {
			Log("Photo before leaving: skipped, a CityScope map is being assembled (the city will be photographed by the next CityScope traversal that covers it).");
			gSwitch = Switch::Save;
			return;
		}
		gPhotoForSwitchDone = false;
		gCancel = false;
		gSwitchUnchanged = -1;
		if (gLoadingScreen && Loading::Show(gFrameWork, app)) {	// 0.9.28: until the chosen city is opened
			char title[200];
			wsprintfA(title, "Going to %s", name);
			Loading::SetText(title, "Photographing your city before moving");
			Loading::Keep(app);
			gSwitchScreen = true;
			Log("Loading screen shown (change of city).");
		}
		gCheckUnchanged = true;
		StartTraversal(gButtonZooms, 2);
		gCheckUnchanged = false;
		if (gTraversal != Traversal::InCity) {
			if (gSwitchUnchanged < 0) { Log("Photo impossible: leaving without a photo."); }
			gSwitch = Switch::Save;
			return;
		}
		gSwitchCity = gCityIndex;
		// 1.1.0: saved first, then photographed as in a traversal (Day Only, as its cities are opened), left without
		// being saved again
		gDaylightHold = true;
		gSwitch = Switch::SaveFirst;
		return;
	}
	case Switch::SaveFirst: {	// 1.1.0: the city as the player left it, before its photo
		Log("Saving the city before its photo...");
		Watchdog::Arm(false);  // a long save is not a freeze (armed again at the next idle)
		const uint32_t t0 = GetTickCount();
		if (!app->SaveCity(false)) { CancelSwitch("the save failed (the city stays open)."); return; }
		Log("  city saved in %u ms.", GetTickCount() - t0);
		if (gSwitchCity >= 0 && gSwitchCity < gCityCount) {	// the photo shows this file: its date read again
			RegionCity& c = gCities[gSwitchCity];
			c.fileOk = c.path[0] && GetFileStamp(c.path, c.fileTime, &c.fileSize);
		}
		gDaylightStep = 0;
		gSwitch = Switch::Daylight;
		return;
	}
	case Switch::Daylight: {	// 1.1.0: Day Only set as the game's command does it, then the photo released
		const uint32_t now = GetTickCount();
		if (gCancel) { gCancel = false; Log("Esc key: no photo (the city is already saved)."); EndPhotoAndLeave(false); return; }
		if (gDaylightStep == 0) {
			// 1.1.0: from here the city is as one opened by a traversal: its simulation paused, no neighbors
			// around it (none in a traversal: their pictures and textures freed, camera free), then Day Only
			MemWatch::Where("photo before leaving");
			PauseCitySimulation(app);
			if (gNeighboursReady) { Neighbours::OnCityClosing(); }
			int32_t mode = -1;
			bool night = false;
			CityClock(&mode, &night);
			if (!SetCityDayOnly()) { Log("  the city's clock was not found: no photo (the city is already saved)."); EndPhotoAndLeave(false); return; }
			Log("  Day Only set in the city as the game's own command sets it (clock before: %s, night %s).", TimeModeName(mode), night ? "yes" : "no");
			gDaylightTick = now;
			gDaylightIdles = 0;
			gDaylightStep = 1;
			return;
		}
		if (gDaylightStep == 1) {	// the clock, then the game's lighting (which tells "end of night" at night) at day
			bool night = true;
			CityClock(nullptr, &night);
			int32_t red = -1;
			const bool day = LightingSaysDay(&red);
			if (night || !day) {
				if (now - gDaylightTick < 10000) { return; }
				Log("  the city did not turn to day within 10 s (clock night %s, light of the game %d %% red): photographed as it is.", night ? "yes" : "no", red);
			}
			gDaylightIdles = 0;
			gDaylightStep = 2;
			return;
		}
		if (gDaylightStep == 2) {	// a few idles more: "end of night" (at night), posted by the lighting, handled (street lamps, vehicles)
			if (++gDaylightIdles < 3 || now - gDaylightTick < 300) { return; }
			char lights[96];
			PutOutBuildingLights(lights);  // the game has put them out (lot developer): counted, the rest put out
			const int32_t props = PutOutNightProps();
			char propsText[128];  // 1.1.0: was 80, the longest text cut ("left to the .")
			if (props >= 0) { wsprintfA(propsText, "night props set to day at once (%d props)", props); }
			else { StrCopy(propsText, sizeof(propsText), props == -1 ? "night props: the game's code is not as expected (another plugin?), left to the game" : "night props: no prop developer"); }
			int32_t red = -1;
			LightingSaysDay(&red);
			Log("  city in Day Only after %u ms (light of the game %d %% red)%s; %s.", now - gDaylightTick, red, lights, propsText);
			RefreshTerrainWater();  // the water colours redone by the game at the next frame, at the light of the photos
			gDaylightIdles = 0;
			gDaylightStep = 3;
			return;
		}
		if (++gDaylightIdles < 2) { return; }
		gDaylightHold = false;
		gCityLoadedTick = now;  // the photo waits for the game's loader as after an opening (models of the buildings put out)
		gCityIdleCount = 0;
		gSwitch = Switch::Photographing;
		return;
	}
	case Switch::Photographing:
		if (!gPhotoForSwitchDone) {
			if (gTraversal == Traversal::Idle) { EndPhotoAndLeave(false); }  // stopped without finishing
			return;
		}
		gPhotoForSwitchDone = false;
		{	// 1.1.0: already saved: left without saving again, Esc included
			const bool cancelled = gCancel;
			gCancel = false;
			if (cancelled) { Log("Esc key during the photo: leaving all the same (the city is already saved)."); }
			EndPhotoAndLeave(!cancelled && gSwitchCity >= 0 && gSwitchCity < gCityCount && gCities[gSwitchCity].exported);
		}
		return;
	case Switch::Save: {
		{	// the player's zoom and (test18) view rotation, saved with the city
			const bool zoomBack = gViewZoomBeforePhoto >= 0 && ViewZoomIndex() != gViewZoomBeforePhoto;
			const bool rotationBack = gViewRotationBeforePhoto >= 0 && ViewRotation() != gViewRotationBeforePhoto;
			if (zoomBack) { SetViewZoom(gViewZoomBeforePhoto); }
			if (rotationBack) { SetViewRotation(gViewRotationBeforePhoto); }
			gViewZoomBeforePhoto = gViewRotationBeforePhoto = -1;
			if (zoomBack || rotationBack) { return; }  // saved at the next idle, the view settled
		}
		Log("Saving the city before leaving...");
		Watchdog::Arm(false);  // 0.9.24: a long save is not a freeze (armed again at the next idle)
		const uint32_t t0 = GetTickCount();
		if (!app->SaveCity(false)) { CancelSwitch("the save failed (the city stays open)."); return; }
		Log("  city saved in %u ms.", GetTickCount() - t0);
		if (gSwitchUnchanged >= 0 && gSwitchUnchanged < gCityCount) {
			// 0.9.20: nothing changed: its pictures still show the city just saved (new date and fingerprint kept)
			RegionCity& c = gCities[gSwitchUnchanged];
			c.fileOk = c.path[0] && GetFileStamp(c.path, c.fileTime, &c.fileSize);
			for (int32_t k = 0; k < gMapCount && c.fileOk; ++k) {
				SelectMap(k, false);
				UpdateState(c);
				Fingerprint::Save(gRegionFolder, c.x, c.z, c.path);
			}
			Log("  its pictures are kept as up to date (nothing changed).");
			gSwitchUnchanged = -1;
		}
		gSwitch = Switch::Leave;
		gSwitchTick = GetTickCount();
		return;
	}
	case Switch::Leave:
		Log("Back to the region (city already saved, or left without saving).");
		gSwitch = Switch::Leaving;
		if (!app->RequestGoToRegionView(false)) { Log("  the game refuses to go back to the region: change of city cancelled."); gSwitch = Switch::None; EndSwitchScreen(); }
		return;
	default:
		return;
	}
}

static bool PostSelfMessage(uint32_t type)
{
	cIGZMessage2Standard* msg = nullptr;
	if (gCOM && gMS2 && gSelfTarget
		&& gCOM->GetClassObject(GZCLSID_cRZMessage2Standard, GZIID_cIGZMessage2Standard, reinterpret_cast<void**>(&msg)) && msg) {
		msg->SetType(type);
		gMS2->GeneralMessagePostToTarget(msg, gSelfTarget);
		msg->Release();
		return true;
	}
	return false;
}

// In the region view after leaving: the chosen city is loaded from a message (LoadCity must not run from OnIdle).
static void OnRegionReadyForSwitch()
{
	if (gSwitch != Switch::Leaving) { return; }
	gSwitch = Switch::LoadPosted;
	if (!PostSelfMessage(kMsgSwitchLoad)) { Log("ERROR: internal message impossible: city load cancelled."); gSwitch = Switch::None; }
}

static void LoadSwitchTargetBody()
{
	if (gSwitch != Switch::LoadPosted) { return; }
	gSwitch = Switch::None;
	cISC4App* app = GetApp();
	cISC4Region* region = app ? app->GetRegion() : nullptr;
	if (!app || !region || app->GetCity()) { Log("Cannot load the chosen city."); return; }
	cISC4RegionalCity** pp = region->GetCity(static_cast<uint32_t>(gSwitchTarget.x), static_cast<uint32_t>(gSwitchTarget.z));
	if (!pp || !*pp) { Log("City (%d, %d) not found in the region.", gSwitchTarget.x, gSwitchTarget.z); return; }
	FixedString path("");
	(*pp)->GetCitySaveFilePath(path);
	if (path.Strlen() == 0) { Log("City (%d, %d) without a file: staying in the region.", gSwitchTarget.x, gSwitchTarget.z); return; }
	cIGZString* gamePath = CreateGameString(path.ToChar());
	if (!gamePath) { Log("Cannot create the city path."); return; }
	Log("Loading (%d, %d): %s (%u ms after leaving).", gSwitchTarget.x, gSwitchTarget.z, path.ToChar(), GetTickCount() - gSwitchTick);
	RestoreTimeMode();  // 0.9.26: the player's city opens with the player's day/night setting
	const bool loaded = app->LoadCity(*gamePath, reinterpret_cast<intptr_t>(pp));
	gamePath->Release();
	if (!loaded) { Log("  load refused by the game."); }
}

// 0.9.28: the "Going to ..." screen stays until the chosen city is opened (or the change of city fails)
static void LoadSwitchTarget()
{
	LoadSwitchTargetBody();
	EndSwitchScreen();
}

// ------------------------------------------------------------------------
// Region view button (the Internet button turned into "CityScope" by the DAT)
// ------------------------------------------------------------------------

template <typename R, typename... A>
static R WinCall(void* win, int slot, A... args)
{
	typedef R(__thiscall* Fn)(void*, A...);
	return (*reinterpret_cast<Fn* const*>(win))[slot](win, args...);
}

// 0.9.22: right click on a button of the city view (SC4-RightClick kit): the mouse message is read (never swallowed),
// the windows under the mouse found from the main window down, the action done on the next OnIdle.
// cIGZWin slots: GetParentWin 11, EnumChildren 32 (IID 0x22BA0121, cdecl callback), GetW/H/L/T 41-44, GetID 63, IsVisible 71.
namespace RightClick {
const uint32_t kIIDWin = 0x22BA0121, kIIDMouse = 0x1A0C615F, kRightUp = 11;
struct List { void* parent; void* list[64]; uint32_t count; };
List gList;
bool __cdecl Collect(void*, uint32_t, void* child, void* ctx)
{
	List* l = static_cast<List*>(ctx);
	if (child && WinCall<void*>(child, 11) == l->parent && l->count < 64) { l->list[l->count++] = child; }
	return true;
}
void AbsolutePos(void* w, int32_t& x, int32_t& y)
{
	x = y = 0;
	for (int depth = 0; w && depth < 16; ++depth) { x += WinCall<int32_t>(w, 43); y += WinCall<int32_t>(w, 44); w = WinCall<void*>(w, 11); }
}
bool Inside(void* w, int32_t x, int32_t y)
{
	int32_t ax, ay;
	AbsolutePos(w, ax, ay);
	return x >= ax && x < ax + WinCall<int32_t>(w, 41) && y >= ay && y < ay + WinCall<int32_t>(w, 42);
}
// every visible window under the point, from the main window down (into the last one at each level); visit -> true stops
typedef bool (*Visitor)(void* ctx, int depth, void* w);
void Walk(int32_t x, int32_t y, Visitor visit, void* ctx)
{
	cISC4App* app = GetApp();
	void* w = app ? app->GetMainWindow() : nullptr;
	for (int depth = 1; depth <= 12 && w; ++depth) {
		gList.parent = w;
		gList.count = 0;
		typedef bool(__cdecl * CollectFn)(void*, uint32_t, void*, void*);
		WinCall<bool>(w, 32, kIIDWin, static_cast<CollectFn>(&Collect), static_cast<void*>(&gList));
		void* next = nullptr;
		for (uint32_t i = 0; i < gList.count; ++i) {
			void* c = gList.list[i];
			if (!WinCall<bool>(c, 71) || !Inside(c, x, y)) { continue; }
			if (visit(ctx, depth, c)) { return; }
			next = c;
		}
		w = next;
	}
}
bool FindVisit(void* ctx, int, void* w) { return WinCall<uint32_t>(w, 63) == *static_cast<uint32_t*>(ctx); }
bool LogVisit(void* ctx, int depth, void* w)
{
	int32_t ax, ay;
	AbsolutePos(w, ax, ay);
	Log("    depth %d  id 0x%08X  at (%d, %d)  %d x %d", depth, WinCall<uint32_t>(w, 63), ax, ay, WinCall<int32_t>(w, 41), WinCall<int32_t>(w, 42));
	++*static_cast<int32_t*>(ctx);
	return false;
}
void OnMouseMessage(cIGZMessage2* msg)
{
	cISC4App* app = GetApp();
	if (!msg || !app || !app->GetCity() || !gNeighboursReady || (gTraversal != Traversal::Idle && gTraversal != Traversal::Finalizing)) { return; }
	void* m = nullptr;
	if (!msg->QueryInterface(kIIDMouse, &m) || !m) { return; }
	struct Point { int32_t x, y; } pt = { 0, 0 };
	typedef uint32_t(__thiscall * EventFn)(void*);
	typedef Point*(__thiscall * PosFn)(void*, Point*);
	const uint32_t event = (*reinterpret_cast<EventFn* const*>(m))[9](m);
	(*reinterpret_cast<PosFn* const*>(m))[10](m, &pt);
	static_cast<cIGZUnknown*>(m)->Release();
	if (event != kRightUp) { return; }
	if (gToggleButton == 0) {	// to find the button: the windows under the mouse, in the log
		Log("Right click at (%d, %d): windows under the mouse (to use one as ToggleButton in CityScope.ini):", pt.x, pt.y);
		int32_t count = 0;
		Walk(pt.x, pt.y, &LogVisit, &count);
		if (count == 0) { Log("    none found."); }
		return;
	}
	struct Ctx { uint32_t id; bool found; } ctx = { gToggleButton, false };
	Walk(pt.x, pt.y, [](void* c, int depth, void* w) { Ctx* k = static_cast<Ctx*>(c); if (FindVisit(&k->id, depth, w)) { k->found = true; return true; } return false; }, &ctx);
	if (ctx.found) { gTogglePending = true; }
}
}  // namespace RightClick

static bool ReadRegionSelection(int32_t& x, int32_t& z);

static void NeighboursAction(const char* source);  // test22: the CityScope button (right click) and its menu
static void OpenRegionMap(const char* source);      // test22
// test23: the button of the region panel (in place of the Internet button, 0.9.28 to test22) is dropped: the Internet
// button is left alone, CityScope is reached from its own button, bottom right of the region view

static void* gRegionRoot = nullptr;
static bool gRegionMapReady = false, gMapReadyDirty = true, gWasBusy = false;  // test23: a finished html map in the region

static void DetachRegionButton()
{
	Menu::Detach();  // test22
	if (gRegionRoot) { reinterpret_cast<cIGZUnknown*>(gRegionRoot)->Release(); }
	gRegionRoot = nullptr;
}

// 0.9.14: the city selected in the region view (its info window open). Region screen (window 0xEA659793, vtable 0xAB9260):
// +0x1A0 info window open, +0xE0 region view (vtable 0xAB9658) whose +0xE4 is the city record (+0x08 x, +0x0C z), frozen
// while the info window is open (the game's "Play" button reads the same record). Anything unexpected: no selection.
static bool ReadRegionSelection(int32_t& x, int32_t& z)
{
	const uint8_t* screen = static_cast<const uint8_t*>(gRegionRoot);
	if (!screen || *reinterpret_cast<const uint32_t*>(screen) != 0xAB9260 || screen[0x1A0] == 0) { return false; }
	const uint8_t* view = *reinterpret_cast<const uint8_t* const*>(screen + 0xE0);
	if (!view || *reinterpret_cast<const uint32_t*>(view) != 0xAB9658) { return false; }
	const uint8_t* record = *reinterpret_cast<const uint8_t* const*>(view + 0xE4);
	if (!record) { return false; }
	x = *reinterpret_cast<const int32_t*>(record + 0x08);
	z = *reinterpret_cast<const int32_t*>(record + 0x0C);
	return x >= 0 && z >= 0 && x < 4096 && z < 4096;
}

// test23: the region open in the region view has a finished html map (a zoom folder with its tiles.js, any zoom and
// view rotation): the "open the html map" item is greyed until then
static bool RegionHasMap()
{
	cISC4App* app = GetApp();
	cISC4Region* region = app ? app->GetRegion() : nullptr;
	if (!region || app->GetCity()) { return false; }
	const SC4String* regionName = region->GetName();
	const char* rawName = regionName ? reinterpret_cast<const cIGZString*>(regionName)->ToChar() : nullptr;
	char safeName[128], root[600], pattern[800], probe[800];
	SanitizeForPath(safeName, sizeof(safeName), rawName ? rawName : "Region");
	GetExportRoot(root, sizeof(root));
	wsprintfA(pattern, "%s%s\\zoom*", root, safeName);
	CS_FIND_DATA fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h == INVALID_HANDLE_VALUE) { return false; }
	bool found = false;
	do {
		if (!(fd.attr & 0x10)) { continue; }  // FILE_ATTRIBUTE_DIRECTORY
		wsprintfA(probe, "%s%s\\%s\\tiles.js", root, safeName, fd.name);
		found = GetFileAttributesA(probe) != 0xFFFFFFFF;
	} while (!found && FindNextFileA(h, &fd));
	FindClose(h);
	return found;
}

// test22: CityScope busy (a traversal, an html map, a change of city, or one of them requested): the menu greyed
static bool CityScopeBusy()
{
	return gTraversal != Traversal::Idle || gSwitch != Switch::None || gStartTraversalZoom != 0 || gRequestedZoom != 0 || gRequestedMap != 0
		|| gRequestedFull != 0 || gRequestedCity != 0 || gRequestedThumbs || gMapAfterTraversal != 0 || gCityMapAfterTraversal != 0;
}

// The neighbors of the city selected in the region view (else the Scope): the right click on the CityScope button and
// the first item of its menu (until test21: the click on the button of the region panel).
static void NeighboursAction(const char* source)
{
	if (gTraversal == Traversal::Finalizing) { Log("%s: ignored, a map is still being assembled.", source); return; }
	if (gTraversal != Traversal::Idle) { return; }
	gStartTraversalZoom = gButtonZooms;
	char zt[12];
	ZoomText(gButtonZooms, zt);
	int32_t sx = 0, sz = 0;
	if (ReadRegionSelection(sx, sz)) {  // 0.9.14: a city selected in the region view -> its neighbours (0.9.28: not the city)
		gSelectedX = sx;
		gSelectedZ = sz;
		gStartScope = 3;
		Log("%s: city (%d, %d) selected in the region view: traversal of that city and its neighbors at zoom %s scheduled.", source, sx, sz, zt);
	}
	else {
		gStartScope = -1;
		Log("%s: no city selected: traversal at zoom %s scheduled (%s).", source, zt, gScopeNeighbours ? "neighbors of the last city played" : "whole region");
	}
}

// test22: the html map of the region open in the player's browser (the menu, and the button of the region panel). The
// viewer and its list of maps are written again first (and the region's folders of before moved, as for a map).
static void OpenRegionMap(const char* source)
{
	cISC4App* app = GetApp();
	cISC4Region* region = app ? app->GetRegion() : nullptr;
	if (!region || app->GetCity()) { Log("%s: no region open.", source); return; }
	if (CityScopeBusy()) { Log("%s: ignored, CityScope is busy (traversal, html map or change of city).", source); return; }
	const SC4String* regionName = region->GetName();
	const char* rawName = regionName ? reinterpret_cast<const cIGZString*>(regionName)->ToChar() : nullptr;
	StrCopy(gRegionName, sizeof(gRegionName), rawName ? rawName : "Region");
	char safeName[128];
	SanitizeForPath(safeName, sizeof(safeName), gRegionName);
	RegionDir(gRegionDir, sizeof(gRegionDir), safeName);
	WriteRegionViewer(gRegionDir);
	gMapReadyDirty = true;  // test23: folders of before maybe moved in
	char path[800], logPath[800];
	StrCopy(path, sizeof(path), gRegionDir);
	StrAppend(path, sizeof(path), "viewer.html");
	const uintptr_t result = reinterpret_cast<uintptr_t>(ShellExecuteA(nullptr, "open", path, nullptr, nullptr, 1));
	if (result > 32) { Log("%s: html map of the region opened in the web browser (%s).", source, LogText(path, logPath, sizeof(logPath))); }
	else { Log("%s: the web browser did not open %s (error %u): open it yourself.", source, LogText(path, logPath, sizeof(logPath)), static_cast<uint32_t>(result)); }
}

// test22: the items of the menu
static void MenuAction(int action, const char* source)
{
	if (action != Menu::kMap && action != Menu::kRotations && CityScopeBusy()) { Log("%s: ignored, CityScope is busy.", source); return; }
	switch (action) {
	case Menu::kNeighbours:
		NeighboursAction("CityScope menu, neighbors of the selected city");
		break;
	case Menu::kRegion: {
		gRequestedZoom = gButtonZooms;
		gRequestedScope = 0;
		char zt[12];
		ZoomText(gButtonZooms, zt);
		Log("CityScope menu, update of the region: the cities changed since their last photo, at zoom %s.", zt);
		break;
	}
	case Menu::kFull:
		gRequestedFull = gButtonZooms;
		Log("CityScope menu: full region render requested.");
		break;
	case Menu::kMap:
		OpenRegionMap("CityScope menu");
		break;
	case Menu::kRotations:
		if (CityScopeBusy()) { Log("%s: view rotations not changed, CityScope is busy.", source); break; }
		RotationsCheat(gRotationMask == 1 ? "CityScope rotations all" : "CityScope rotations 1");
		Menu::Update(CityScopeBusy(), gRotationMask != 1, gRegionMapReady);
		break;
	default:
		break;
	}
}

// test22: right click on the CityScope button (the game's mouse messages, as the right click on the mayor button)
static void RegionRightClick(cIGZMessage2* msg)
{
	cISC4App* app = GetApp();
	if (!msg || !app || app->GetCity() || !app->GetRegion()) { return; }
	void* m = nullptr;
	if (!msg->QueryInterface(0x1A0C615F, &m) || !m) { return; }
	struct Point { int32_t x, y; } pt = { 0, 0 };
	typedef uint32_t(__thiscall * EventFn)(void*);
	typedef Point*(__thiscall * PosFn)(void*, Point*);
	const uint32_t event = (*reinterpret_cast<EventFn* const*>(m))[9](m);
	(*reinterpret_cast<PosFn* const*>(m))[10](m, &pt);
	static_cast<cIGZUnknown*>(m)->Release();
	if (event != 11 || !Menu::ButtonContains(pt.x, pt.y)) { return; }  // 11: right button released
	if (CityScopeBusy()) { Log("CityScope button right click: ignored, CityScope is busy."); return; }
	NeighboursAction("CityScope button right click");
}

static void AttachRegionButton()
{
	DetachRegionButton();
	cISC4App* app = GetApp();
	if (!app) { return; }
	void* mainWin = app->GetMainWindow();
	void* appWin = mainWin ? WinCall<void*>(mainWin, kWinSlotGetChildFromID, kWinSC4App) : nullptr;
	void* root = appWin ? WinCall<void*>(appWin, kWinSlotGetChildFromID, kWinRegion) : nullptr;
	if (!root) { Log("Region window not found: CityScope button inactive (the cheat code still works)."); return; }
	reinterpret_cast<cIGZUnknown*>(root)->AddRef();
	gRegionRoot = root;
	{	// test22: the CityScope button, bottom right, and its menu
		char where[220] = "";
		if (Menu::Attach(gFrameWork, gRegionRoot, &MenuAction, where, sizeof(where))) {
			char zt[12]; ZoomText(gButtonZooms, zt);
			gRegionMapReady = RegionHasMap();
			gMapReadyDirty = false;
			Log("CityScope button and menu added to the region view (%s); html map of the region: %s. Right click: the neighbors of the selected city at zoom %s.",
				where, gRegionMapReady ? "yes" : "none yet", zt);
			Menu::Update(CityScopeBusy(), gRotationMask != 1, gRegionMapReady);
		}
		else { Log("CityScope button and menu: could not be added (CityScope.dat missing or old?): use Ctrl+X then \"CityScope\" in the region view."); }
	}
}

// ------------------------------------------------------------------------
// Idle service: runs the export outside of message processing
// ------------------------------------------------------------------------

static void StartFull(int32_t zoomMask);   // 0.9.24
static void StartThumbnails();             // 0.9.28
static void StartCityMap(int32_t zoomMask);       // 0.9.25
static void StartCityMapBuild(int32_t zoomMask);  // 0.9.25
static void SettingsCommand(bool reset);   // 0.9.24

class IdleService final : public cIGZSystemService
{
public:
	bool QueryInterface(uint32_t riid, void** ppvObj) override
	{
		if (riid == GZIID_cIGZSystemService || riid == GZIID_cIGZUnknown) { *ppvObj = this; AddRef(); return true; }
		return false;
	}
	uint32_t AddRef(void) override { return ++mRefs; }
	uint32_t Release(void) override { return mRefs > 1 ? --mRefs : mRefs; }
	uint32_t GetServiceID(void) override { return kIdleServiceID; }
	cIGZSystemService* SetServiceID(uint32_t) override { return this; }
	int32_t GetServicePriority(void) override { return 1000000; }
	bool IsServiceRunning(void) override { return mRunning; }
	cIGZSystemService* SetServiceRunning(bool v) override { mRunning = v; return this; }
	bool Init(void) override { return true; }
	bool Shutdown(void) override { return true; }
	bool OnTick(uint32_t) override { return true; }
	bool OnIdle(uint32_t) override
	{
		Watchdog::Beat();  // 0.9.19: freeze detector, armed in a city whose neighbours are shown, outside traversals
		if (gTogglePending) { gTogglePending = false; SetViewState((gViewState + 1) % 3, "right click on the button"); }  // 0.9.22; 1.1.0: 3 views
		if (gOccArmPending) {	// 0.9.20: changes of the open city counted once the game has finished loading it
			cISC4App* app = GetApp();
			const LoaderState l = ReadLoader();
			if (!app || !app->GetCity()) { gOccArmPending = false; }
			else if (!l.found || LoaderDone(l)) {
				gOccArmPending = false;
				memset(gOccCount, 0, sizeof(gOccCount));
				gOccOtherType = 0;
				gOccCounting = true;
				Log("Changes in the city watched from now on (buildings, networks, props and trees added or removed).");
			}
		}
		{	// 0.9.28: while cores are lent, the threads the game creates meanwhile are kept on its cores too (test10: each one
			// named in the log the first time, its returns counted for the end of the traversal)
			static uint32_t lastPin = 0;
			if (GetTickCount() - lastPin >= 500) {
				lastPin = GetTickCount();
				Tiles::NoteGameThreads(GetCurrentThreadId(), LoaderThreadHandle(), gVerbose);
				Tiles::KeepGameThreadsOnTheirCores();
			}
		}
		if (Loading::IsShown() && GetTickCount() - gLoadingKeepTick > 250) {	// 0.9.27: back on top after the game's view changes
			gLoadingKeepTick = GetTickCount();
			Loading::Keep(GetApp());
		}
		// test18: the player turned the view to another rotation that has CityScope photos: its neighbors loaded (not while
		// CityScope itself turns the view for its photos)
		if (gNeighboursReady && !gLiveOff && (gTraversal == Traversal::Idle || gTraversal == Traversal::Finalizing) && gSwitch == Switch::None
			&& Neighbours::RotationChanged()) {
			Watchdog::Arm(false);  // reading the pictures is not a freeze (armed again just below)
			Tiles::WaitWrites();
			Neighbours::FollowRotation();
		}
		Watchdog::Arm(gNeighboursReady && !gLiveOff && (gTraversal == Traversal::Idle || gTraversal == Traversal::Finalizing) && Neighbours::OpenCitySize() > 0);
		// 0.9.28 test13: the water reflection of the city played off while its neighbors are shown
		SetReflectionOff(gNeighboursReady && !gLiveOff && (gTraversal == Traversal::Idle || gTraversal == Traversal::Finalizing) && Neighbours::OpenCitySize() > 0, true);
		if (gTraversal != Traversal::Idle && gTraversal != Traversal::Finalizing && !gCancel && (GetAsyncKeyState(0x1B) & 0x8000) != 0) {
			gCancel = true;
			Log("Esc key: the traversal will stop after the current city.");
		}
		if (gRequestedZoom != 0) {
			const int32_t zoom = gRequestedZoom;
			gRequestedZoom = 0;
			cISC4App* app = GetApp();
			if (app && app->GetCity()) {
				if (gTraversal == Traversal::Idle) { RunSingleExport(TopZoom(zoom)); }
				else {	// 0.9.26: said, not silent
					Log("CityScope is busy (%s): no photo of the open city now, type it again when it is over.",
						gTraversal == Traversal::Finalizing ? "an html map is being assembled" : "a traversal is running");
				}
			}
			else {
				gStartTraversalZoom = zoom;
				gStartScope = gRequestedScope;
			}
		}
		if (gMapAfterTraversal != 0 && gTraversal == Traversal::Idle && gSwitch == Switch::None) {	// 0.9.23
			const int32_t mask = gMapAfterTraversal;
			gMapAfterTraversal = 0;
			gZoom4WholeRun = false;
			gFullRun = false;
			if (gTraversalCancelled) { Log("Html map: not assembled (traversal stopped)."); }
			else { gMapSecondPass = true; StartMapBuild(mask); gMapSecondPass = false; }
			gTraversalCancelled = false;
		}
		if (gCityMapAfterTraversal != 0 && gTraversal == Traversal::Idle && gSwitch == Switch::None) {	// 0.9.25
			const int32_t mask = gCityMapAfterTraversal;
			gCityMapAfterTraversal = 0;
			gZoom4WholeRun = false;
			gFullRun = false;
			if (gTraversalCancelled) { Log("Html map of the city: not assembled (traversal stopped)."); }
			else { StartCityMapBuild(mask); }
			gTraversalCancelled = false;
		}
		if (gRequestedCity != 0 && gTraversal == Traversal::Idle && gSwitch == Switch::None && gMapAfterTraversal == 0 && gCityMapAfterTraversal == 0) {
			const int32_t mask = gRequestedCity;
			gRequestedCity = 0;
			StartCityMap(mask);
		}
		if (gRequestedThumbs && gTraversal == Traversal::Idle && gSwitch == Switch::None && gMapAfterTraversal == 0 && gCityMapAfterTraversal == 0) {	// 0.9.28
			gRequestedThumbs = false;
			StartThumbnails();
		}
		if (gRequestedFull != 0 && gTraversal == Traversal::Idle && gSwitch == Switch::None && gMapAfterTraversal == 0 && gCityMapAfterTraversal == 0) {	// 0.9.24
			const int32_t mask = gRequestedFull;
			gRequestedFull = 0;
			StartFull(mask);
		}
		if (gRequestedSettings != 0) {	// 0.9.24
			const bool reset = gRequestedSettings == 2;
			gRequestedSettings = 0;
			SettingsCommand(reset);
		}
		if (gRequestedMap != 0 && gTraversal == Traversal::Idle && gSwitch == Switch::None) {
			const int32_t mask = gRequestedMap;
			gRequestedMap = 0;
			StartMapBuild(mask);
		}
		if (gStartTraversalZoom != 0) {
			const int32_t zoom = gStartTraversalZoom, scope = gStartScope;
			gStartTraversalZoom = 0;
			gStartScope = -1;
			StartTraversal(zoom, scope);
		}
		if (gTraversal == Traversal::InCity) { TraversalCityIdle(); MemWatch::Sample(); }  // test28
		else if (gTraversal == Traversal::Finalizing) { FinalizeIdle(); MemWatch::Sample(); }
		SwitchIdle();
		{	// test22: placed from the corner, greyed while busy; test23: the map item while the region has no finished map
			const bool busy = CityScopeBusy();
			if (gWasBusy && !busy) { gMapReadyDirty = true; }  // the end of a traversal, an html map, a change of city
			gWasBusy = busy;
			if (gMapReadyDirty && !busy && Menu::IsAttached()) { gRegionMapReady = RegionHasMap(); gMapReadyDirty = false; }
			Menu::Update(busy, gRotationMask != 1, gRegionMapReady);
		}
		return true;
	}
	int32_t GetServiceTickPriority() override { return 1000000; }
private:
	uint32_t mRefs = 1;
	bool mRunning = true;
};

static IdleService* gIdle = nullptr;

// ------------------------------------------------------------------------
// Neighbouring cities in the city view (test)
// ------------------------------------------------------------------------


// Map folder "<root><Region>\zoom<z>_res<R>\" holding the city layers: the ini resolution first, else the finest one.
// test18: rotation > 0: "...\zoom<z>_rot<n>_res<R>\" (n = rotation + 1). test20: in the region's own folder.
static bool FindZoomMap(const char* safeRegion, int32_t zoom, int32_t rotation, char* out, size_t cap, int32_t* resolution)
{
	char root[600], probe[800], leaf[200];
	GetExportRoot(root, sizeof(root));
	MapLeaf(leaf, safeRegion, zoom, rotation, gResolution);
	wsprintfA(probe, "%s%slayers", root, leaf);
	if (GetFileAttributesA(probe) != 0xFFFFFFFF) {
		wsprintfA(out, "%s%s", root, leaf);
		*resolution = gResolution;
		return true;
	}
	char prefix[40];  // "zoom3_res" or "zoom3_rot2_res"
	if (rotation == 0) { wsprintfA(prefix, "zoom%d_res", zoom); } else { wsprintfA(prefix, "zoom%d_rot%d_res", zoom, rotation + 1); }
	wsprintfA(probe, "%s%s\\%s*", root, safeRegion, prefix);
	CS_FIND_DATA fd;
	HANDLE h = FindFirstFileA(probe, &fd);
	if (h == INVALID_HANDLE_VALUE) { return false; }
	const size_t prefixLength = StrLen(prefix);
	int32_t best = 0;
	do {
		if (!(fd.attr & 0x10) || StrLen(fd.name) <= prefixLength) { continue; }
		int32_t r = 0;
		const char* p = fd.name + prefixLength;
		for (; *p >= '0' && *p <= '9'; ++p) { r = r * 10 + (*p - '0'); }
		if (*p) { continue; }
		wsprintfA(probe, "%s%s\\%s\\layers", root, safeRegion, fd.name);
		if (r >= 10 && r <= 100 && r > best && GetFileAttributesA(probe) != 0xFFFFFFFF) { best = r; }
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	if (best == 0) { return false; }
	MapLeaf(leaf, safeRegion, zoom, rotation, best);
	wsprintfA(out, "%s%s", root, leaf);
	*resolution = best;
	return true;
}

// "CityScope map": the html map of each zoom (of the region open, at the resolution of the ini) built from its layers.
static void StartMapBuild(int32_t zoomMask)
{
	cISC4App* app = GetApp();
	cISC4Region* region = app ? app->GetRegion() : nullptr;
	if (!region) { Log("Html map: no region open."); return; }
	const SC4String* regionName = region->GetName();
	const char* rawName = regionName ? reinterpret_cast<const cIGZString*>(regionName)->ToChar() : nullptr;
	StrCopy(gRegionName, sizeof(gRegionName), rawName ? rawName : "Region");
	char safeName[128];
	SanitizeForPath(safeName, sizeof(safeName), gRegionName);
	RegionDir(gRegionDir, sizeof(gRegionDir), safeName);  // test20: the region's own folder (its folders of before moved there)
	if ((zoomMask & (1 << 4)) && !gMapSecondPass) {
		// 0.9.23: cities photographed along the edge only at zoom 4: whole first, then the map
		// test19: in the zoom 4 folder of every view rotation of the setting
		int32_t bands = 0;
		for (int32_t rotation = 0; rotation < 4; ++rotation) {
			if (!(gRotationMask & (1 << rotation))) { continue; }
			char folder[600];
			GetExportRoot(folder, sizeof(folder));
			char leaf[200];
			MapLeaf(leaf, safeName, 4, rotation, gResolution);
			StrAppend(folder, sizeof(folder), leaf);
			char pattern[700];
			StrCopy(pattern, sizeof(pattern), folder);
			StrAppend(pattern, sizeof(pattern), "borders\\*.txt");
			CS_FIND_DATA fd;
			HANDLE h = FindFirstFileA(pattern, &fd);
			if (h != reinterpret_cast<HANDLE>(-1)) {
				do {
					int32_t x = 0, z = 0;
					const char* q = fd.name;
					bool okName = *q >= '0' && *q <= '9';
					while (*q >= '0' && *q <= '9') { x = x * 10 + (*q++ - '0'); }
					okName = okName && *q++ == '_';
					while (*q >= '0' && *q <= '9') { z = z * 10 + (*q++ - '0'); }
					if (!okName) { continue; }
					char layer[760];
					wsprintfA(layer, "%slayers\\%d_%d", folder, x, z);
					if (GetFileAttributesA(layer) != 0xFFFFFFFF) { ++bands; }
				} while (FindNextFileA(h, &fd));
				FindClose(h);
			}
		}
		if (bands > 0) {
			Log("Html map at zoom 4: %d %s photographed along the edge only: photographed whole first (zoom 4 only), then the map.", bands,
				gRotationMask == 1 ? "city(ies)" : "picture(s) of cities (all view rotations)");
			gZoom4WholeRun = true;
			gMapAfterTraversal = zoomMask;
			StartTraversal(1 << 4, 4);
			if (gTraversal != Traversal::Idle) { return; }
			gZoom4WholeRun = false;
			gMapAfterTraversal = 0;
			Log("Html map at zoom 4: the cities could not be photographed whole: the map will have holes in them.");
		}
	}
	gMapCount = 0;
	for (int32_t mapSlot = 0; mapSlot < kMaxMapZoom * 4; ++mapSlot) {	// test19: per zoom and view rotation of the setting
		const int32_t z = 1 + mapSlot / 4, rotation = mapSlot % 4;
		if (!(zoomMask & (1 << z)) || !(gRotationMask & (1 << rotation))) { continue; }
		char folder[600], probe[700];
		GetExportRoot(folder, sizeof(folder));
		char leaf[200];
		MapLeaf(leaf, safeName, z, rotation, gResolution);
		StrAppend(folder, sizeof(folder), leaf);
		StrCopy(probe, sizeof(probe), folder);
		StrAppend(probe, sizeof(probe), "layers");
		if (GetFileAttributesA(probe) == 0xFFFFFFFF) {
			if (rotation != 0) { Log("Html map at zoom %d, rotation %d: no pictures in this rotation yet (CityScope button with \"CityScope rotations\").", z, rotation + 1); }
			continue;
		}
		const int32_t k = gMapCount++;
		gMapZooms[k] = z;
		gMapRotations[k] = rotation;
		StrCopy(gMapFolders[k], sizeof(gMapFolders[k]), folder);
	}
	if (gMapCount == 0) { Log("Html map: no layers for \"%s\" at %d %% (run a traversal first).", gRegionName, gResolution); return; }
	WriteRegionViewer(gRegionDir);  // test20: one viewer for the region (its maps.js rewritten after each map)
	if (gRotationMask == 1) { Log("=== Html map requested: %d zoom(s) ===", gMapCount); }
	else { Log("=== Html map requested: %d map(s) (zooms and view rotations) ===", gMapCount); }
	gAssemblyMap = 0;
	AssembleNextMap();
}

static void* MakeGameStringForNeighbours(const char* text) { return CreateGameString(text); }

static void ShowNeighbours()
{
	if (!gNeighboursReady) { return; }
	{
		const uint32_t waited = Tiles::WaitWrites();  // the neighbours are read from the layers
		if (waited && gVerbose) { Log("Neighbors: waited %u ms for the layers to be written", waited); }
	}
	cISC4App* app = GetApp();
	cISC4City* city = app ? app->GetCity() : nullptr;
	cISC4RegionalCity* rc = app ? app->GetRegionalCity() : nullptr;
	cISC4Region* region = app ? app->GetRegion() : nullptr;
	if (!city || !rc || !region) { Log("Neighbors: city or region not found."); return; }
	Neighbours::City open = { 0, 0, 1, "" };
	if (!RegionalCityPosition(rc, open.x, open.z)) { Log("Neighbors: unknown city position."); return; }
	open.size = RoundToInt(city->SizeX() / 1024.0f);
	if (open.size != 1 && open.size != 2 && open.size != 4) { Log("Neighbors: unexpected city size."); return; }

	const SC4String* regionName = region->GetName();
	const char* rawName = regionName ? reinterpret_cast<const cIGZString*>(regionName)->ToChar() : nullptr;
	char safeName[128], folder[800];
	SanitizeForPath(safeName, sizeof(safeName), rawName ? rawName : "Region");
	{ char regionDir[700]; RegionDir(regionDir, sizeof(regionDir), safeName, false); }  // test20: its folders of before moved first
	Neighbours::Map maps[16];  // test18: per zoom and view rotation
	int32_t mapCount = 0;
	for (int32_t z = 1; z <= 4; ++z) {	// test25: not the zoom 5 maps (the neighbors at zooms 5 and 6 show zoom 4)
		for (int32_t rotation = 0; rotation < 4; ++rotation) {
			int32_t resolution = 0;
			if (FindZoomMap(safeName, z, rotation, folder, sizeof(folder), &resolution)) {
				maps[mapCount].zoom = z;
				maps[mapCount].rotation = rotation;
				maps[mapCount].resolution = resolution;
				StrCopy(maps[mapCount].folder, sizeof(maps[mapCount].folder), folder);
				++mapCount;
			}
		}
	}
	if (mapCount == 0) {
		Log("Neighbors: no CityScope map for this region (first run \"CityScope all 2+3\" from the region view).");
		return;
	}

	struct Location { uint32_t x, z, sizeType; };
	struct { Location* start; Location* end; Location* capacity; } locations = { nullptr, nullptr, nullptr };
	region->GetCityLocations(*reinterpret_cast<SC4Vector<cISC4Region::cLocation>*>(&locations));
	int32_t count = (locations.start && locations.end > locations.start) ? static_cast<int32_t>(locations.end - locations.start) : 0;
	if (count > 4096) { count = 4096; }
	Neighbours::City* cities = static_cast<Neighbours::City*>(MemAlloc(sizeof(Neighbours::City) * (count > 0 ? count : 1)));
	for (int32_t i = 0; cities && i < count; ++i) {
		cities[i].x = static_cast<int32_t>(locations.start[i].x);
		cities[i].z = static_cast<int32_t>(locations.start[i].z);
		cities[i].size = locations.start[i].sizeType <= 2 ? (1 << locations.start[i].sizeType) : 1;
		cities[i].name[0] = '\0';
		cISC4RegionalCity** pp = region->GetCity(locations.start[i].x, locations.start[i].z);
		if (pp && *pp) {
			FixedString name("");
			(*pp)->GetCityName(name);
			StrCopy(cities[i].name, sizeof(cities[i].name), name.ToChar());
		}
	}
	if (locations.start) {
		cIGZUnknown* allocator = nullptr;
		if (gFrameWork->GetSystemService(kAllocatorServiceID, kAllocatorIID, reinterpret_cast<void**>(&allocator)) && allocator) {
			typedef bool(__thiscall* DeallocateFn)(void*, void*);
			(*reinterpret_cast<DeallocateFn* const*>(allocator))[4](allocator, locations.start);
			allocator->Release();
		}
	}
	if (cities) { Neighbours::OnCityOpened(maps, mapCount, open, cities, count, gNeighbourChoice, gNeighbourAltitude, gNeighbourHalfPixel, gNeighbourDistance, gNeighbourTerrain); }
	MemFree(cities);
}

// ------------------------------------------------------------------------
// 0.9.24: "CityScope full", "CityScope reload", "CityScope reset"
// ------------------------------------------------------------------------

// Whole region at the zooms of the mask, zoom 4 whole, every city at Resolution; the up-to-date cities are skipped (a city
// photographed along the edge only is redone at zoom 4 only); then the html map of each zoom is assembled.
// 0.9.28: "CityScope thumbnails" (region view): every city opened, saved by the game, closed (see gThumbsRun)
static void StartThumbnails()
{
	cISC4App* app = GetApp();
	if (app && app->GetCity()) { Log("CityScope thumbnails: from the region view, not in a city."); return; }
	gThumbsRun = true;
	if (StartTraversal(gButtonZooms, 0) <= 0) {
		gThumbsRun = false;
		MemFree(gThumbsKeep);
		gThumbsKeep = nullptr;
		Log("Region thumbnails: not started.");
	}
}

static void StartFull(int32_t zoomMask)
{
	char zt[12];
	ZoomText(zoomMask, zt);
	Log("=== Full region render requested: zoom %s, every city at %d %%%s%s, then the html map(s) ===", zt, gResolution,
		(zoomMask & (1 << 4)) ? ", zoom 4 whole" : "", (zoomMask & kZoom5Bit) ? ", zoom 5 whole" : "");
	gFullRun = true;
	gZoom4WholeRun = true;
	if (StartTraversal(zoomMask, 0) < 0) {
		gFullRun = false;
		gZoom4WholeRun = false;
		Log("Full region render: not started.");
		return;
	}
	gMapAfterTraversal = zoomMask;  // assembled once the traversal is over (at once if there is nothing to photograph)
}

// 0.9.25: html map of the city selected in the region view, alone. Its photos are the region's (same layers): only the
// zooms it needs are photographed (whole at zoom 4, at Resolution), then one map per zoom in its own folder.
static void StartCityMap(int32_t zoomMask)
{
	cISC4App* app = GetApp();
	if (app && app->GetCity()) { Log("CityScope city: from the region view, on a city selected there, not in a city."); return; }
	char zt[12];
	ZoomText(zoomMask, zt);
	Log("=== Html map of one city requested: the city at (%d, %d), zoom %s, whole, at %d %% ===", gCityMapX, gCityMapZ, zt, gResolution);
	gFullRun = true;
	gZoom4WholeRun = true;
	gSelectedX = gCityMapX;
	gSelectedZ = gCityMapZ;
	gCityMapIndex = -1;
	if (StartTraversal(zoomMask, 5) < 0 || gCityMapIndex < 0) {
		gFullRun = false;
		gZoom4WholeRun = false;
		Log("Html map of the city: not started.");
		return;
	}
	gCityMapAfterTraversal = zoomMask;  // assembled once its photos are done (at once if there is nothing to photograph)
}

static void StartCityMapBuild(int32_t zoomMask)
{
	if (gCityMapIndex < 0 || gCityMapIndex >= gCityCount) { Log("Html map of the city: city lost."); return; }
	const RegionCity& c = gCities[gCityMapIndex];
	char safeRegion[128], safeCity[128], root[600];
	SanitizeForPath(safeRegion, sizeof(safeRegion), gRegionName);
	if (c.name[0]) { SanitizeForPath(safeCity, sizeof(safeCity), c.name); } else { StrCopy(safeCity, sizeof(safeCity), "City"); }
	GetExportRoot(root, sizeof(root));
	char citiesDir[700];
	RegionDir(citiesDir, sizeof(citiesDir), safeRegion);  // test20: "<Region>\cities\" (the old "<Region>_cities" moved there)
	StrAppend(citiesDir, sizeof(citiesDir), "cities\\");
	CreateDirectoryA(citiesDir, nullptr);
	gMapCount = 0;
	for (int32_t mapSlot = 0; mapSlot < kMaxMapZoom * 4; ++mapSlot) {	// test19: per zoom and view rotation of the setting
		const int32_t z = 1 + mapSlot / 4, rotation = mapSlot % 4;
		if (!(zoomMask & (1 << z)) || !(gRotationMask & (1 << rotation))) { continue; }
		char regionMap[700], layer[800], leaf[200];
		MapLeaf(leaf, safeRegion, z, rotation, gResolution);
		wsprintfA(regionMap, "%s%s", root, leaf);
		wsprintfA(layer, "%slayers\\%d_%d", regionMap, c.x, c.z);
		const DWORD attr = GetFileAttributesA(layer);
		if (attr == 0xFFFFFFFF || !(attr & 0x10)) {
			if (rotation == 0) { Log("  zoom %d: no picture of this city at %d %%: no map at this zoom.", z, gResolution); }
			else { Log("  zoom %d, rotation %d: no picture of this city at %d %%: no map in this rotation.", z, rotation + 1, gResolution); }
			continue;
		}
		const int32_t k = gMapCount++;
		gMapZooms[k] = z;
		gMapRotations[k] = rotation;
		if (rotation == 0) { wsprintfA(gMapFolders[k], "%s%s_%d_%d_zoom%d_res%d\\", citiesDir, safeCity, c.x, c.z, z, gResolution); }
		else { wsprintfA(gMapFolders[k], "%s%s_%d_%d_zoom%d_rot%d_res%d\\", citiesDir, safeCity, c.x, c.z, z, rotation + 1, gResolution); }
		StrCopy(gCityLayerRoots[k], sizeof(gCityLayerRoots[k]), regionMap);
		CreateDirectoryA(gMapFolders[k], nullptr);
		char viewer[760];
		StrCopy(viewer, sizeof(viewer), gMapFolders[k]);
		StrAppend(viewer, sizeof(viewer), "viewer.html");
		WriteText(viewer, kViewerHtml);
		WriteManifestFile(gMapFolders[k], z, gResolution, true, gCityMapIndex, rotation);
	}
	if (gMapCount == 0) { Log("Html map of the city: no picture of it at these zooms."); return; }
	Tiles::WaitWrites();  // its layers read from disk
	char logName[400];
	Log("=== Html map of \"%s\": %d %s, in %s ===", LogText(c.name, logName, sizeof(logName)), gMapCount, gRotationMask == 1 ? "zoom(s)" : "map(s) (zooms and view rotations)", citiesDir);
	gCityMapRun = true;
	gAssemblyMap = 0;
	AssembleNextMap();
}

static bool WriteWholeText(const char* path, const char* text)
{
	HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) { return false; }
	const DWORD size = static_cast<DWORD>(StrLen(text));
	DWORD written = 0;
	const bool ok = WriteFile(f, text, size, &written, nullptr) && written == size;
	CloseHandle(f);
	return ok;
}

// Reads CityScope.ini again. What the game's code was changed for at start-up keeps its start value until the next start.
static void ReloadSettings(const char* by)
{
	const bool enabled = gEnabled, neighbours = gNeighbours, click = gNeighbourClick;
	const uint32_t camZooms = gCameraZooms;
	Log("=== Settings read again from CityScope.ini (%s) ===", by);
	LoadSettings();
	char later[200] = "";
	auto note = [&](const char* name) { if (later[0]) { StrAppend(later, sizeof(later), ", "); } StrAppend(later, sizeof(later), name); };
	if (gEnabled != enabled) { note("Enabled"); gEnabled = enabled; }
	if (gNeighbours != neighbours) { note("Neighbors"); gNeighbours = neighbours; }
	if (gNeighboursReady) {
		// the camera and the query tool are held by detours put at start-up: without them (0 at start), a restart is needed
		if (!Neighbours::CameraHooked() && gCameraZooms != camZooms) { note("CameraLimitZooms"); gCameraZooms = camZooms; }
		if (!Neighbours::MouseHooked() && gNeighbourClick != click) { note("ClickableNeighbors"); gNeighbourClick = click; }
		Neighbours::SetSharp(gNeighbourSharp);
		Neighbours::SetZoom45(gNeighbourTiles45, gZoom5FromZoom4);
		Neighbours::SetCameraLimit(gCameraZooms, gCameraLimit);
		Neighbours::SetZoom3Band(gNeighbourZoom3);
		Neighbours::SetMemory(gNeighbourMemoryFloor, gNeighbourShownZoomOnly);
		Neighbours::SetHazeStrength(gNeighbourHaze);
		Neighbours::SetTextures(gNeighbourDxt, gAllCoresAssembly);
		Neighbours::ConfigureMouse(gNeighbourClick, gNeighbourOverlay, &MakeGameStringForNeighbours, &OnNeighbourClicked);
	}
	if (later[0]) { Log("Changed in CityScope.ini, used only from the next start of the game: %s.", later); }
	if (gNeighboursReady && Neighbours::OpenCitySize() > 0) {
		ShowNeighbours();  // the open city's neighbors and camera limits, with the settings read now
		Log("Neighbors of the open city shown again with these settings.");
	}
	Log("Settings in use now (camera limits, traversal, html map, neighbors%s).", later[0] ? "; see above for those used from the next start" : "");
}

static void SettingsCommand(bool reset)
{
	const char* what = reset ? "reset" : "reload";
	if (gTraversal != Traversal::Idle || gSwitch != Switch::None || gMapAfterTraversal != 0 || gRequestedMap != 0 || gRequestedFull != 0
		|| gStartTraversalZoom != 0 || gRequestedCity != 0 || gCityMapAfterTraversal != 0 || gRequestedThumbs) {
		Log("CityScope %s: refused while CityScope is busy (traversal, html map or change of city): try again when it is over.", what);
		return;
	}
	if (reset) {
		char ini[600], bak[600];
		GetPathNextToDll(ini, sizeof(ini), kIniFileName);
		GetPathNextToDll(bak, sizeof(bak), "CityScope.ini.bak");
		const bool had = GetFileAttributesA(ini) != 0xFFFFFFFF;
		const bool backed = had && MoveFileExA(ini, bak, 1 /* MOVEFILE_REPLACE_EXISTING */);
		if (had && !backed) { Log("CityScope reset: CityScope.ini could not be renamed to CityScope.ini.bak: nothing changed."); return; }
		if (!WriteWholeText(ini, kDefaultIni)) {
			Log("CityScope reset: CityScope.ini could not be written%s.", backed ? " (the previous one is put back)" : "");
			if (backed) { MoveFileExA(bak, ini, 1); }
			return;
		}
		Log("CityScope reset: CityScope.ini put back as shipped with CityScope " PLUGIN_VERSION "%s.",
			backed ? "; the previous one is kept as CityScope.ini.bak" : "");
	}
	ReloadSettings(what);
}

// ------------------------------------------------------------------------
// Start-up and patch verification
// ------------------------------------------------------------------------

static void InstallPatches()
{
	const uint16_t version = DetectGameVersion();
	Log("Game version detected: 1.1.%u", version);
	if (version != 641) { Log("This plugin only works with SimCity 4 1.1.641: inactive."); return; }
	LoadSettings();
	if (!gEnabled) { Log("Enabled=0: inactive."); return; }

	const bool zoomOk = BytesEqual(kZoomPush, kZoomPushBytes, 4);
	const bool scaleOk = BytesEqual(kScalePush, kScalePushBytes, 5);
	const bool widthOk = BytesEqual(kWidthTableLoad, kWidthLoadBytes, 7);
	const bool heightOk = BytesEqual(kHeightTableLoad, kHeightLoadBytes, 7);
	const bool targetOk = IsCallTo(kTargetCall, kSetTargetFunction);
	const bool writerOk = IsCallTo(kWriterCall, kWriterFunction);
	const bool fallbackOk = IsCallTo(kWriterCallFallback, kWriterFunction);
	bool passesOk = BytesEqual(kJitterLoopStart, kJitterLoopStartBytes, sizeof(kJitterLoopStartBytes))
		&& BytesEqual(kJitterLoopEnd, kJitterLoopEndBytes, sizeof(kJitterLoopEndBytes))
		&& BytesEqual(kTransportPasses, kTransportPassesBytes, sizeof(kTransportPassesBytes));
	for (uintptr_t call : kAverageCalls) { passesOk &= IsCallTo(call, kAverageFunction); }
	if (!zoomOk || !scaleOk || !widthOk || !heightOk || !targetOk || !writerOk || !fallbackOk || !passesOk) {
		Log("Unexpected code (zoom %d, scale %d, width %d, height %d, target %d, writer %d/%d, passes %d).", zoomOk, scaleOk,
			widthOk, heightOk, targetOk, writerOk, fallbackOk, passesOk);
		Log("The game's thumbnail code is already changed (by another plugin, or a second copy of CityScope?). Inactive.");
		return;
	}

	WriteRel32(kWriterCall, 0xE8, reinterpret_cast<uintptr_t>(&CS_Writer), 5);
	WriteRel32(kWriterCallFallback, 0xE8, reinterpret_cast<uintptr_t>(&CS_WriterFallback), 5);
	WriteRel32(kTargetCall, 0xE8, reinterpret_cast<uintptr_t>(&CS_TargetStub), 5);
	for (uintptr_t call : kAverageCalls) { WriteRel32(call, 0xE8, reinterpret_cast<uintptr_t>(&CS_Average), 5); }
	if (BytesEqual(kTerrainRowsStore, kRowsStoreBytes, 6)) {
		WriteRel32(kTerrainRowsStore, 0xE9, reinterpret_cast<uintptr_t>(&CS_TerrainRowsStub), 6);
		gTerrainFixInstalled = true;
	}
	gGameStringsOk = BytesEqual(kGameOperatorNew, kGameOperatorNewBytes, sizeof(kGameOperatorNewBytes))
		&& BytesEqual(kRZStringCtorFromChar, kRZStringCtorBytes, sizeof(kRZStringCtorBytes))
		&& BytesEqual(kRZStringCtorVtableStore, kRZStringCtorVtableBytes, sizeof(kRZStringCtorVtableBytes));
	if (!gGameStringsOk) { Log("Game string functions not found: the region traversal will be refused."); }
	gReady = true;
	Log("CityScope ready%s.", gTerrainFixInstalled ? " (terrain fix included)" : "");
	if (gNeighbours) { Neighbours::SetSharp(gNeighbourSharp); Neighbours::SetZoom45(gNeighbourTiles45, gZoom5FromZoom4); Neighbours::SetCameraLimit(gCameraZooms, gCameraLimit); Neighbours::SetZoom3Band(gNeighbourZoom3); Neighbours::SetMemory(gNeighbourMemoryFloor, gNeighbourShownZoomOnly); Neighbours::SetHazeStrength(gNeighbourHaze); Neighbours::SetTextures(gNeighbourDxt, gAllCoresAssembly); Neighbours::ConfigureMouse(gNeighbourClick, gNeighbourOverlay, &MakeGameStringForNeighbours, &OnNeighbourClicked); gNeighboursReady = Neighbours::Install(); if (gNeighboursReady) { Log("Neighbors ready (zooms and view rotations that have a CityScope map)."); } if (gNeighboursReady) { Watchdog::Start(); } }
	Log("  Region view: CityScope button, or Ctrl+X \"CityScope\": the neighbors of the selected city, else the Scope of CityScope.ini;"
		" Ctrl+X \"CityScope all\", \"CityScope full\" (whole region and its html maps), \"CityScope map\","
		" \"CityScope thumbnails\" (every city opened and saved by the game: its region thumbnails redrawn).");
	Log("  In a city: Ctrl+X \"CityScope\" (photo of the open city), \"CityScope off\" / \"on\", \"CityScope z4 u 300\" (camera limit).");
	Log("  Anywhere: Ctrl+X \"CityScope reload\" (reads CityScope.ini again), \"CityScope reset\" (CityScope.ini back as shipped),"
		" \"CityScope rotations all\" / \"CityScope rotations 1\" (view rotations photographed).");
}

// ------------------------------------------------------------------------
// Director
// ------------------------------------------------------------------------

alignas(8) static uint8_t sCheatNameStorage[sizeof(FixedString)];
static FixedString* gCheatName = nullptr;

class CityScopeDirector final : public cIGZCOMDirector, public cIGZFrameWorkHooks, public cIGZMessageTarget2
{
public:
	bool QueryInterface(uint32_t riid, void** ppvObj) override
	{
		if (riid == GZIID_cIGZCOMDirector) { *ppvObj = static_cast<cIGZCOMDirector*>(this); }
		else if (riid == GZIID_cIGZFrameWorkHooks) { *ppvObj = static_cast<cIGZFrameWorkHooks*>(this); }
		else if (riid == GZIID_cIGZMessageTarget2) { *ppvObj = static_cast<cIGZMessageTarget2*>(this); }
		else if (riid == GZIID_cIGZUnknown) { *ppvObj = static_cast<cIGZUnknown*>(static_cast<cIGZCOMDirector*>(this)); }
		else { return false; }
		AddRef();
		return true;
	}
	uint32_t AddRef(void) override { return ++mRefCount; }
	uint32_t Release(void) override { return RemoveRef(); }

	// cIGZCOMDirector
	bool InitializeCOM(cIGZCOM* pCOM, const cIGZString&) override
	{
		if (!pCOM) { return false; }
		gCOM = pCOM;
		gFrameWork = pCOM->FrameWork();
		return true;
	}
	bool OnStart(cIGZCOM*) override
	{
		{	// 0.9.27: kept in memory until the game's process ends: the game frees its plugin DLLs when it quits, and CityScope
			// patches the game's code and runs threads; unloaded under them, they would run into freed memory.
			HMODULE pinned = nullptr;
			const bool ok = GetModuleHandleExA(0x1 /* PIN */ | 0x4 /* FROM_ADDRESS */, reinterpret_cast<const char*>(&gThisModule), &pinned) != 0;
			Log("CityScope DLL kept in memory until the game ends: %s.", ok ? "yes" : "NO");
		}
		static bool sStarted = false;
		if (sStarted) { return true; }
		sStarted = true;
		InstallPatches();
		if (gFrameWork) { gFrameWork->AddHook(static_cast<cIGZFrameWorkHooks*>(this)); }
		return true;
	}
	void EnumClassObjects(ClassObjectEnumerationCallback, void*) override {}
	bool GetClassObject(uint32_t, uint32_t, void**) override { return false; }
	bool CanUnloadNow(void) override { return mRefCount == 0; }
	bool OnUnload(void) override { return true; }
	uint32_t RefCount(void) override { return mRefCount; }
	uint32_t RemoveRef(void) override { if (mRefCount > 0) { --mRefCount; } return mRefCount; }
	cIGZFrameWork* FrameWork(void) override { return gFrameWork; }
	cIGZCOM* GZCOM(void) override { return gCOM; }
	void AddDirector(cIGZCOMDirector*) override {}
	bool GetLibraryPath(cIGZString&) override { return false; }
	uint32_t GetHeapAllocatedSize(void) override { return 0; }

	// cIGZFrameWorkHooks
	bool PreFrameWorkInit(void) override { return true; }
	bool PreAppInit(void) override { return true; }
	bool PostAppInit(void) override
	{
		if (!gReady || !gFrameWork) { return true; }
		if (gFrameWork->GetSystemService(kMessageServer2ServiceID, kMessageServer2IID, reinterpret_cast<void**>(&gMS2)) && gMS2) {
			bool ok = true;
			for (uint32_t id : kSubscribedMessages) {
				ok &= gMS2->AddNotification(static_cast<cIGZMessageTarget2*>(this), id);
			}
			Log("City and region messages: %s", ok ? "subscribed" : "subscription FAILED");
		}
		else {
			Log("Message server not found: the cheat code will not be available.");
		}
		alignas(8) static uint8_t sIdleStorage[sizeof(IdleService)];
		if (!gIdle) { gIdle = new (sIdleStorage) IdleService(); }
		const bool s1 = gFrameWork->AddSystemService(gIdle);
		const bool s2 = gFrameWork->AddToOnIdle(gIdle);
		Log("Idle service: %s", (s1 && s2) ? "installed" : "FAILED");
		return true;
	}
	bool PreAppShutdown(void) override
	{
		// 0.9.27: every step in the log (if the game does not close, the last line says how far it went), and the
		// background threads ended before the game frees its own things
		Log("Game quitting: CityScope shutting down.");
		RestoreTimeMode();  // 0.9.26: never leave the game's setting at Day Only
		RestoreGameSound();  // 0.9.28
		Loading::Hide();
		Watchdog::Stop();
		{
			char report[200];
			Tiles::Shutdown(report, sizeof(report));
			Log("  background work: %s.", report);
		}
		if (gFrameWork && gIdle) {
			gFrameWork->RemoveFromOnIdle(gIdle);
			gFrameWork->RemoveSystemService(gIdle);
			Log("  idle service removed.");
		}
		if (gMS2) {
			for (uint32_t id : kSubscribedMessages) {
				gMS2->RemoveNotification(static_cast<cIGZMessageTarget2*>(this), id);
			}
			gMS2->Release();  // the reference GetSystemService gave
			gMS2 = nullptr;
			Log("  city and region messages: unsubscribed.");
		}
		DetachRegionButton();
		Log("  region view button released. CityScope shut down.");
		return true;
	}
	bool PostAppShutdown(void) override
	{
		// 1.1.0: exit guard (SimCity 4 sometimes stays in the Task Manager after quitting, with or without plugins)
		HANDLE guard = gExitGuardSec > 0 ? CreateThread(nullptr, 64 * 1024, &ExitGuardRun, nullptr, 0, nullptr) : nullptr;
		if (guard) {
			CloseHandle(guard);
			Log("Game quitting: last step reached (CityScope has nothing left running but its exit guard, %d s).", gExitGuardSec);
		}
		else { Log("Game quitting: last step reached (CityScope has nothing left running)."); }
		return true;
	}
	bool PostSystemServiceShutdown(void) override { Log("Game quitting: the game's services are shut down."); return true; }  // 1.1.0
	bool AbortiveQuit(void) override { return true; }
	bool OnInstall(void) override { return true; }

	// cIGZMessageTarget2
	bool DoMessage(cIGZMessage2* msg) override
	{
		if (!msg) { return true; }
		const uint32_t type = msg->GetType();
		if (type == kMsgOccupantInserted || type == kMsgOccupantRemoved) {	// 0.9.20
			if (gOccCounting) {
				cISC4Occupant* occupant = static_cast<cISC4Occupant*>(static_cast<cIGZMessage2Standard*>(msg)->GetVoid1());
				const uint32_t t = occupant ? static_cast<uint32_t>(occupant->GetType()) : 0;
				const int32_t slot = t == 0x278128A0 ? 0 : (t == 0x088E1962 ? 1 : (t == 0x2977AA47 ? 2 : (t == 0x74758926 ? 3 : 4)));
				++gOccCount[slot];
				if (slot == 4 && gOccOtherType == 0) { gOccOtherType = t; }
			}
			return true;
		}
		if ((type == kMsgPostCityInit || type == kMsgPostRegionInit) && Loading::IsShown()) { Loading::Keep(GetApp()); }  // 0.9.27
		if (type == kMsgPostCityInit) {
			RegisterCheat();
			gOccCounting = false;
			gOccArmPending = false;
			if (gTraversal == Traversal::Idle || gTraversal == Traversal::Finalizing) {
				if (gViewState != 0) { SetViewState(0, "new city"); }  // 1.1.0: each city opens in full view
				RememberPlayedCity(); ShowNeighbours();
				gOccArmPending = true;  // counted from the end of the game's loading (next idles)
			}
		}
		else if (type == kMsgPreCityShutdown) {
			Watchdog::Arm(false);  // 0.9.24: no OnIdle while the city closes or the game quits (no false alarm)
			gOccCounting = gOccArmPending = false;
			SetReflectionOff(false, false);  // test13: the game's code as it was (the view goes away)
			gGroundWarned = false;  // test15: logged again in the next city
			UnregisterCheat();
			if (gNeighboursReady) { Neighbours::OnCityClosing(); }
		}
		else if (type == kMsgPostRegionInit) {
			RegisterCheat();
			AttachRegionButton();
			OnRegionReady();
			OnRegionReadyForSwitch();
		}
		else if (type == kMsgPreRegionShutdown) {
			DetachRegionButton();
			UnregisterCheat();
		}
		else if (type == kMsgLoadNextCity) { LoadNextCity(); }
		else if (type == kMsgSwitchLoad) { LoadSwitchTarget(); }
		else if (type == Confirm::kMouseMessage) { Confirm::OnMouseMessage(msg); RightClick::OnMouseMessage(msg); RegionRightClick(msg); }
		else if (type == kMsgCheatIssued) {
			cIGZMessage2Standard* standard = static_cast<cIGZMessage2Standard*>(msg);
			if (static_cast<uint32_t>(standard->GetData1()) == kCheatID) {
				// "CityScope [all|neighbors] [zoom]"  /  "CityScope map [zoom]"
				int32_t zoom = gButtonZooms, scope = -1;  // zoom bits
				const cIGZString* text = static_cast<const cIGZString*>(standard->GetVoid2());
				if (text && text->ToChar()) {
					const char* s = text->ToChar();
					if (CameraLimitCheat(s)) { return true; }
					if (OnOffCheat(s)) { return true; }
					if (SettingsCheat(s)) { return true; }
					if (RotationsCheat(s)) { return true; }  // test18
					if (SecondWordIs(s, "thumbnails") || SecondWordIs(s, "thumbnail")) {	// 0.9.28: region thumbnails redrawn by the game
						cISC4App* a = GetApp();
						if (a && a->GetCity()) { Log("CityScope thumbnails: from the region view (every city of the region is opened and saved), not in a city."); }
						else {
							gRequestedThumbs = true;
							Log("Cheat code received: region thumbnails update requested (every city opened and saved by the game).");
						}
						return true;
					}
					const int32_t typed = ParseZoomMask(s);
					if (typed) { zoom = typed; }
					if (SecondWordIs(s, "city")) {	// 0.9.25: html map of the city selected in the region view
						cISC4App* a = GetApp();
						int32_t sx = 0, sz = 0;
						if (a && a->GetCity()) { Log("CityScope city: from the region view, on a city selected there (click on it), not in a city."); }
						else if (!ReadRegionSelection(sx, sz)) {
							Log("CityScope city: select a city first (click on it in the region view: its info window opens), then type it again.");
						}
						else {
							gCityMapX = sx; gCityMapZ = sz;
							gRequestedCity = typed ? typed : gButtonZooms;
							Log("Cheat code received: html map of the selected city (%d, %d).", sx, sz);
						}
						return true;
					}
					if (ContainsNoCase(s, "full")) {	// 0.9.24: whole region, zoom 4 whole, then the html maps
						gRequestedFull = typed ? typed : gButtonZooms;
						Log("Cheat code received: full region render requested.");
						return true;
					}
					if (ContainsNoCase(s, "all")) { scope = 0; }
					if (ContainsNoCase(s, "neighbo")) { scope = 1; }
					if (ContainsNoCase(s, "map")) {
						gRequestedMap = typed ? typed : 0x1E;  // zooms typed, else every zoom 1 to 4 that has layers (test25: zoom 5 typed only)
						Log("Cheat code received: html map requested.");
						return true;
					}
				}
				if (zoom & kZoom5Bit) {	// test25: zoom 5 for the html maps only
					Log("Zoom 5 is for the html maps only: \"CityScope full 5\" (whole region) or \"CityScope city 5\" (the city selected) in the region view.");
					zoom &= ~kZoom5Bit;
					if (!zoom) { return true; }
				}
				int32_t sx = 0, sz = 0;
				if (scope < 0 && ReadRegionSelection(sx, sz)) { scope = 3; gSelectedX = sx; gSelectedZ = sz; }  // like the button
				gRequestedZoom = zoom;
				gRequestedScope = scope;
				char zt[12];
				ZoomText(zoom, zt);
				char where[64] = "";
				if (scope == 0) { StrCopy(where, sizeof(where), ", whole region"); }
				else if (scope == 1) { StrCopy(where, sizeof(where), ", neighbors"); }
				else if (scope == 3) { wsprintfA(where, ", city (%d, %d) selected and its neighbors", sx, sz); }
				Log("Cheat code received (zoom %s%s).", zt, where);
			}
		}
		return true;
	}

private:
	void RegisterCheat()
	{
		cISC4App* app = GetApp();
		if (!app || mCheatRegistered) { return; }
		cIGZCheatCodeManager* ccm = app->GetCheatCodeManager();
		if (ccm) {
			if (!gCheatName) { gCheatName = new (sCheatNameStorage) FixedString("CityScope"); }
			const bool a = ccm->RegisterCheatCode(kCheatID, *gCheatName);
			const bool b = ccm->AddNotification2(static_cast<cIGZMessageTarget2*>(this), 0);
			mCheatRegistered = a && b;
			if (!mCheatRegistered || gVerbose) { Log("CityScope cheat code %s.", mCheatRegistered ? "available" : "NOT registered"); }
		}
	}
	void UnregisterCheat()
	{
		cISC4App* app = GetApp();
		if (!app || !mCheatRegistered) { return; }
		cIGZCheatCodeManager* ccm = app->GetCheatCodeManager();
		if (ccm) {
			ccm->RemoveNotification2(static_cast<cIGZMessageTarget2*>(this), 0);
			ccm->UnregisterCheatCode(kCheatID);
		}
		mCheatRegistered = false;
	}

	uint32_t mRefCount = 0;
	bool mCheatRegistered = false;
};

alignas(8) static uint8_t sDirectorStorage[sizeof(CityScopeDirector)];
static CityScopeDirector* sDirector = nullptr;

extern "C" __declspec(dllexport) cIGZCOMDirector* GZDllGetGZCOMDirector(void)
{
	if (!sDirector) {
		LogOpen(kLogFileName);
		Log("CityScope " PLUGIN_VERSION " (region traversal, zooms 1 to 4; zoom 5 for the html maps) loaded, built " __DATE__ " " __TIME__ ".");
		sDirector = new (sDirectorStorage) CityScopeDirector();
		gSelfTarget = static_cast<cIGZMessageTarget2*>(sDirector);
	}
	return static_cast<cIGZCOMDirector*>(sDirector);
}

extern "C" BOOL WINAPI DllMain(HMODULE module, DWORD reason, void* reserved)
{
	if (reason == DLL_PROCESS_ATTACH) {
		gThisModule = module;
		DisableThreadLibraryCalls(module);
	}
	// 1.1.0: the process ends normally (ExitProcess: Windows unloads the DLLs); not called when the process is killed
	if (reason == 0 /* DLL_PROCESS_DETACH */ && reserved) { LogTry("Game quitting: Windows is unloading the DLLs (the process is ending normally).", 100); }
	return 1;
}
