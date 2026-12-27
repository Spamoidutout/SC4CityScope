// Neighbouring cities drawn around the open city (test version). See neighbours.h.
#include "neighbours.h"
#include "layertile.h"
#include "hook.h"
#include "watchdog.h"
#include "sc4_ifaces.h"
#include "dxt.h"
#include "tiles.h"

extern "C" {
	void CS_FreeImage(void* p);
	__declspec(dllimport) DWORD WINAPI GetFileSize(HANDLE, DWORD*);
	__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
	struct NB_FIND_DATA { DWORD dwFileAttributes; DWORD ftCreationTime[2], ftLastAccessTime[2], ftLastWriteTime[2];
		DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1; char cFileName[260]; char cAlternateFileName[14]; };
	__declspec(dllimport) HANDLE WINAPI FindFirstFileA(const char*, NB_FIND_DATA*);
	__declspec(dllimport) BOOL WINAPI FindNextFileA(HANDLE, NB_FIND_DATA*);
	__declspec(dllimport) BOOL WINAPI FindClose(HANDLE);
	__declspec(dllimport) DWORD WINAPI GetTickCount(void);
	__declspec(dllimport) HANDLE WINAPI CreateThread(void*, size_t, DWORD(WINAPI*)(void*), void*, DWORD, DWORD*);
	__declspec(dllimport) DWORD WINAPI WaitForMultipleObjects(DWORD, const HANDLE*, BOOL, DWORD);
	__declspec(dllimport) DWORD WINAPI ResumeThread(HANDLE);
}

inline void* operator new(size_t, void* where) noexcept { return where; }

namespace Neighbours {
namespace {

// ---- game addresses (SimCity 4 1.1.641) ----------------------------------------------------------------------------
const uintptr_t kRendererGlobal = 0xB43DD0;   // cSC43DRender* (cISC43DRender)
const uintptr_t kRendererVtable = 0xABAB60;
const int kSlotSet3DCameraView = 24;          // 0x7C1A50
const int kSlotAddViewObject = 32;            // 0x7C5D90 (object, layer 0/2/3/5, priority)
const int kSlotRemoveViewObject = 33;         // 0x7C5AC0
const uintptr_t kSlotTargets[3] = { 0x7C1A50, 0x7C5D90, 0x7C5AC0 };
const uint32_t kRendererCameraControl = 0x8C; // cSC4CameraControl*: zoom index +0x108, rotation +0x10C
const uint32_t kCtxGDriver = 0x30, kCtxLayer = 0x50, kCtxState = 0x80, kCtxStages = 0xE0;
const uintptr_t kStateBuild = 0x7D2B50;       // thiscall(state[2], 14 args): builds {value, mask}
const uintptr_t kSetState = 0x7D4530;         // thiscall(ctx, state[2])
const uintptr_t kSetTextureFilter = 0x7D4280; // thiscall(ctx, mag, min, stage): 0 nearest, 1 linear (min 7: trilinear);
                                              // cached per stage at stages + stage * 0x68: +0x14 mag, +0x10 min
const uintptr_t kViewGlobal = 0xB43DD8;       // 3D view size at +0x28 / +0x2C
const uintptr_t kSetTexture = 0x7D4070;       // thiscall(ctx, texture, stage)
const uintptr_t kDrawArrays = 0x7D2990;       // thiscall(ctx, primitive, vertex format, count, vertices)
const uintptr_t kModelIdentity = 0x7D2D20;    // thiscall(ctx): model matrix = identity (world coordinates)
const uintptr_t kTextureFromBuffer = 0x6046D0;// cdecl(buffer, gdriver, &texture, alpha, 0, 0, 0)
const uintptr_t kTextureDelete = 0x604690;    // cdecl(gdriver, texture)
const uintptr_t kBufferFactory = 0xB43C9C;    // vtable[3](cIGZBuffer**)
const uintptr_t kThumbnailFunction = 0x5DDEC0;
const uintptr_t kZoomPitchTable = 0xABACCC;   // float[5], radians
const uintptr_t kZoomPixelTable = 0xABACE0;   // int[5]: pixels per city tile {8, 16, 32, 73, 146}
const int kPrimitiveStrip = 1, kVertexXYZUV = 2;
const uintptr_t kSetColorRaw = 0x7D31B0;      // thiscall(ctx, const float rgb[3]): current colour (not tinted)
// test21: the draw context's camera (+0x3C, set by 0x7D3D80) and its projection. The context loads into the driver the
// transpose of the camera's matrix (0x7D3D80, and 0x7D4480 after a depth offset): MatrixMode(1), LoadMatrix, MatrixMode(0).
const uint32_t kCtxCamera = 0x3C;
const uint32_t kRendererCamera3D = 0x88;       // the 3D view's camera: Set3DCameraView (0x7C1A50) gives it to the context
const uintptr_t kCameraProjection = 0x7FFEF0;  // thiscall(camera) -> const float[16] (camera + 0x9C, rebuilt if stale)
const int kDriverSlotMatrixMode = 40;          // cIGZGDriver +0xA0 (0 model-view, 1 projection)
const int kDriverSlotLoadMatrix = 41;          // cIGZGDriver +0xA4 (OpenGL column-major)
// 1.1.0: compressed textures, through the driver itself (the game's buffer-to-texture function makes 32-bit ones):
// CreateTexture(internal format, width, height, levels, hints) +0xF0 (internal formats: 4 RGBA8, 5 DXT1, 7 DXT5), then
// LoadTextureLevel(texture, level, x, y, width, height, format, type, row length, data) +0xF4 (formats: 8 DXT1 with
// alpha, 10 DXT5; type 1 unsigned bytes), GetError +0xC8 (returns and clears), GetVideoModeInfo(sGDMode&) +0x100
// (0x34 bytes: +0x2C "DXT textures"). The game's DirectX driver (vtable 0xAC4660) copies a whole compressed level at
// once (x = y = 0); its OpenGL driver (0xAC36D0) calls glCompressedTexImage2D, only there with the S3TC extension.
const int kDriverSlotGetError = 50, kDriverSlotCreateTexture = 60, kDriverSlotLoadTextureLevel = 61, kDriverSlotModeInfo = 64;
const uintptr_t kGameDirectXDriverVtable = 0xAC4660, kGameOpenGLDriverVtable = 0xAC36D0;

// Hover and click on the neighbours with the query tool (cSC4ViewInputControlQuery, vtable 0xA90A88).
const uintptr_t kQueryVtable = 0xA90A88;
const int kQuerySlots[3] = { 16, 20, 22 };     // OnMouseDownL(x, z, keys), OnMouseMove(x, z, keys), OnMouseExit()
const uintptr_t kQuerySlotTargets[3] = { 0x4D4D70, 0x4CBC70, 0x4CC0B0 };
const uint32_t kControlView3D = 0x1C;          // cISC4View3DWin* of the control
const int kViewSlotSetCursorText = 40;         // (id, priority, title, body, icon)
const int kViewSlotClearCursorText = 41;       // (id)
const int kSlotGetCamera = 14;                 // renderer: cS3DCamera*
const int kSlotForceFullRedraw = 20;           // renderer
const int kSlotPickTerrain = 60;               // renderer: (x, z, float out[3], bool, bool)
const uintptr_t kScreenToRay = 0x800340;       // thiscall(camera, const float screen[2], float origin[3], float direction[3])
const uint32_t kCursorTextId = 0x52484456;     // our entry of the cursor text

typedef void* (__thiscall* StateBuildFn)(uint32_t* state, int colourMask, int depthMask, int depthTest, int alphaTest, int blend,
	int textures, int cull, int depthFunc, int blendSrc, int blendDst, int alphaFunc, float alphaRef, int env0, int env1);
typedef void (__thiscall* SetStateFn)(void* ctx, const uint32_t* state);
typedef void (__thiscall* SetTextureFn)(void* ctx, uint32_t texture, uint32_t stage);
typedef void (__thiscall* SetTextureFilterFn)(void* ctx, int32_t mag, int32_t min, uint32_t stage);
typedef void (__thiscall* DrawArraysFn)(void* ctx, int primitive, int format, int count, const void* vertices);
typedef void (__thiscall* ModelIdentityFn)(void* ctx);
typedef bool (__cdecl* TextureFromBufferFn)(cIGZBuffer* buffer, void* gdriver, uint32_t* texture, int alpha, void*, void*, void*);
typedef void (__cdecl* TextureDeleteFn)(void* gdriver, uint32_t texture);
typedef bool (__thiscall* RendererVoidFn)(void* renderer);
typedef bool (__thiscall* AddViewObjectFn)(void* renderer, void* object, int32_t layer, uint32_t priority);
typedef bool (__thiscall* RemoveViewObjectFn)(void* renderer, void* object);
typedef bool (__cdecl* ThumbnailFn)(uint32_t);
typedef void (__thiscall* SetColorFn)(void* ctx, const float* rgb);
typedef const float* (__thiscall* CameraProjectionFn)(void* camera);
typedef void (__thiscall* DriverMatrixModeFn)(void* driver, uint32_t mode);
typedef void (__thiscall* DriverLoadMatrixFn)(void* driver, const float* m);
typedef uint32_t (__thiscall* DriverGetErrorFn)(void* driver);
typedef intptr_t (__thiscall* DriverCreateTextureFn)(void* driver, uint32_t format, uint32_t width, uint32_t height, uint32_t levels, uint32_t hints);
typedef void (__thiscall* DriverLoadLevelFn)(void* driver, uint32_t texture, int32_t level, int32_t x, int32_t y, int32_t width, int32_t height,
	uint32_t format, uint32_t type, uint32_t rowLength, const void* data);
typedef void (__thiscall* DriverModeInfoFn)(void* driver, void* mode);
typedef bool (__thiscall* QueryMouseFn)(void* control, int32_t x, int32_t z, uint32_t keys);
typedef bool (__thiscall* QueryExitFn)(void* control);
typedef void* (__thiscall* GetCameraFn)(void* renderer);
typedef bool (__thiscall* ScreenToRayFn)(void* camera, const float* screen, float* origin, float* direction);
typedef bool (__thiscall* PickTerrainFn)(void* renderer, int32_t x, int32_t z, float* out, bool a, bool b);
typedef bool (__thiscall* SetCursorTextFn)(void* view, uint32_t id, uint32_t priority, const void* title, const void* body, int32_t icon);
typedef bool (__thiscall* ClearCursorTextFn)(void* view, uint32_t id);

const int32_t kTile = 512;
const int32_t kMaxQuads = 16384;  // 1.1.0: pieces of 512, 256 and 128 px

struct Vertex { float x, y, z, u, v; };
// 1.1.0: the formats of the pictures waiting for their texture
enum PieceFormat : uint8_t { kPiece32 = 0, kPieceDxt1 = 1, kPieceDxt5 = 2 };
struct Quad
{
	Vertex v[4];
	uint32_t texture;
	uint8_t* data;   // picture waiting for its texture (created at the first draw): 0xAARRGGBB pixels or DXT blocks
	uint8_t format;  // PieceFormat
	bool hitFull;    // 1.1.0: opaque everywhere (no mask)
	bool front;
	bool upscaled;   // photographed at a lower resolution: enlarged by the card (smooth filtering kept)
	int32_t size;    // 1.1.0: side of the texture: 512, 256 or 128 px
	int32_t zoom;    // zoom index of the map it comes from (1 = zoom 2, 2 = zoom 3)
	int32_t target;  // index in gTargets (the neighbour it shows)
	uint8_t* hit;    // opaque texels, for the mouse (see MakeHitMask), nullptr if none or hitFull
};

// Neighbours shown (for the mouse): position and name.
struct Target { City c; char name[96]; };
Target gTargets[16];
int32_t gTargetCount = 0;
int32_t gHover = -1;            // neighbour under the mouse (query tool), or -1
bool gOff = false;              // 0.9.21: "CityScope off" (cheat code): nothing shown, camera free, not clickable
float gLastTerrain[3] = { 0, 0, 0 };
float gHoverColour[3] = { 0.25f, 0.35f, 0.45f };
bool gClickable = true;
void* gCursorView = nullptr;    // view where our cursor text is shown
StringFactory gMakeString = nullptr;
ClickHandler gOnClick = nullptr;
QueryMouseFn gQueryDown = nullptr, gQueryMove = nullptr;
QueryExitFn gQueryExit = nullptr;

bool gInstalled = false;
bool gVerbose = true;
volatile int32_t gThumbnailDepth = 0;
ThumbnailFn gThumbnailOriginal = nullptr;
void* gRenderer = nullptr;
void* gGDriver = nullptr;   // driver the textures were created with
Quad* gQuads = nullptr;
int32_t gQuadCount = 0;
int32_t gTexturesCreated = 0, gTextureFailures = 0;
bool gLoadingUpscaled = false;  // quads being made come from a layer at a lower resolution
bool gSharp = true;             // 0.9.13: full-resolution pictures drawn texel for texel (nearest), not smoothed
int32_t gTiles45 = 1;           // 0.9.14: zoom 4 map: tiles of 512 px kept beyond the open city's outline (0 = all)
bool gZoom5 = true;             // 0.9.14: the zoom 5 view shows the zoom 4 quads (same pitch, twice the scale), nearest
// 1.1.0 (memory: large neighbours, 4K screens): zoom 3 (index 2) cut at gBand3 city tiles beyond the open city, the camera
// held so that the screen never shows past it (0 = whole neighbours, camera free); no picture loaded below gMemFloorMB of
// free address space; only the zoom on screen kept in memory (gShownOnly); the "haze" view (right click on the button)
int32_t gBand3 = 64;
int32_t gMemFloorMB = 400;
bool gShownOnly = true;
int32_t gHaze = 50;             // strength 0-100
bool gHazeOn = false;           // the pictures are (being) loaded with the haze
uint32_t gLoadedZooms = 0;      // zoom indices of gRotation whose pictures are loaded
int32_t gMemSkipped = 0;        // neighbours (or parts of them) left out for memory, in the map being loaded
// 1.1.0: DXT textures (an eighth of the memory, a quarter with DXT5) unless NeighborTextures=full; the empty parts of the
// cells left out; the address space measured around each zoom loaded (log)
bool gDxtWanted = true;
int32_t gDxtState = 0;          // for gDxtDriver: 0 not asked yet, 1 DXT textures, -1 32-bit ones (not offered or refused)
void* gDxtDriver = nullptr;
int32_t gCompressThreads = 1;   // threads compressing a piece (1.1.0: the cores usable during the load of a zoom, 4 at most)
bool gLendCores = true;         // 1.1.0: AllCores=1: the computer's cores lent for the compression (game threads kept on theirs)
bool gCoresLent = false;        // 1.1.0: during the load of the zoom being loaded
struct PieceStats { int32_t cells, partial, emptyBlocks, pieces[3], dxt1, dxt5, fadedTexels; uint32_t dataBytes, maskBytes; int64_t ticks; };
PieceStats gPieces;             // of the zoom being loaded
struct Measure { bool active; int32_t zoom, textures; uint32_t texturesKB, dataKB; };
Measure gMeasure[6];            // per zoom index: loaded, its textures not all made yet: the address space they take

uint32_t FreeAddressMB()  // address space left to the game (32-bit process)
{
	MEMORYSTATUS ms;
	ms.dwLength = sizeof(ms);
	GlobalMemoryStatus(&ms);
	return static_cast<uint32_t>(ms.dwAvailVirtual >> 20);
}
bool MemoryLow() { return gMemFloorMB > 0 && FreeAddressMB() < static_cast<uint32_t>(gMemFloorMB); }
uint32_t FreeAddressKB()
{
	MEMORYSTATUS ms;
	ms.dwLength = sizeof(ms);
	GlobalMemoryStatus(&ms);
	return static_cast<uint32_t>(ms.dwAvailVirtual >> 10);
}

// 1.1.0: the haze (0xAARRGGBB, opaque pixels): s = gHaze / 100; the saturation reduced by 0.6 s, then 0.3 s of the way
// to a pale blue grey (200, 210, 224). Strength 50: 30 % less saturation, 15 % of haze.
int32_t MixChannel(int32_t a, int32_t b, int32_t f) { const int32_t d = (b - a) * f; return a + (d >= 0 ? (d + 128) >> 8 : -((-d + 128) >> 8)); }
void ApplyHaze(uint32_t* px, int32_t count)
{
	const int32_t d = (gHaze * 1536 + 500) / 1000, h = (gHaze * 768 + 500) / 1000;  // 0.6 s and 0.3 s, in 1/256
	for (int32_t i = 0; i < count; ++i) {
		const uint32_t c = px[i];
		if (!(c >> 24)) { continue; }
		int32_t r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
		const int32_t l = (77 * r + 150 * g + 29 * b + 128) >> 8;
		r = MixChannel(MixChannel(r, l, d), 200, h);
		g = MixChannel(MixChannel(g, l, d), 210, h);
		b = MixChannel(MixChannel(b, l, d), 224, h);
		px[i] = (c & 0xFF000000u) | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
	}
}

// Zoom index whose quads a view at zoom index `view` shows: its own, or zoom 4's for zoom 5.
int32_t ShownZoom(int32_t view) { return ((view == 4 || view == 5) && gZoom5) ? 3 : view; }  // 0.9.18: zoom 6 too
// test18: view rotation (the game's camera +0x10C) of the neighbours loaded, and the rotations that have maps (the camera is
// held only in those)
int32_t gRotation = 0;
uint32_t gRotationsWithMaps = 1;
// test19: the view turned: the zoom on screen loaded at once, the other zooms of the rotation one per idle afterwards
uint32_t gPendingZooms = 0;      // zoom indices of gRotation still to load
bool gRotationLoading = false;   // OpenInternal called for that (log)
char gReloadWhy[48] = "";        // 1.1.0: why the pictures are loaded again (log), e.g. " (haze on)"
int32_t gRotationFrom = 0, gRotationTiles = 0;
uint32_t gRotationStart = 0, gRotationMs = 0;
bool RotationHeld(int32_t rotation) { return rotation >= 0 && rotation < 4 && ((gRotationsWithMaps >> rotation) & 1) != 0; }
int32_t gLastZoomLogged = -100, gLastRotationLogged = -100;
bool gDrawLogged[2] = { false, false };

extern "C" bool __cdecl NB_ThumbnailDetour(uint32_t segment)
{
	++gThumbnailDepth;  // the neighbours stay out of every thumbnail (game saves and CityScope exports)
	const bool r = gThumbnailOriginal(segment);
	--gThumbnailDepth;
	return r;
}

template <typename F> F GameFn(uintptr_t address) { return reinterpret_cast<F>(address); }
template <typename F> F VSlot(void* object, int slot) { return reinterpret_cast<F>((*reinterpret_cast<void***>(object))[slot]); }

// ---- the view objects (cISC4ViewObject3D: QueryInterface, AddRef, Release, Draw(draw context)) ---------------------
void DrawLayer(void* ctx, bool front);

class ViewObject
{
public:
	explicit ViewObject(bool isFront) : front(isFront) {}
	virtual bool QueryInterface(uint32_t riid, void** ppv)
	{
		if (riid == 0x00000001 /* cIGZUnknown */ && ppv) { *ppv = this; AddRef(); return true; }
		return false;
	}
	virtual uint32_t AddRef() { return ++refs; }
	virtual uint32_t Release() { if (refs > 0) { --refs; } return refs; }  // static storage: never deleted
	virtual bool Draw(void* ctx) { DrawLayer(ctx, front); return true; }
	bool front;
	uint32_t refs = 0;
	bool registered = false;
};
alignas(8) uint8_t sObjectStorage[2][sizeof(ViewObject)];
ViewObject* gObjects[2] = { nullptr, nullptr };  // [0] behind (layer 0), [1] in front (layer 2)

// ---- files -------------------------------------------------------------------------------------------------------
bool ParseTwoInts(const char* p, int32_t* a, int32_t* b, char separator)
{
	int32_t v[2] = { 0, 0 };
	for (int i = 0; i < 2; ++i) {
		while (*p == ' ') { ++p; }
		bool neg = false;
		if (*p == '-') { neg = true; ++p; }
		if (*p < '0' || *p > '9') { return false; }
		int32_t n = 0;
		while (*p >= '0' && *p <= '9') { n = n * 10 + (*p++ - '0'); }
		v[i] = neg ? -n : n;
		if (i == 0) {
			while (*p == ' ' && separator != ' ') { ++p; }
			if (*p != separator) { return false; }
			++p;
		}
	}
	*a = v[0];
	*b = v[1];
	return true;
}

// Layer tile (base = path without extension, layertile.h: PNG, or JPEG + mask) -> 0xAARRGGBB pixels (MemAlloc), or nullptr.
uint32_t* LoadTile(const char* base)
{
	uint32_t* argb = static_cast<uint32_t*>(MemAlloc(sizeof(uint32_t) * kTile * kTile));
	if (!argb) { return nullptr; }
	uint8_t* p = reinterpret_cast<uint8_t*>(argb);
	if (!LayerTile::Load(base, p)) { MemFree(argb); return nullptr; }
	for (int32_t i = 0; i < kTile * kTile; ++i, p += 4) { const uint8_t r = p[0]; p[0] = p[2]; p[2] = r; }  // RGBA bytes -> 0xAARRGGBB
	return argb;
}

// ---- geometry ------------------------------------------------------------------------------------------------------
float Sin(float x)
{
	const float pi = 3.14159265358979f;
	while (x > pi) { x -= 2 * pi; }
	while (x < -pi) { x += 2 * pi; }
	const float x2 = x * x;
	return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72 * (1 - x2 / 110 * (1 - x2 / 156))))));
}
float Cos(float x) { return Sin(x + 1.57079632679490f); }
float Sqrt(float v) { float r; __asm { fld v
 fsqrt
 fstp r } return r; }

// test18: screen axes of view rotation r (as main.cpp): c = cos, s = sin of the angle of the screen's right-hand axis,
// 22.5 deg in rotation 0 and 90 deg less per rotation, exact quarter turns of rotation 0's values.
void YawCosSin(int32_t rotation, float& c, float& s)
{
	const float yaw = 22.5f * 3.14159265358979f / 180.0f;
	const float c0 = Cos(yaw), s0 = Sin(yaw);
	switch (rotation & 3) {
	case 0: c = c0; s = s0; break;
	case 1: c = s0; s = -c0; break;
	case 2: c = -c0; s = -s0; break;
	default: c = -s0; s = c0; break;
	}
}
float AbsF(float v) { return v < 0 ? -v : v; }
// A city rectangle in the frame where view rotation r looks like rotation 0 (the region turned instead of the camera).
void ViewFrame(const City& c, int32_t rotation, int32_t& vx, int32_t& vz)
{
	switch (rotation & 3) {
	case 0: vx = c.x; vz = c.z; break;
	case 1: vx = c.z; vz = -c.x - c.size; break;
	case 2: vx = -c.x - c.size; vz = -c.z - c.size; break;
	default: vx = -c.z - c.size; vz = c.x; break;
	}
}

// Region pixel grid of the map (same formulas as the export, AxisMode 0): one city tile (16 m) along world X moves
// the picture by (ax, ay) pixels, along world Z by (bx, by). Region tile (0, 0) at altitude 0 is the pixel origin, and
// the centre of pixel n is at the continuous coordinate n (or n + 0.5, see pixelOffset).
struct Grid
{
	float ax, ay, bx, by, det;
	float originX, originZ;      // region tile of the open city's world origin
	float altitude, shiftX, shiftZ;  // plane altitude (m) and the matching horizontal shift (m) towards the camera
	float pixelOffset;           // -0.5: centre of pixel n at n (Direct3D 7) ; 0: at n + 0.5
};

Grid MakeGrid(int32_t zoomIndex, int32_t resolution, const City& open, int32_t altitude, bool halfPixel, int32_t rotation)
{
	Grid g;
	g.pixelOffset = halfPixel ? -0.5f : 0.0f;
	float yc = 0, ys = 0;
	YawCosSin(rotation, yc, ys);  // test18: the map's view rotation
	// 0.9.18: zoom 6 (index 5, not in the game's tables): zoom 5 doubled, same pitch
	const int32_t t = zoomIndex < 0 ? 0 : (zoomIndex > 4 ? 4 : zoomIndex);
	const float pitch = reinterpret_cast<const float*>(kZoomPitchTable)[t];
	const float sinPitch = Sin(pitch), cosPitch = Cos(pitch);
	const float tilePixels = static_cast<float>(reinterpret_cast<const int32_t*>(kZoomPixelTable)[t] * (zoomIndex > 4 ? 2 : 1)) * static_cast<float>(resolution) / 100.0f;
	const float edge = tilePixels / (AbsF(yc) + AbsF(ys));
	g.ax = edge * yc;
	g.ay = edge * ys * sinPitch;
	g.bx = -edge * ys;
	g.by = edge * yc * sinPitch;
	g.det = g.ax * g.by - g.ay * g.bx;
	g.originX = static_cast<float>(open.x * 64);
	g.originZ = static_cast<float>(open.z * 64);
	// a point raised by h stays on the same pixel when moved by h / tan(pitch) towards the camera (+X sin yaw, +Z cos yaw)
	g.altitude = static_cast<float>(altitude);
	const float run = sinPitch > 0.01f ? g.altitude * cosPitch / sinPitch : 0.0f;
	g.shiftX = run * ys;
	g.shiftZ = run * yc;
	return g;
}

// 0.9.13: one grid per zoom index (map resolution), to measure how the game lays the pictures on the screen
Grid gZoomGrid[5];
bool gZoomGridSet[5];

void PixelToWorld(const Grid& g, float px, float py, Vertex& out)
{
	const float tx = (px * g.by - py * g.bx) / g.det;  // region tiles
	const float tz = (g.ax * py - g.ay * px) / g.det;
	out.x = (tx - g.originX) * 16.0f + g.shiftX;
	out.y = g.altitude;
	out.z = (tz - g.originZ) * 16.0f + g.shiftZ;
}

// Cells overlap: cell (ci, cj) holds the map pixels [ci * 508, ci * 508 + 511] (512 of them) and is drawn from the centre
// of its first pixel to the centre of pixel 508. The graphics card then never samples outside a texture (no wrapped or
// black texels at its edges), and two neighbouring cells meet exactly. 1.1.0 (cut of the empty parts): a cell is drawn
// whole, or in quarters of 256 px drawn over 254 pixels each (from pixel 0 and from pixel 254), or in blocks of 128 px
// drawn over 127 pixels each (from 0, 127, 254 and 381): the same pixel always on the same spot whatever the piece.
const int32_t kStride = kTile - 4;
int32_t PieceSpan(int32_t size) { return size - size / 128; }  // pixels between the centres of a piece's first and last drawn texel

void MakeQuad(const Grid& g, int32_t ci, int32_t cj, int32_t ox, int32_t oy, int32_t size, Quad& q)
{
	const float centre = g.pixelOffset + 0.5f;  // continuous coordinate of the centre of pixel 0
	const float span = static_cast<float>(PieceSpan(size));
	const float x0 = static_cast<float>(ci * kStride + ox) + centre, y0 = static_cast<float>(cj * kStride + oy) + centre;
	const float x1 = x0 + span, y1 = y0 + span;
	const float t0 = 0.5f / size, t1 = (span + 0.5f) / size;
	// triangle strip, in the same order as the game's DrawTexturedViewportRectangle: (x0,y0) (x0,y1) (x1,y0) (x1,y1)
	PixelToWorld(g, x0, y0, q.v[0]); q.v[0].u = t0; q.v[0].v = t0;
	PixelToWorld(g, x0, y1, q.v[1]); q.v[1].u = t0; q.v[1].v = t1;
	PixelToWorld(g, x1, y0, q.v[2]); q.v[2].u = t1; q.v[2].v = t0;
	PixelToWorld(g, x1, y1, q.v[3]); q.v[3].u = t1; q.v[3].v = t1;
}

int32_t FloorDiv(int32_t a, int32_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// Transparent pixels take the colour of an opaque neighbour (alpha stays 0), twice: the filtering of the graphics card
// then never mixes black into the edges of the picture.
void BleedColours(uint32_t* px, uint8_t* mask)
{
	for (int32_t i = 0; i < kTile * kTile; ++i) { mask[i] = (px[i] >> 24) ? 1 : 0; }
	for (int pass = 0; pass < 2; ++pass) {
		for (int32_t y = 0; y < kTile; ++y) {
			for (int32_t x = 0; x < kTile; ++x) {
				const int32_t i = y * kTile + x;
				if (mask[i]) { continue; }
				uint32_t best = 0;
				int32_t bestAlpha = -1;
				for (int32_t dy = -1; dy <= 1; ++dy) {
					const int32_t yy = y + dy;
					if (yy < 0 || yy >= kTile) { continue; }
					for (int32_t dx = -1; dx <= 1; ++dx) {
						const int32_t xx = x + dx;
						if (xx < 0 || xx >= kTile || mask[yy * kTile + xx] != 1) { continue; }
						const uint32_t c = px[yy * kTile + xx];
						if (static_cast<int32_t>(c >> 24) > bestAlpha) { bestAlpha = static_cast<int32_t>(c >> 24); best = c; }
					}
				}
				if (bestAlpha >= 0) { px[i] = best & 0x00FFFFFF; mask[i] = 2; }
			}
		}
		for (int32_t i = 0; i < kTile * kTile; ++i) { if (mask[i] == 2) { mask[i] = 1; } }
	}
}

// ---- which neighbours ----------------------------------------------------------------------------------------------
bool Overlap(int32_t a0, int32_t a1, int32_t b0, int32_t b1) { return a0 < b1 && b0 < a1; }

// Same painter's rule as the map: B is in front of A when it lies after A along X (overlapping in Z) or along Z
// (overlapping in X); otherwise the depth of the centres decides. test18: in the frame of the loaded view rotation.
bool InFront(const City& a0, const City& b0)
{
	City a = a0, b = b0;
	ViewFrame(a0, gRotation, a.x, a.z);
	ViewFrame(b0, gRotation, b.x, b.z);
	if (Overlap(a.z, a.z + a.size, b.z, b.z + b.size)) {
		if (b.x >= a.x + a.size) { return true; }
		if (b.x + b.size <= a.x) { return false; }
	}
	if (Overlap(a.x, a.x + a.size, b.x, b.x + b.size)) {
		if (b.z >= a.z + a.size) { return true; }
		if (b.z + b.size <= a.z) { return false; }
	}
	const float yaw = 22.5f * 3.14159265358979f / 180.0f;
	const float da = (a.x + a.size * 0.5f) * Sin(yaw) + (a.z + a.size * 0.5f) * Cos(yaw);
	const float db = (b.x + b.size * 0.5f) * Sin(yaw) + (b.z + b.size * 0.5f) * Cos(yaw);
	return db > da;
}

bool Touches(const City& a, const City& b)
{
	if (a.x == b.x && a.z == b.z) { return false; }
	return b.x <= a.x + a.size && b.x + b.size >= a.x && b.z <= a.z + a.size && b.z + b.size >= a.z;
}

int32_t SharedEdge(const City& a, const City& b)
{
	int32_t n = 0;
	if (b.x + b.size == a.x || b.x == a.x + a.size) {
		const int32_t lo = a.z > b.z ? a.z : b.z, hi = (a.z + a.size) < (b.z + b.size) ? (a.z + a.size) : (b.z + b.size);
		if (hi > lo) { n = hi - lo; }
	}
	if (b.z + b.size == a.z || b.z == a.z + a.size) {
		const int32_t lo = a.x > b.x ? a.x : b.x, hi = (a.x + a.size) < (b.x + b.size) ? (a.x + a.size) : (b.x + b.size);
		if (hi > lo) { n = hi - lo; }
	}
	return n;
}

int32_t CountLayerTiles(const char* mapFolder, const City& c)
{
	char pattern[800];
	wsprintfA(pattern, "%slayers\\%d_%d\\*", mapFolder, c.x, c.z);
	NB_FIND_DATA fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h == INVALID_HANDLE_VALUE) { return 0; }
	int32_t n = 0;
	int32_t tx = 0, ty = 0;
	do { if (fd.nFileSizeLow > 0 && LayerTile::ParseName(fd.cFileName, &tx, &ty)) { ++n; } } while (FindNextFileA(h, &fd));
	FindClose(h);
	return n;
}

// Part of the neighbours kept: up to `limit` metres beyond the open city, cut sharp (0.9.14: no fading any more).
// The distance of a pixel is measured where it would lie at the usual altitude of the land (`terrain`, 250 m = the
// default sea level): a pixel of the picture shows a point higher than altitude 0, further towards the camera.
// The cliffs drawn under the front edges of a city (+X and +Z sides in rotation 0; test18: the sides facing the camera of
// the view rotation) hang down, i.e. towards the camera: measured that way they fall beyond the front edges of the
// neighbour, and are cut. Buildings rise towards the back: never cut.
struct Band
{
	bool on;         // distance limit
	Grid g;          // pixel -> world at the terrain altitude
	float width;     // size of the open city (m)
	float limit;
	float frontX, frontZ;  // front edges of the neighbour being built (m, open city coordinates)
	int32_t towardsX, towardsZ;  // test18: +1 / -1, the camera's side along X and Z (front edge = the high / low one)
	const uint8_t* occupied;  // region cells covered by a city (1 byte per cell, occW x occH), from region (0, 0)
	int32_t occW, occH, openX, openZ;
};

// Is the ground point (m, open city coordinates) on a cell of the region covered by a city?
// Outside the region, or on an empty cell, nothing covers the cliff: it is kept, as on the region view.
bool CoveredByCity(const Band& b, float wx, float wz)
{
	if (!b.occupied) { return false; }
	const int32_t kOffset = 1 << 16;  // keeps the value positive so that the conversion floors
	const int32_t cx = static_cast<int32_t>(wx / 1024.0f + static_cast<float>(kOffset)) - kOffset + b.openX;
	const int32_t cz = static_cast<int32_t>(wz / 1024.0f + static_cast<float>(kOffset)) - kOffset + b.openZ;
	if (cx < 0 || cz < 0 || cx >= b.occW || cz >= b.occH) { return false; }
	return b.occupied[cz * b.occW + cx] != 0;
}

void ApplyBand(const Band& b, int32_t ci, int32_t cj, uint32_t* cell)
{
	const float centre = b.g.pixelOffset + 0.5f;
	const float px0 = static_cast<float>(ci * kStride) + centre, py0 = static_cast<float>(cj * kStride) + centre;
	Vertex p0, p1, p2;
	PixelToWorld(b.g, px0, py0, p0);
	PixelToWorld(b.g, px0 + 1.0f, py0, p1);
	PixelToWorld(b.g, px0, py0 + 1.0f, p2);
	const float xdx = p1.x - p0.x, zdx = p1.z - p0.z, xdy = p2.x - p0.x, zdy = p2.z - p0.z;
	const float limit2 = b.limit * b.limit;
	// 2 m of tolerance; beyond the front edge = further towards the camera
	const float edgeX = b.towardsX > 0 ? b.frontX + 2.0f : -(b.frontX - 2.0f), edgeZ = b.towardsZ > 0 ? b.frontZ + 2.0f : -(b.frontZ - 2.0f);
	const float sideX = static_cast<float>(b.towardsX), sideZ = static_cast<float>(b.towardsZ);
	for (int32_t y = 0; y < kTile; ++y) {
		uint32_t* row = cell + y * kTile;
		for (int32_t x = 0; x < kTile; ++x) {
			const uint32_t c = row[x];
			if (!(c >> 24)) { continue; }
			const float wx = p0.x + x * xdx + y * xdy, wz = p0.z + x * zdx + y * zdy;
			if ((wx * sideX > edgeX || wz * sideZ > edgeZ) && CoveredByCity(b, wx, wz)) { row[x] = c & 0x00FFFFFF; continue; }  // cliff hidden by the next city
			if (!b.on) { continue; }
			const float dx = wx < 0 ? -wx : (wx > b.width ? wx - b.width : 0.0f);
			const float dz = wz < 0 ? -wz : (wz > b.width ? wz - b.width : 0.0f);
			const float d2 = dx * dx + dz * dz;
			if (d2 >= limit2) { row[x] = c & 0x00FFFFFF; }  // colour kept for the filtering, alpha 0
		}
	}
}

// Resolution of a neighbour's layer (layers\<x>_<z>\resolution.txt), else the map's.
int32_t LayerResolution(const char* mapFolder, const City& c, int32_t mapResolution)
{
	char path[800];
	wsprintfA(path, "%slayers\\%d_%d\\resolution.txt", mapFolder, c.x, c.z);
	HANDLE h = CreateFileA(path, 0x80000000u, 1, nullptr, 3, 0, nullptr);
	if (h == INVALID_HANDLE_VALUE) { return mapResolution; }
	char text[16] = { 0 };
	DWORD read = 0;
	ReadFile(h, text, sizeof(text) - 1, &read, nullptr);
	CloseHandle(h);
	int32_t r = 0;
	for (const char* p = text; *p >= '0' && *p <= '9'; ++p) { r = r * 10 + (*p - '0'); }
	return (r >= 10 && r <= 100) ? r : mapResolution;
}

// 0.9.14: zooms 4 and 5 only show the tiles near the open city. The outline of the open city (its four corners at the
// usual land altitude) in the picture's pixel grid; a texture cell is kept when it comes within `margin` pixels of it
// across or down (N tiles of 512 px of the map).
struct Ring
{
	bool on;
	float px[4], py[4]; float marginX, marginY;  // fixed ring: outline widened by the margins
	int32_t polys;                               // 0.9.18 auto ring: what the screen can reach at each held zoom
	int32_t qn[3]; float qx[3][96], qy[3][96];   // convex polygons, in pixels of this picture
	float safety;                                // pixels added around each cell
};

void WorldToPixel(const Grid& g, float wx, float wz, float& px, float& py);

int32_t AllowedCentres(int32_t zoom, int32_t rotation, float* px, float* py, int32_t* fallbackOut);
int32_t ScreenWidth();
int32_t ScreenHeight();
int32_t ConvexHull(float* x, float* y, int32_t n);
extern uint32_t gCamZooms;

// marginX / marginY: map pixels across and down (<= 0: no ring, everything kept).
// 0.9.18 autoReach: instead, the cells the screen can reach at each held zoom that shows these pictures (the allowed
// screen centres widened by half a screen, taken to this picture's grid through the ground), plus 16 map pixels.
void MakeRing(Ring& r, const Grid& terrain, const City& open, float marginX, float marginY, float layerPerMapPixel, bool autoReach)
{
	r.polys = 0;
	r.safety = 0;
	r.on = marginX > 0 && marginY > 0;
	const float w = static_cast<float>(open.size) * 1024.0f;
	const float cx[4] = { 0.0f, w, w, 0.0f }, cz[4] = { 0.0f, 0.0f, w, w };
	for (int i = 0; i < 4; ++i) { WorldToPixel(terrain, cx[i], cz[i], r.px[i], r.py[i]); }
	r.marginX = marginX * layerPerMapPixel;
	r.marginY = marginY * layerPerMapPixel;
	if (!autoReach || !r.on) { return; }
	const float sw = static_cast<float>(ScreenWidth()) * 0.5f, sh = static_cast<float>(ScreenHeight()) * 0.5f;
	for (int32_t zoom = 3; zoom <= 5; ++zoom) {
		if (!(gCamZooms & (1u << zoom)) || (zoom > 3 && !gZoom5)) { continue; }
		float ax[64], ay[64], hx[160], hy[160];
		const int32_t n = AllowedCentres(zoom, gRotation, ax, ay, nullptr);
		int32_t m = 0;
		for (int32_t i = 0; i < n && m + 4 <= 160; ++i) {
			for (int s = 0; s < 4; ++s) { hx[m] = ax[i] + ((s & 1) ? sw : -sw); hy[m] = ay[i] + ((s & 2) ? sh : -sh); ++m; }
		}
		m = ConvexHull(hx, hy, m);
		if (m < 3 || m > 96) { continue; }
		const Grid gz = MakeGrid(zoom, 100, open, static_cast<int32_t>(terrain.altitude), false, gRotation);
		for (int32_t i = 0; i < m; ++i) {
			Vertex v;
			PixelToWorld(gz, hx[i], hy[i], v);
			WorldToPixel(terrain, v.x, v.z, r.qx[r.polys][i], r.qy[r.polys][i]);
		}
		r.qn[r.polys++] = m;
	}
	r.safety = 16.0f * layerPerMapPixel;
	if (r.polys == 0) { r.on = false; }
}

// 1.1.0: zoom 3: the cells within `limit` metres of the open city (its outline widened by `limit` on every side: a square
// that holds the rounded band), in pixels of this picture.
void MakeBandRing(Ring& r, const Grid& terrain, const City& open, float limit, float layerPerMapPixel)
{
	const float w = static_cast<float>(open.size) * 1024.0f;
	const float cx[4] = { -limit, w + limit, w + limit, -limit }, cz[4] = { -limit, -limit, w + limit, w + limit };
	for (int i = 0; i < 4; ++i) { WorldToPixel(terrain, cx[i], cz[i], r.qx[0][i], r.qy[0][i]); r.px[i] = r.qx[0][i]; r.py[i] = r.qy[0][i]; }
	r.qn[0] = 4;
	r.polys = 1;
	r.marginX = r.marginY = 0;
	r.safety = 16.0f * layerPerMapPixel;
	r.on = true;
}

// Does the convex polygon (x, y, n) meet the rectangle [x0, x1] x [y0, y1]? (separating axes)
bool ConvexMeetsRect(const float* x, const float* y, int32_t n, float x0, float y0, float x1, float y1)
{
	if (n < 3) { return false; }
	float minX = x[0], maxX = x[0], minY = y[0], maxY = y[0];
	for (int32_t i = 1; i < n; ++i) {
		if (x[i] < minX) { minX = x[i]; } if (x[i] > maxX) { maxX = x[i]; }
		if (y[i] < minY) { minY = y[i]; } if (y[i] > maxY) { maxY = y[i]; }
	}
	if (maxX < x0 || minX > x1 || maxY < y0 || minY > y1) { return false; }
	const float rx[4] = { x0, x1, x1, x0 }, ry[4] = { y0, y0, y1, y1 };
	for (int32_t i = 0; i < n; ++i) {
		const int32_t j = (i + 1) % n;
		const float nx = y[j] - y[i], ny = x[i] - x[j];
		float pMin = 0, pMax = 0, qMin = 0, qMax = 0;
		for (int32_t k = 0; k < n; ++k) {
			const float p = nx * x[k] + ny * y[k];
			if (k == 0 || p < pMin) { pMin = p; } if (k == 0 || p > pMax) { pMax = p; }
		}
		for (int32_t k = 0; k < 4; ++k) {
			const float q = nx * rx[k] + ny * ry[k];
			if (k == 0 || q < qMin) { qMin = q; } if (k == 0 || q > qMax) { qMax = q; }
		}
		if (qMax < pMin || qMin > pMax) { return false; }
	}
	return true;
}

// Does the rectangle [x0, x1] x [y0, y1] (pixels), widened by the margin, meet the outline? (separating axes)
bool RingKeeps(const Ring& r, float x0, float y0, float x1, float y1)
{
	if (!r.on) { return true; }
	if (r.polys > 0) {	// 0.9.18: the cell (with its safety margin) meets one of the reachable polygons
		x0 -= r.safety; y0 -= r.safety; x1 += r.safety; y1 += r.safety;
		for (int32_t p = 0; p < r.polys; ++p) {
			if (ConvexMeetsRect(r.qx[p], r.qy[p], r.qn[p], x0, y0, x1, y1)) { return true; }
		}
		return false;
	}
	x0 -= r.marginX; y0 -= r.marginY; x1 += r.marginX; y1 += r.marginY;
	float minX = r.px[0], maxX = r.px[0], minY = r.py[0], maxY = r.py[0];
	for (int i = 1; i < 4; ++i) {
		if (r.px[i] < minX) { minX = r.px[i]; } if (r.px[i] > maxX) { maxX = r.px[i]; }
		if (r.py[i] < minY) { minY = r.py[i]; } if (r.py[i] > maxY) { maxY = r.py[i]; }
	}
	if (maxX < x0 || minX > x1 || maxY < y0 || minY > y1) { return false; }
	const float rx[4] = { x0, x1, x1, x0 }, ry[4] = { y0, y0, y1, y1 };
	for (int i = 0; i < 4; ++i) {
		const int j = (i + 1) & 3;
		const float nx = r.py[j] - r.py[i], ny = r.px[i] - r.px[j];
		float pMin = 0, pMax = 0, qMin = 0, qMax = 0;
		for (int k = 0; k < 4; ++k) {
			const float p = nx * r.px[k] + ny * r.py[k], q = nx * rx[k] + ny * ry[k];
			if (k == 0 || p < pMin) { pMin = p; } if (k == 0 || p > pMax) { pMax = p; }
			if (k == 0 || q < qMin) { qMin = q; } if (k == 0 || q > qMax) { qMax = q; }
		}
		if (qMax < pMin || qMin > pMax) { return false; }
	}
	return true;
}

// Does the whole neighbour lie within `limit` metres of the open city? (then it is shown whole)
bool FitsInBand(const City& c, const City& open, float limit)
{
	const int32_t ox0 = open.x * 1024, ox1 = (open.x + open.size) * 1024, oz0 = open.z * 1024, oz1 = (open.z + open.size) * 1024;
	float far = 0;
	for (int32_t corner = 0; corner < 4; ++corner) {
		const int32_t px = (corner & 1) ? (c.x + c.size) * 1024 : c.x * 1024, pz = (corner & 2) ? (c.z + c.size) * 1024 : c.z * 1024;
		const float dx = static_cast<float>(px < ox0 ? ox0 - px : (px > ox1 ? px - ox1 : 0));
		const float dz = static_cast<float>(pz < oz0 ? oz0 - pz : (pz > oz1 ? pz - oz1 : 0));
		const float d = Sqrt(dx * dx + dz * dz);
		if (d > far) { far = d; }
	}
	return far <= limit + 1.0f;
}

// ---- 1.1.0: pieces of a cell, compressed, and their masks for the mouse -------------------------------------------
// Opaque texels of a piece (alpha >= 96, as the 1-bit mask of before), exactly, in less room: per row the runs of opaque
// texels, or 1 bit per texel when the runs would take more. Header uint32: size | kind << 16 (0 runs, 1 bits). Runs:
// uint16 first[size + 1] (each row's first pair), then the pairs [from, to). Bits: size * size / 8 bytes.
uint8_t* MakeHitMask(const uint32_t* cell, int32_t ox, int32_t oy, int32_t size, bool* full, uint32_t* bytes)
{
	int32_t runs = 0, opaque = 0;
	for (int32_t y = 0; y < size; ++y) {
		const uint32_t* row = cell + (oy + y) * kTile + ox;
		bool in = false;
		for (int32_t x = 0; x < size; ++x) {
			const bool o = (row[x] >> 24) >= 96;
			if (o) { ++opaque; if (!in) { ++runs; } }
			in = o;
		}
	}
	*bytes = 0;
	*full = opaque == size * size;
	if (*full) { return nullptr; }
	const uint32_t runBytes = 4 + static_cast<uint32_t>(size + 1) * 2 + static_cast<uint32_t>(runs) * 4;
	const uint32_t bitBytes = 4 + static_cast<uint32_t>(size * size / 8);
	const bool useBits = runBytes > bitBytes;
	uint8_t* m = static_cast<uint8_t*>(MemAlloc(useBits ? bitBytes : runBytes));
	if (!m) { return nullptr; }
	*bytes = useBits ? bitBytes : runBytes;
	*reinterpret_cast<uint32_t*>(m) = static_cast<uint32_t>(size) | (useBits ? 0x10000u : 0u);
	if (useBits) {
		uint8_t* bits = m + 4;
		memset(bits, 0, static_cast<size_t>(size * size / 8));
		for (int32_t y = 0; y < size; ++y) {
			const uint32_t* row = cell + (oy + y) * kTile + ox;
			for (int32_t x = 0; x < size; ++x) {
				if ((row[x] >> 24) >= 96) { const int32_t k = y * size + x; bits[k >> 3] |= static_cast<uint8_t>(1u << (k & 7)); }
			}
		}
		return m;
	}
	uint16_t* first = reinterpret_cast<uint16_t*>(m + 4);
	uint16_t* pairs = first + size + 1;
	int32_t n = 0;
	for (int32_t y = 0; y < size; ++y) {
		first[y] = static_cast<uint16_t>(n);
		const uint32_t* row = cell + (oy + y) * kTile + ox;
		int32_t x = 0;
		while (x < size) {
			while (x < size && (row[x] >> 24) < 96) { ++x; }
			if (x >= size) { break; }
			const int32_t from = x;
			while (x < size && (row[x] >> 24) >= 96) { ++x; }
			pairs[2 * n] = static_cast<uint16_t>(from);
			pairs[2 * n + 1] = static_cast<uint16_t>(x);
			++n;
		}
	}
	first[size] = static_cast<uint16_t>(n);
	return m;
}

bool HitAt(const uint8_t* m, int32_t x, int32_t y)
{
	const uint32_t h = *reinterpret_cast<const uint32_t*>(m);
	const int32_t size = static_cast<int32_t>(h & 0xFFFF);
	if (x < 0 || y < 0 || x >= size || y >= size) { return false; }
	if (h & 0x10000u) { const int32_t k = y * size + x; return ((m[4 + (k >> 3)] >> (k & 7)) & 1) != 0; }
	const uint16_t* first = reinterpret_cast<const uint16_t*>(m + 4);
	const uint16_t* pairs = first + size + 1;
	for (int32_t r = first[y]; r < first[y + 1]; ++r) {
		if (x < pairs[2 * r]) { return false; }
		if (x < pairs[2 * r + 1]) { return true; }
	}
	return false;
}

// A piece compressed by bands of block rows on several threads (the game waits for the neighbours anyway).
struct CompressJob { const uint32_t* cell; int32_t ox, oy, size, row0, row1; bool dxt5; uint8_t* out; };
DWORD WINAPI CompressRun(void* p)
{
	const CompressJob& j = *static_cast<const CompressJob*>(p);
	if (j.row1 > j.row0) {
		Dxt::Compress(j.cell, kTile, j.ox, j.oy + j.row0, j.size, j.row1 - j.row0, j.dxt5,
			j.out + static_cast<uint32_t>(j.row0 / 4) * static_cast<uint32_t>(j.size / 4) * (j.dxt5 ? 16u : 8u));
	}
	return 0;
}

void CompressPiece(const uint32_t* cell, int32_t ox, int32_t oy, int32_t size, bool dxt5, uint8_t* out)
{
	const int32_t threads = size >= 256 ? gCompressThreads : 1;
	Dxt::Init();
	CompressJob jobs[4];
	const int32_t band = ((size / 4 + threads - 1) / threads) * 4;
	for (int32_t i = 0; i < threads; ++i) {
		jobs[i].cell = cell; jobs[i].ox = ox; jobs[i].oy = oy; jobs[i].size = size; jobs[i].dxt5 = dxt5; jobs[i].out = out;
		jobs[i].row0 = i * band < size ? i * band : size;
		jobs[i].row1 = (i + 1) * band < size ? (i + 1) * band : size;
	}
	HANDLE handles[4];
	DWORD started = 0;
	DWORD ids[4];
	for (int32_t i = 1; i < threads; ++i) {	// 1.1.0: declared ours before they run (the lent cores are for them)
		DWORD id = 0;
		HANDLE h = CreateThread(nullptr, 64 * 1024, &CompressRun, &jobs[i], 0x4 /* CREATE_SUSPENDED */, &id);
		if (h) { Tiles::AddOurThread(id); ResumeThread(h); ids[started] = id; handles[started++] = h; } else { CompressRun(&jobs[i]); }
	}
	CompressRun(&jobs[0]);
	if (started) { WaitForMultipleObjects(started, handles, 1, 0xFFFFFFFF); }
	for (DWORD i = 0; i < started; ++i) { CloseHandle(handles[i]); Tiles::RemoveOurThread(ids[i]); }
}

// One piece of a cell as a quad: its picture (32-bit or compressed) and its mask. False when out of room.
bool AddPiece(const Grid& g, int32_t ci, int32_t cj, const uint32_t* cell, int32_t ox, int32_t oy, int32_t size, bool front, int32_t zoom, int32_t target)
{
	if (gQuadCount >= kMaxQuads) { return false; }
	// DXT1 (alpha on 1 bit) where the picture is drawn texel for texel; DXT5 where the card may smooth it (the colours
	// spread into the transparent texels then count)
	const uint8_t format = (!gDxtWanted || gDxtState < 0) ? kPiece32 : ((gSharp && !gLoadingUpscaled) ? kPieceDxt1 : kPieceDxt5);
	const uint32_t bytes = format == kPiece32 ? static_cast<uint32_t>(size * size * 4) : Dxt::Bytes(size, format == kPieceDxt5);
	uint8_t* data = static_cast<uint8_t*>(MemAlloc(bytes));
	if (!data) { return false; }
	int64_t t0 = 0, t1 = 0;
	QueryPerformanceCounter(&t0);
	if (format == kPiece32) {
		uint32_t* px = reinterpret_cast<uint32_t*>(data);
		for (int32_t y = 0; y < size; ++y) { memcpy(px + y * size, cell + (oy + y) * kTile + ox, static_cast<size_t>(size) * 4); }
	}
	else {
		CompressPiece(cell, ox, oy, size, format == kPieceDxt5, data);
		if (format == kPieceDxt1) {	// texels half transparent (alpha 1 to 127): transparent in DXT1 (log)
			for (int32_t y = 0; y < size; ++y) {
				const uint32_t* row = cell + (oy + y) * kTile + ox;
				for (int32_t x = 0; x < size; ++x) { const uint32_t a = row[x] >> 24; if (a > 0 && a < 128) { ++gPieces.fadedTexels; } }
			}
		}
	}
	QueryPerformanceCounter(&t1);
	gPieces.ticks += t1 - t0;
	bool full = false;
	uint32_t maskBytes = 0;
	uint8_t* hit = MakeHitMask(cell, ox, oy, size, &full, &maskBytes);
	Quad& q = gQuads[gQuadCount++];
	memset(&q, 0, sizeof(q));
	MakeQuad(g, ci, cj, ox, oy, size, q);
	q.data = data;
	q.format = format;
	q.size = size;
	q.hit = hit;
	q.hitFull = full;
	q.front = front;
	q.zoom = zoom;
	q.target = target;
	q.upscaled = gLoadingUpscaled;
	gPieces.pieces[size == kTile ? 0 : (size == 256 ? 1 : 2)]++;
	if (format == kPieceDxt1) { ++gPieces.dxt1; } else if (format == kPieceDxt5) { ++gPieces.dxt5; }
	gPieces.dataBytes += bytes;
	gPieces.maskBytes += maskBytes;
	return true;
}

// A cell in pieces: whole if none of its 16 blocks of 128 px is empty; else its quarters of 256 px without an empty
// block, and the non-empty blocks of the other quarters; the empty blocks left out. Returns the pieces made (-1: room).
int32_t AddPieces(const Grid& g, int32_t ci, int32_t cj, const uint32_t* cell, bool front, int32_t zoom, int32_t target)
{
	bool used[4][4];
	int32_t count = 0;
	for (int32_t by = 0; by < 4; ++by) {
		for (int32_t bx = 0; bx < 4; ++bx) {
			bool any = false;	// a texel drawn there (block (bx, by) drawn over the pixels [127 b, 127 b + 127])
			for (int32_t y = by * 127; y <= by * 127 + 127 && !any; ++y) {
				const uint32_t* row = cell + y * kTile + bx * 127;
				for (int32_t x = 0; x <= 127; ++x) { if (row[x] >> 24) { any = true; break; } }
			}
			used[by][bx] = any;
			if (any) { ++count; }
		}
	}
	++gPieces.cells;
	gPieces.emptyBlocks += 16 - count;
	if (count == 0) { return 0; }
	if (count == 16) { return AddPiece(g, ci, cj, cell, 0, 0, kTile, front, zoom, target) ? 1 : -1; }
	++gPieces.partial;
	int32_t made = 0;
	for (int32_t qy = 0; qy < 2; ++qy) {
		for (int32_t qx = 0; qx < 2; ++qx) {
			const int32_t n = used[2 * qy][2 * qx] + used[2 * qy][2 * qx + 1] + used[2 * qy + 1][2 * qx] + used[2 * qy + 1][2 * qx + 1];
			if (n == 4) {
				if (!AddPiece(g, ci, cj, cell, qx * 254, qy * 254, 256, front, zoom, target)) { return -1; }
				++made;
				continue;
			}
			for (int32_t by = 2 * qy; by < 2 * qy + 2; ++by) {
				for (int32_t bx = 2 * qx; bx < 2 * qx + 2; ++bx) {
					if (!used[by][bx]) { continue; }
					if (!AddPiece(g, ci, cj, cell, bx * 127, by * 127, 128, front, zoom, target)) { return -1; }
					++made;
				}
			}
		}
	}
	return made;
}

// Texture cells of one neighbour. Its layer tiles are listed first (names only, no limit since 0.9.14) and read only
// when a kept cell needs them: at zoom 4 the ring needs a fraction of them. *tilesRead / *tilesListed: for the log.
int32_t LoadNeighbour(const char* mapFolder, const Grid& g, Band band, const Ring& ring, const City& c, const City& open, bool front,
	int32_t zoom, int32_t target, int32_t* tilesRead, int32_t* tilesListed)
{
	*tilesRead = *tilesListed = 0;
	// The cliff (the "earth" under a front edge) is cut only where it falls on another city; elsewhere
	// (border of the region, empty cell, step in the border) it is kept.
	// test18: the front edges are on the camera's side of the view rotation (rotation 0: +X and +Z)
	band.frontX = static_cast<float>(((band.towardsX > 0 ? c.x + c.size : c.x) - open.x) * 1024);
	band.frontZ = static_cast<float>(((band.towardsZ > 0 ? c.z + c.size : c.z) - open.z) * 1024);
	// A neighbour that fits in the band is shown whole.
	if (band.on && FitsInBand(c, open, band.limit)) { band.on = false; }
	char dir[800], pattern[800];
	wsprintfA(dir, "%slayers\\%d_%d\\", mapFolder, c.x, c.z);
	StrCopy(pattern, sizeof(pattern), dir);
	StrAppend(pattern, sizeof(pattern), "*");
	int32_t cap = 512, count = 0, failed = 0, lowMemory = 0, memoryTick = 0;
	bool lowMemoryNow = false;
	int32_t* names = static_cast<int32_t*>(MemAlloc(sizeof(int32_t) * 2 * cap));
	if (!names) { return 0; }
	NB_FIND_DATA fd;
	HANDLE h = FindFirstFileA(pattern, &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			int32_t tx = 0, ty = 0;
			if (fd.nFileSizeLow == 0 || !LayerTile::ParseName(fd.cFileName, &tx, &ty)) { continue; }
			if (count >= cap) {
				int32_t* grown = static_cast<int32_t*>(MemRealloc(names, sizeof(int32_t) * 4 * cap));
				if (!grown) { ++failed; continue; }
				names = grown;
				cap *= 2;
			}
			names[count * 2] = tx;
			names[count * 2 + 1] = ty;
			++count;
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	*tilesListed = count;
	int32_t made = 0;
	if (count > 0) {
		int32_t minTx = names[0], maxTx = minTx, minTy = names[1], maxTy = minTy;
		for (int32_t k = 1; k < count; ++k) {
			if (names[k * 2] < minTx) { minTx = names[k * 2]; }
			if (names[k * 2] > maxTx) { maxTx = names[k * 2]; }
			if (names[k * 2 + 1] < minTy) { minTy = names[k * 2 + 1]; }
			if (names[k * 2 + 1] > maxTy) { maxTy = names[k * 2 + 1]; }
		}
		const int32_t gw = maxTx - minTx + 1, gh = maxTy - minTy + 1;
		uint32_t** grid = static_cast<uint32_t**>(MemAlloc(sizeof(uint32_t*) * gw * gh));
		uint8_t* present = static_cast<uint8_t*>(MemAlloc(static_cast<size_t>(gw) * gh));
		uint8_t* mask = static_cast<uint8_t*>(MemAlloc(kTile * kTile));
		if (grid && present && mask) {
			for (int32_t k = 0; k < count; ++k) { present[(names[k * 2 + 1] - minTy) * gw + (names[k * 2] - minTx)] = 1; }
			// layer tile (tx, ty), read at its first use (nullptr: none or unreadable)
			auto source = [&](int32_t tx, int32_t ty) -> const uint32_t* {
				if (tx < minTx || tx > maxTx || ty < minTy || ty > maxTy) { return nullptr; }
				const int32_t i = (ty - minTy) * gw + (tx - minTx);
				if (present[i] == 1) {
					char path[1100];
					wsprintfA(path, "%s%d_%d", dir, tx, ty);
					grid[i] = LoadTile(path);
					present[i] = grid[i] ? 2 : 0;
					if (grid[i]) { ++*tilesRead; } else { ++failed; }
				}
				return present[i] == 2 ? grid[i] : nullptr;
			};
			// cells touching the source pixels, with a margin of one pixel
			const int32_t ci0 = FloorDiv(minTx * kTile - 1, kStride), ci1 = FloorDiv((maxTx + 1) * kTile, kStride);
			const int32_t cj0 = FloorDiv(minTy * kTile - 1, kStride), cj1 = FloorDiv((maxTy + 1) * kTile, kStride);
			for (int32_t cj = cj0; cj <= cj1; ++cj) {
				for (int32_t ci = ci0; ci <= ci1; ++ci) {
					const float x0 = static_cast<float>(ci * kStride), y0 = static_cast<float>(cj * kStride);
					if (!RingKeeps(ring, x0, y0, x0 + kStride, y0 + kStride)) { continue; }
					bool covered = false;  // a layer tile under this cell?
					for (int32_t ty = FloorDiv(cj * kStride, kTile); ty <= FloorDiv(cj * kStride + kStride, kTile) && !covered; ++ty) {
						for (int32_t tx = FloorDiv(ci * kStride, kTile); tx <= FloorDiv(ci * kStride + kStride, kTile) && !covered; ++tx) {
							covered = tx >= minTx && tx <= maxTx && ty >= minTy && ty <= maxTy && present[(ty - minTy) * gw + (tx - minTx)] != 0;
						}
					}
					if (!covered) { continue; }
					if (gQuadCount >= kMaxQuads) { ++failed; continue; }
					if ((++memoryTick & 3) == 1 && MemoryLow()) { lowMemoryNow = true; }  // 1.1.0: checked every 4 cells
					if (lowMemoryNow) { ++lowMemory; continue; }
					uint32_t* cell = static_cast<uint32_t*>(MemAlloc(sizeof(uint32_t) * kTile * kTile));
					if (!cell) { ++failed; continue; }
					bool any = false;
					for (int32_t y = 0; y < kTile; ++y) {
						uint32_t* row = cell + y * kTile;
						const int32_t gy = cj * kStride + y;
						const int32_t ty = FloorDiv(gy, kTile);
						int32_t x = 0;
						while (x < kTile) {
							const int32_t gx = ci * kStride + x;
							const int32_t tx = FloorDiv(gx, kTile);
							const int32_t sx = gx - tx * kTile;
							int32_t run = kTile - sx;
							if (run > kTile - x) { run = kTile - x; }
							const uint32_t* src = source(tx, ty);
							if (src) {
								const uint32_t* sp = src + (gy - ty * kTile) * kTile + sx;
								for (int32_t k = 0; k < run; ++k) { row[x + k] = sp[k]; any |= (sp[k] >> 24) != 0; }
							}
							else { memset(row + x, 0, sizeof(uint32_t) * run); }
							x += run;
						}
					}
					if (any) {
						ApplyBand(band, ci, cj, cell);
						any = false;
						for (int32_t k = 0; k < kTile * kTile && !any; ++k) { any = (cell[k] >> 24) != 0; }
					}
					if (!any) { MemFree(cell); continue; }
					if (gHazeOn && gHaze > 0) { ApplyHaze(cell, kTile * kTile); }  // 1.1.0
					BleedColours(cell, mask);  // the alpha stays: the masks for the mouse are made from it
					// 1.1.0: the cell in pieces (the empty parts left out), compressed; the cell's pixels freed at once
					const int32_t pieces = AddPieces(g, ci, cj, cell, front, zoom, target);
					MemFree(cell);
					if (pieces < 0) { ++failed; continue; }
					made += pieces;
				}
			}
			for (int32_t i = 0; i < gw * gh; ++i) { MemFree(grid[i]); }
		}
		MemFree(mask);
		MemFree(present);
		MemFree(grid);
	}
	MemFree(names);
	if (failed) { Log("  neighbor (%d, %d): %d unreadable tile(s) or too many textures", c.x, c.z, failed); }
	if (lowMemory) {
		++gMemSkipped;
		Log("  neighbor (%d, %d): %d piece(s) left out, only %u MB of address space left (floor %d MB)", c.x, c.z, lowMemory, FreeAddressMB(), gMemFloorMB);
	}
	return made;
}

// ---- drawing -------------------------------------------------------------------------------------------------------
uint32_t CreateTexture(void* gdriver, const uint32_t* argb, int32_t size)
{
	void* factory = *reinterpret_cast<void**>(kBufferFactory);
	if (!factory || !gdriver) { return 0; }
	cIGZBuffer* buffer = nullptr;
	typedef bool(__thiscall* CreateFn)(void*, cIGZBuffer**);
	if (!(*reinterpret_cast<CreateFn* const*>(factory))[3](factory, &buffer) || !buffer) { return 0; }
	uint32_t texture = 0;
	if (buffer->Init(size, size, static_cast<cGZBufferColorType::eColorType>(9), 32) && buffer->Lock(0x8040)) {
		uint8_t* bits = reinterpret_cast<uint8_t*>(buffer->GetColorSurfaceBits());
		const uint32_t stride = buffer->GetColorSurfaceStride();
		if (bits && stride >= static_cast<uint32_t>(size) * 4) {
			for (int32_t y = 0; y < size; ++y) { memcpy(bits + y * stride, argb + y * size, static_cast<size_t>(size) * 4); }
		}
		buffer->Unlock(0x8040);
		if (bits && !GameFn<TextureFromBufferFn>(kTextureFromBuffer)(buffer, gdriver, &texture, 1, nullptr, nullptr, nullptr)) { texture = 0; }
	}
	buffer->Release();
	return texture;
}

bool ScreenToPlane(int32_t x, int32_t z, float plane, float& wx, float& wz);

// Continuous map pixel coordinates of a point of the ground plane (inverse of PixelToWorld).
void WorldToPixel(const Grid& g, float wx, float wz, float& px, float& py)
{
	const float tx = (wx - g.shiftX) / 16.0f + g.originX, tz = (wz - g.shiftZ) / 16.0f + g.originZ;
	px = tx * g.ax + tz * g.bx;
	py = tx * g.ay + tz * g.by;
}

int32_t Milli(float v) { return static_cast<int32_t>(v * 1000.0f + (v >= 0 ? 0.5f : -0.5f)); }

void DrawLayerBody(void* ctx, bool front);
void DrawLayer(void* ctx, bool front)
{
	if (gOff) { return; }
	const int32_t wd = Watchdog::Enter(Watchdog::kDraw);
	DrawLayerBody(ctx, front);
	Watchdog::Leave(wd);
}

// 1.1.0: may this driver make DXT textures? Asked once per driver: its mode says so (sGDMode +0x2C), or it is the
// game's DirectX driver (which loads them whether or not its mode says so); every texture checked with GetError anyway.
bool DxtUsable(void* gdriver)
{
	if (gdriver != gDxtDriver) { gDxtDriver = gdriver; gDxtState = 0; }
	if (gDxtState != 0) { return gDxtState > 0; }
	uint8_t mode[0x40];
	memset(mode, 0, sizeof(mode));
	VSlot<DriverModeInfoFn>(gdriver, kDriverSlotModeInfo)(gdriver, mode);
	const bool offered = mode[0x2C] != 0;
	const uintptr_t table = *reinterpret_cast<const uintptr_t*>(gdriver);
	const bool gameDirectX = table == kGameDirectXDriverVtable;
	gDxtState = (offered || gameDirectX) ? 1 : -1;
	char name[80];
	if (gameDirectX) { StrCopy(name, sizeof(name), "the game's DirectX driver"); }
	else if (table == kGameOpenGLDriverVtable) { StrCopy(name, sizeof(name), "the game's OpenGL driver"); }
	else { wsprintfA(name, "a driver of a plugin (table 0x%08X)", static_cast<uint32_t>(table)); }
	Log("Neighbor textures: %s, DXT textures %s.", name, offered ? "offered: compressed textures" :
		(gameDirectX ? "not announced, tried (that driver loads them)" : "not offered: 32-bit textures"));
	return gDxtState > 0;
}

// A DXT texture made by the driver (0: refused, DXT textures given up for this driver).
uint32_t CreateDxtTexture(void* gdriver, const Quad& q)
{
	const bool dxt5 = q.format == kPieceDxt5;
	const uint32_t before = VSlot<DriverGetErrorFn>(gdriver, kDriverSlotGetError)(gdriver);  // an error left there: not ours
	const intptr_t texture = VSlot<DriverCreateTextureFn>(gdriver, kDriverSlotCreateTexture)(gdriver, dxt5 ? 7u : 5u,
		static_cast<uint32_t>(q.size), static_cast<uint32_t>(q.size), 1u, 2u);
	if (texture != 0) {
		VSlot<DriverLoadLevelFn>(gdriver, kDriverSlotLoadTextureLevel)(gdriver, static_cast<uint32_t>(texture), 0, 0, 0, q.size, q.size,
			dxt5 ? 10u : 8u, 1u, 0u, q.data);
	}
	const uint32_t error = VSlot<DriverGetErrorFn>(gdriver, kDriverSlotGetError)(gdriver);
	if (texture != 0 && error == 0) { return static_cast<uint32_t>(texture); }
	if (texture != 0) { GameFn<TextureDeleteFn>(kTextureDelete)(gdriver, static_cast<uint32_t>(texture)); }
	gDxtState = -1;
	Log("Neighbor textures: the driver refused a %s texture of %d px (texture %d, error %u%s): 32-bit textures from now on.",
		dxt5 ? "DXT5" : "DXT1", q.size, static_cast<int32_t>(texture), error, before ? ", after an error of its own" : "");
	return 0;
}

// The texture of a piece: DXT if the driver takes them, else 32-bit (from the compressed picture if need be).
uint32_t MakeTexture(void* gdriver, const Quad& q)
{
	if (q.format == kPiece32) { return CreateTexture(gdriver, reinterpret_cast<const uint32_t*>(q.data), q.size); }
	if (DxtUsable(gdriver)) {
		const uint32_t texture = CreateDxtTexture(gdriver, q);
		if (texture) { return texture; }
	}
	uint32_t* px = static_cast<uint32_t*>(MemAlloc(static_cast<size_t>(q.size) * q.size * 4));
	if (!px) { return 0; }
	Dxt::Decompress(q.data, q.size, q.format == kPieceDxt5, px);
	const uint32_t texture = CreateTexture(gdriver, px, q.size);
	MemFree(px);
	return texture;
}

// test21: the depth under the pictures in front of the city. They are drawn over the city without depth, so the depth
// buffer kept the played city's there; whatever reads it afterwards took them for the city: SCD3D11's live shadows
// (rebuilt from the depth after the scene) painted the played city's shadows on them. Drawn once more, colourless, only
// their visible texels, with a projection whose z row is its w row (depth exactly 1.0, as the empty backdrop), then the
// context's projection loaded back as the game loads it. Nothing drawn by the game follows these pictures in the view.
bool gFarDepthLogged = false;
template <typename Filter> void FarDepthUnder(void* ctx, int32_t zoom, Filter& useFilter)
{
	uint8_t* c = static_cast<uint8_t*>(ctx);
	void* const driver = *reinterpret_cast<void**>(c + kCtxGDriver);
	void* const camera = *reinterpret_cast<void**>(c + kCtxCamera);
	// only with the 3D view's camera in the context (Set3DCameraView just called): its projection is the one loaded
	void* const camera3D = gRenderer ? *reinterpret_cast<void**>(static_cast<uint8_t*>(gRenderer) + kRendererCamera3D) : nullptr;
	if (!driver || !camera || camera != camera3D) {
		if (!gFarDepthLogged) {
			gFarDepthLogged = true;
			Log("Neighbors in front of the city: depth under them left as it is (%s).", !driver ? "no driver" : (!camera ? "no camera in the draw context" : "the draw context's camera is not the 3D view's"));
		}
		return;
	}
	const float* const m = GameFn<CameraProjectionFn>(kCameraProjection)(camera);
	float loaded[16], farMatrix[16];
	for (int32_t i = 0; i < 4; ++i) {
		for (int32_t j = 0; j < 4; ++j) { loaded[i * 4 + j] = m[j * 4 + i]; }  // as 0x7D3D80: the transpose
	}
	for (int32_t i = 0; i < 16; ++i) { farMatrix[i] = loaded[i]; }
	for (int32_t col = 0; col < 4; ++col) { farMatrix[col * 4 + 2] = farMatrix[col * 4 + 3]; }  // z = w: depth 1.0 everywhere
	DriverMatrixModeFn const mode = VSlot<DriverMatrixModeFn>(driver, kDriverSlotMatrixMode);
	DriverLoadMatrixFn const load = VSlot<DriverLoadMatrixFn>(driver, kDriverSlotLoadMatrix);
	mode(driver, 1);
	load(driver, farMatrix);
	mode(driver, 0);
	// colour off, depth always written, alpha test as the pictures (transparent texels write nothing), no blending
	uint32_t state[2] = { 0, 0 };
	GameFn<StateBuildFn>(kStateBuild)(state, 0, 1, 1, 1, 0, 1, 0, 7, 4, 5, 4, 0.0f, 1, -1);
	GameFn<SetStateFn>(kSetState)(ctx, state);
	int32_t drawn = 0;
	for (int32_t i = 0; i < gQuadCount; ++i) {
		const Quad& q = gQuads[i];
		if (!q.front || q.zoom != zoom || !q.texture) { continue; }
		GameFn<SetTextureFn>(kSetTexture)(ctx, q.texture, 0);
		useFilter(q);
		GameFn<DrawArraysFn>(kDrawArrays)(ctx, kPrimitiveStrip, kVertexXYZUV, 4, q.v);
		++drawn;
	}
	mode(driver, 1);
	load(driver, loaded);
	mode(driver, 0);
	if (!gFarDepthLogged) {
		gFarDepthLogged = true;
		Log("Neighbors in front of the city: depth set to far under their %d picture(s) (shadows rebuilt from the depth, as SCD3D11's live shadows, leave them alone).", drawn);
	}
}

bool HasMap(int32_t zoom);  // 1.1.0: a map of that zoom index in the rotation loaded

void DrawLayerBody(void* ctx, bool front)
{
	if (gThumbnailDepth > 0 || !ctx || !gRenderer || gQuadCount == 0) { return; }
	uint8_t* c = static_cast<uint8_t*>(ctx);
	const uint8_t* camera = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(gRenderer) + kRendererCameraControl);
	const int32_t view = camera ? *reinterpret_cast<const int32_t*>(camera + 0x108) : -1;
	const int32_t zoom = ShownZoom(view);  // 0.9.14: the zoom 5 view shows the zoom 4 quads
	const bool doubled = view != zoom;
	const int32_t rotation = camera ? *reinterpret_cast<const int32_t*>(camera + 0x10C) : -1;
	if (view != gLastZoomLogged || rotation != gLastRotationLogged) {
		gLastZoomLogged = view;
		gLastRotationLogged = rotation;
		bool any = false;
		for (int32_t i = 0; i < gQuadCount && !any; ++i) { any = gQuads[i].zoom == zoom; }
		// test18: rotations named 1 to 4 (the ini's); the neighbours of one rotation loaded at a time
		if (rotation == gRotation && any) { Log("Neighbors: view at zoom %d, rotation %d -> shown%s.", view + 1, rotation + 1, !doubled ? "" : (view == 5 ? " (zoom 4 pictures enlarged x4, nearest)" : " (zoom 4 pictures enlarged x2, nearest)")); }
		else if (rotation != gRotation) {
			Log("Neighbors: view at zoom %d, rotation %d -> hidden (%s).", view + 1, rotation + 1, RotationHeld(rotation) ? "its pictures not loaded yet" : "no CityScope photos in this view rotation");
		}
		else if (((gPendingZooms >> zoom) & 1) || (gShownOnly && zoom >= 0 && zoom < 6 && !((gLoadedZooms >> zoom) & 1) && HasMap(zoom))) {
			Log("Neighbors: view at zoom %d, rotation %d -> hidden (its pictures not loaded yet).", view + 1, rotation + 1);
		}
		else { Log("Neighbors: view at zoom %d -> hidden (no CityScope map at this zoom).", view + 1); }
	}
	if (rotation != gRotation) { return; }

	// The pictures are modulated by the game's day/night colour (draw context: flag +0x90, colour +0x94, set by the
	// renderer for the whole static scene), like the rest of the scene.
	// textures, created with the renderer's own driver at the first draw
	void* gdriver = *reinterpret_cast<void**>(c + kCtxGDriver);
	if (!gGDriver) { gGDriver = gdriver; }
	int32_t count = 0, created = 0;
	const uint32_t freeBefore = FreeAddressKB();
	for (int32_t i = 0; i < gQuadCount; ++i) {
		Quad& q = gQuads[i];
		if (q.front != front || q.zoom != zoom) { continue; }
		if (!q.texture && q.data && gdriver == gGDriver) {
			q.texture = MakeTexture(gdriver, q);
			if (q.texture) { ++gTexturesCreated; ++created; } else { ++gTextureFailures; }
		}
		if (q.texture) { ++count; }
	}
	if (created) {	// 1.1.0: the address space the textures took (measured before their pictures are freed)
		const uint32_t freeAfter = FreeAddressKB();
		if (zoom >= 0 && zoom < 6 && gMeasure[zoom].active) {
			gMeasure[zoom].textures += created;
			gMeasure[zoom].texturesKB += freeBefore > freeAfter ? freeBefore - freeAfter : 0;
		}
	}
	if (gdriver == gGDriver) {	// the pictures given to the driver (or refused by it) freed
		for (int32_t i = 0; i < gQuadCount; ++i) {
			Quad& q = gQuads[i];
			if (q.front == front && q.zoom == zoom && q.data) { MemFree(q.data); q.data = nullptr; }
		}
	}
	if (zoom >= 0 && zoom < 6 && gMeasure[zoom].active) {
		bool waiting = false;
		for (int32_t i = 0; i < gQuadCount && !waiting; ++i) { waiting = gQuads[i].zoom == zoom && gQuads[i].data != nullptr; }
		if (!waiting) {
			Measure& m = gMeasure[zoom];
			m.active = false;
			Log("Neighbors at zoom %d: %d texture(s) made, %u KB of address space taken by them, %u KB each (their pictures: %u KB, %s).",
				zoom + 1, m.textures, m.texturesKB, m.textures ? m.texturesKB / static_cast<uint32_t>(m.textures) : 0u,
				m.dataKB, (gDxtWanted && gDxtState > 0) ? "compressed" : "32-bit");
		}
	}
	if (count == 0) { return; }

	const uint32_t oldState = *reinterpret_cast<const uint32_t*>(c + kCtxState);
	const uint8_t* stages = *reinterpret_cast<uint8_t* const*>(c + kCtxStages);
	const uint32_t oldTexture = stages ? *reinterpret_cast<const uint32_t*>(stages) : 0;
	const int32_t oldMag = stages ? *reinterpret_cast<const int32_t*>(stages + 0x14) : 1;
	const int32_t oldMin = stages ? *reinterpret_cast<const int32_t*>(stages + 0x10) : 1;
	int32_t filter = -1;  // filter set for our quads (-1 = the game's)
	auto useFilter = [&](const Quad& q) {
		const int32_t want = (doubled || (gSharp && !q.upscaled)) ? 0 : 1;  // zoom 5: always nearest
		if (want != filter) { GameFn<SetTextureFilterFn>(kSetTextureFilter)(ctx, want, want, 0); filter = want; }
	};

	VSlot<RendererVoidFn>(gRenderer, kSlotSet3DCameraView)(gRenderer);
	GameFn<ModelIdentityFn>(kModelIdentity)(ctx);
	uint32_t state[2] = { 0, 0 };
	if (front) {
		// drawn over the city: no depth test, transparent where the picture is (like the game's 2D overlays)
		GameFn<StateBuildFn>(kStateBuild)(state, 1, 0, 0, 1, 1, 1, 0, -1, 4, 5, 4, 0.0f, 1, -1);
	}
	else {
		// behind the city: depth-tested and written, so that the city (always above altitude 0) hides it
		GameFn<StateBuildFn>(kStateBuild)(state, 1, 1, 1, 1, 1, 1, 0, 3, 4, 5, 4, 0.0f, 1, -1);
	}
	GameFn<SetStateFn>(kSetState)(ctx, state);
	for (int32_t i = 0; i < gQuadCount; ++i) {
		const Quad& q = gQuads[i];
		if (q.front != front || q.zoom != zoom || !q.texture) { continue; }
		GameFn<SetTextureFn>(kSetTexture)(ctx, q.texture, 0);
		useFilter(q);
		GameFn<DrawArraysFn>(kDrawArrays)(ctx, kPrimitiveStrip, kVertexXYZUV, 4, q.v);
	}
	// neighbour under the query tool: drawn a second time, added in colour (like the game's highlight)
	bool hovered = false;
	for (int32_t i = 0; i < gQuadCount && gHover >= 0 && !hovered; ++i) {
		const Quad& q = gQuads[i];
		hovered = q.front == front && q.zoom == zoom && q.texture && q.target == gHover;
	}
	if (hovered) {
		const bool tint = c[0x90] != 0;
		const float* day = reinterpret_cast<const float*>(c + 0x94);
		const float one[3] = { 1.0f, 1.0f, 1.0f };
		const float* current = tint ? day : one;
		const float overlay[3] = { gHoverColour[0] * current[0], gHoverColour[1] * current[1], gHoverColour[2] * current[2] };
		uint32_t add[2] = { 0, 0 };
		if (front) { GameFn<StateBuildFn>(kStateBuild)(add, 1, 0, 0, 1, 1, 1, 0, -1, 4, 1, 4, 0.0f, 1, -1); }
		else { GameFn<StateBuildFn>(kStateBuild)(add, 1, 0, 1, 1, 1, 1, 0, 3, 4, 1, 4, 0.0f, 1, -1); }
		GameFn<SetStateFn>(kSetState)(ctx, add);
		GameFn<SetColorFn>(kSetColorRaw)(ctx, overlay);
		for (int32_t i = 0; i < gQuadCount; ++i) {
			const Quad& q = gQuads[i];
			if (q.front != front || q.zoom != zoom || !q.texture || q.target != gHover) { continue; }
			GameFn<SetTextureFn>(kSetTexture)(ctx, q.texture, 0);
			useFilter(q);
			GameFn<DrawArraysFn>(kDrawArrays)(ctx, kPrimitiveStrip, kVertexXYZUV, 4, q.v);
		}
		GameFn<SetColorFn>(kSetColorRaw)(ctx, current);
	}
	if (front) { FarDepthUnder(ctx, zoom, useFilter); }
	const uint32_t restore[2] = { oldState, 0xFFFFFFFF };
	GameFn<SetStateFn>(kSetState)(ctx, restore);
	GameFn<SetTextureFn>(kSetTexture)(ctx, oldTexture, 0);
	if (filter >= 0) { GameFn<SetTextureFilterFn>(kSetTextureFilter)(ctx, oldMag, oldMin, 0); }  // the game's filtering back

	if (created) {
		Log("Neighbors %s (layer %d, zoom %d): %d texture(s) drawn, %d created now (%d failure(s) in all).",
			front ? "in front of the city" : "behind the city", *reinterpret_cast<const int32_t*>(c + kCtxLayer), zoom + 1, count, created, gTextureFailures);
	}
}

// 0.9.19: frees the quads of one zoom index only (the others stay), keeping the order
void FreeQuadsOfZoom(int32_t zoom)
{
	int32_t kept = 0;
	for (int32_t i = 0; i < gQuadCount; ++i) {
		Quad& q = gQuads[i];
		if (q.zoom != zoom) { if (kept != i) { gQuads[kept] = q; } ++kept; continue; }
		if (q.texture && gGDriver) { GameFn<TextureDeleteFn>(kTextureDelete)(gGDriver, q.texture); }
		MemFree(q.data);
		MemFree(q.hit);
	}
	gQuadCount = kept;
	if (zoom >= 0 && zoom < 6) { gMeasure[zoom].active = false; }
	gLoadedZooms &= ~(1u << zoom);
}

void FreeQuads()
{
	for (int32_t i = 0; i < gQuadCount; ++i) {
		Quad& q = gQuads[i];
		if (q.texture && gGDriver) { GameFn<TextureDeleteFn>(kTextureDelete)(gGDriver, q.texture); }
		MemFree(q.data);
		q.data = nullptr;
		MemFree(q.hit);
		q.hit = nullptr;
		q.texture = 0;
	}
	gQuadCount = 0;
	for (int32_t z = 0; z < 6; ++z) { gMeasure[z].active = false; }
	gTargetCount = 0;
	gHover = -1;
	gGDriver = nullptr;
	gLoadedZooms = 0;
}

// ---- mouse (query tool) --------------------------------------------------------------------------------------------
// Point of the ground plane of the quads under the screen point (x, z of the 3D view), from the game camera's ray.
bool ScreenToPlane(int32_t x, int32_t z, float plane, float& wx, float& wz)
{
	void* camera = VSlot<GetCameraFn>(gRenderer, kSlotGetCamera)(gRenderer);
	if (!camera) { return false; }
	const float screen[2] = { static_cast<float>(x), static_cast<float>(z) };
	float origin[3] = { 0, 0, 0 }, direction[3] = { 0, 0, 0 };
	if (!GameFn<ScreenToRayFn>(kScreenToRay)(camera, screen, origin, direction)) { return false; }
	if (direction[1] > -1e-4f && direction[1] < 1e-4f) { return false; }
	const float t = (plane - origin[1]) / direction[1];
	wx = origin[0] + t * direction[0];
	wz = origin[2] + t * direction[2];
	return true;
}

// Is the plane point (wx, wz) on an opaque pixel of the quad?
bool QuadOpaqueAt(const Quad& q, float wx, float wz)
{
	if (!q.hit && !q.hitFull) { return false; }
	const float e1x = q.v[2].x - q.v[0].x, e1z = q.v[2].z - q.v[0].z;  // along u
	const float e2x = q.v[1].x - q.v[0].x, e2z = q.v[1].z - q.v[0].z;  // along v
	const float det = e1x * e2z - e1z * e2x;
	if (det > -1e-6f && det < 1e-6f) { return false; }
	const float dx = wx - q.v[0].x, dz = wz - q.v[0].z;
	const float fu = (dx * e2z - dz * e2x) / det, fv = (e1x * dz - e1z * dx) / det;
	if (fu < 0.0f || fu > 1.0f || fv < 0.0f || fv > 1.0f) { return false; }
	const float span = static_cast<float>(PieceSpan(q.size));
	const int32_t px = static_cast<int32_t>(fu * span + 0.5f), py = static_cast<int32_t>(fv * span + 0.5f);
	return q.hitFull || HitAt(q.hit, px, py);
}

// Neighbour drawn at the screen point: index in gTargets, -1 none, -2 the open city (its terrain is in front).
int32_t HitTest(int32_t x, int32_t z, float* ground, bool* onCity)
{
	if (onCity) { *onCity = false; }
	if (!gRenderer || gQuadCount == 0 || gThumbnailDepth > 0) { return -1; }
	const uint8_t* camera = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(gRenderer) + kRendererCameraControl);
	if (!camera || *reinterpret_cast<const int32_t*>(camera + 0x10C) != gRotation) { return -1; }  // test18: the rotation loaded
	const int32_t zoom = ShownZoom(*reinterpret_cast<const int32_t*>(camera + 0x108));
	float plane = 0;
	bool any = false;
	for (int32_t i = 0; i < gQuadCount && !any; ++i) { if (gQuads[i].zoom == zoom) { plane = gQuads[i].v[0].y; any = true; } }
	if (!any) { return -1; }
	float wx = 0, wz = 0;
	if (!ScreenToPlane(x, z, plane, wx, wz)) { return -1; }
	if (ground) { ground[0] = wx; ground[1] = wz; }
	// in front of the city first (drawn last, on top), then behind it unless the city's terrain is there
	for (int32_t i = gQuadCount - 1; i >= 0; --i) {
		const Quad& q = gQuads[i];
		if (q.front && q.zoom == zoom && QuadOpaqueAt(q, wx, wz)) { return q.target; }
	}
	float terrain[3] = { 0, 0, 0 };
	if (VSlot<PickTerrainFn>(gRenderer, kSlotPickTerrain)(gRenderer, x, z, terrain, false, false)) {
		if (onCity) { *onCity = true; }
		for (int i = 0; i < 3; ++i) { gLastTerrain[i] = terrain[i]; }
		return -2;
	}
	for (int32_t i = gQuadCount - 1; i >= 0; --i) {
		const Quad& q = gQuads[i];
		if (!q.front && q.zoom == zoom && QuadOpaqueAt(q, wx, wz)) { return q.target; }
	}
	return -1;
}

void ReleaseGameString(void* s) { if (s) { (*reinterpret_cast<uint32_t(__thiscall***)(void*)>(s))[2](s); } }

void ShowCursorText(void* view, int32_t target)
{
	if (!view) { return; }
	if (target < 0) {
		if (gCursorView) { VSlot<ClearCursorTextFn>(gCursorView, kViewSlotClearCursorText)(gCursorView, kCursorTextId); }
		gCursorView = nullptr;
		return;
	}
	if (!gMakeString) { return; }
	const Target& t = gTargets[target];
	char title[128];
	if (t.name[0]) { StrCopy(title, sizeof(title), t.name); }
	else { wsprintfA(title, "(%d, %d)", t.c.x, t.c.z); }
	void* a = gMakeString(title);
	void* b = gMakeString("Click: change city");
	if (a && b) {
		VSlot<SetCursorTextFn>(view, kViewSlotSetCursorText)(view, kCursorTextId, 1000, a, b, 0);
		gCursorView = view;
	}
	ReleaseGameString(a);
	ReleaseGameString(b);
}

void SetHover(void* view, int32_t target)
{
	if (target == gHover) { return; }
	gHover = target;
	ShowCursorText(view ? view : gCursorView, target);
	if (gRenderer) { VSlot<RendererVoidFn>(gRenderer, kSlotForceFullRedraw)(gRenderer); }
	if (gVerbose) {
		if (target >= 0) { Log("Neighbors: hovering (%d, %d) \"%s\".", gTargets[target].c.x, gTargets[target].c.z, gTargets[target].name); }
		else { Log("Neighbors: hover ended."); }
	}
}

void* ControlView(void* control) { return *reinterpret_cast<void**>(static_cast<uint8_t*>(control) + kControlView3D); }

bool __fastcall NB_QueryMouseDownL(void* control, void*, int32_t x, int32_t z, uint32_t keys)
{
	if (gClickable && !gOff && gQuadCount > 0) {
		float ground[2] = { 0, 0 };
		bool onCity = false;
		const int32_t t = HitTest(x, z, ground, &onCity);
		if (t >= 0) {
			Log("Neighbors: click on (%d, %d) \"%s\" (screen %d, %d; ground %d, %d m).",
				gTargets[t].c.x, gTargets[t].c.z, gTargets[t].name, x, z, static_cast<int32_t>(ground[0]), static_cast<int32_t>(ground[1]));
			if (gOnClick) { gOnClick(gTargets[t].c); }
			return true;
		}
		if (gVerbose && onCity) {
			Log("Neighbors: click on the city (screen %d, %d; plane %d, %d m; terrain %d, %d, %d m).", x, z,
				static_cast<int32_t>(ground[0]), static_cast<int32_t>(ground[1]),
				static_cast<int32_t>(gLastTerrain[0]), static_cast<int32_t>(gLastTerrain[1]), static_cast<int32_t>(gLastTerrain[2]));
		}
		else if (gVerbose) {
			Log("Neighbors: click on nothing (screen %d, %d; plane %d, %d m).", x, z, static_cast<int32_t>(ground[0]), static_cast<int32_t>(ground[1]));
		}
	}
	return gQueryDown(control, x, z, keys);
}

bool __fastcall NB_QueryMouseMove(void* control, void*, int32_t x, int32_t z, uint32_t keys)
{
	const bool r = gQueryMove(control, x, z, keys);
	if (gClickable && (gQuadCount > 0 || gHover >= 0)) {
		const int32_t t = gQuadCount > 0 && !gOff ? HitTest(x, z, nullptr, nullptr) : -1;
		SetHover(ControlView(control), t >= 0 ? t : -1);
	}
	return r;
}

bool __fastcall NB_QueryMouseExit(void* control, void*)
{
	if (gHover >= 0) { SetHover(ControlView(control), -1); }
	return gQueryExit(control);
}

bool HookQueryTool()
{
	uintptr_t* vtable = reinterpret_cast<uintptr_t*>(kQueryVtable);
	for (int i = 0; i < 3; ++i) {
		if (vtable[kQuerySlots[i]] != kQuerySlotTargets[i]) {
			Log("Neighbors: unexpected query tool (slot %d = 0x%08X): neighbors not clickable.", kQuerySlots[i], vtable[kQuerySlots[i]]);
			return false;
		}
	}
	DWORD old = 0, ignored = 0;
	if (!VirtualProtect(vtable + kQuerySlots[0], sizeof(uintptr_t) * 8, PAGE_EXECUTE_READWRITE, &old)) { return false; }
	gQueryDown = reinterpret_cast<QueryMouseFn>(vtable[kQuerySlots[0]]);
	gQueryMove = reinterpret_cast<QueryMouseFn>(vtable[kQuerySlots[1]]);
	gQueryExit = reinterpret_cast<QueryExitFn>(vtable[kQuerySlots[2]]);
	vtable[kQuerySlots[0]] = reinterpret_cast<uintptr_t>(&NB_QueryMouseDownL);
	vtable[kQuerySlots[1]] = reinterpret_cast<uintptr_t>(&NB_QueryMouseMove);
	vtable[kQuerySlots[2]] = reinterpret_cast<uintptr_t>(&NB_QueryMouseExit);
	VirtualProtect(vtable + kQuerySlots[0], sizeof(uintptr_t) * 8, old, &ignored);
	return true;
}


// ---- 0.9.15: camera kept near the city at zooms 4 and 5 (rotation 0; test18: every rotation that has maps) ----
// The game only refuses targets beyond 100 km: at zooms 4 and 5 the camera scrolls far into the void, and the neighbours
// would need many tiles. Every move of the target goes through cSC4CameraControl::JumpTo(const float pos[3]) (0x7CD810,
// thiscall, returns bool, ret 4; target at camera +0x44 / +0x48 / +0x4C). There the requested target is held so that the
// screen never shows more than the limits beyond the city outline (at the usual land altitude), side by side (0.9.18;
// 0.9.15-0.9.17: a % of the screen). Same picture grid as the neighbours.
void ReloadZoom4Ring();
void FreeQuadsOfZoom(int32_t zoom);
struct SavedOpen { bool ok; Map maps[16]; int32_t mapCount; City open; City* cities; int32_t count; char choice[64]; int32_t altitude; bool halfPixel; int32_t distance, terrain; };
SavedOpen gSaved = {};
bool HasMap(int32_t zoom)
{
	for (int32_t m = 0; m < gSaved.mapCount; ++m) { if (gSaved.maps[m].rotation == gRotation && gSaved.maps[m].zoom - 1 == zoom) { return true; } }
	return false;
}
const uintptr_t kCameraJumpTo = 0x7CD810;
const uint8_t kJumpToPrologue[7] = { 0x57, 0x8B, 0xF9, 0x8B, 0x4C, 0x24, 0x08 };
typedef bool (__thiscall* JumpToFn)(void* camera, const float* pos);
JumpToFn gJumpToOriginal = nullptr;
uint32_t gCamZooms = (1u << 3) | (1u << 4) | (1u << 5);  // zoom indices held (zooms 4, 5, 6)
// 0.9.18: per zoom index, how far the screen may show beyond the city outline: left, up, right, down (screen pixels)
int32_t gCamLimit[6][4] = { { 0 }, { 0 }, { 0 }, { 512, 512, 512, 512 }, { 1024, 1024, 1024, 1024 }, { 2048, 2048, 2048, 2048 } };
bool gCamFallbackLogged[6];
int32_t gCamLimitBySize[3][3][4];  // 0.9.19: zooms 4-6 x small / medium / large city x left, up, right, down
int32_t SizeIndex(int32_t size) { return size >= 4 ? 2 : (size == 2 ? 1 : 0); }
const char* const kSizeNames[3] = { "small", "medium", "large" };
bool gCamCity = false;                        // a city is open: gCamOpen / gCamTerrain valid
City gCamOpen;
int32_t gCamTerrain = 250;
struct CamStats { int32_t moves, held, pulled; float farthest; };  // farthest: screen centre beyond the outline (screen px)
CamStats gCamStats[6];

int32_t ScreenWidth() { const uint8_t* w = *reinterpret_cast<const uint8_t* const*>(kViewGlobal); return w ? *reinterpret_cast<const int32_t*>(w + 0x28) : 0; }
int32_t ScreenHeight() { const uint8_t* w = *reinterpret_cast<const uint8_t* const*>(kViewGlobal); return w ? *reinterpret_cast<const int32_t*>(w + 0x2C) : 0; }

// Convex hull (counter-clockwise in screen coordinates, y down) of n points; returns the count (in place).
int32_t ConvexHull(float* x, float* y, int32_t n)
{
	for (int32_t i = 1; i < n; ++i) {  // sort by x, then y
		const float kx = x[i], ky = y[i];
		int32_t j = i - 1;
		while (j >= 0 && (x[j] > kx || (x[j] == kx && y[j] > ky))) { x[j + 1] = x[j]; y[j + 1] = y[j]; --j; }
		x[j + 1] = kx; y[j + 1] = ky;
	}
	float hx[330], hy[330];  // the stack can hold up to 2n points (n <= 160)
	if (n > 160) { n = 160; }
	int32_t k = 0;
	auto cross = [&](int32_t a, int32_t b, float px, float py) { return (hx[b] - hx[a]) * (py - hy[a]) - (hy[b] - hy[a]) * (px - hx[a]); };
	for (int32_t i = 0; i < n; ++i) {
		while (k >= 2 && cross(k - 2, k - 1, x[i], y[i]) <= 0) { --k; }
		hx[k] = x[i]; hy[k] = y[i]; ++k;
	}
	for (int32_t i = n - 2, t = k + 1; i >= 0; --i) {
		while (k >= t && cross(k - 2, k - 1, x[i], y[i]) <= 0) { --k; }
		hx[k] = x[i]; hy[k] = y[i]; ++k;
	}
	--k;  // the last point repeats the first
	for (int32_t i = 0; i < k; ++i) { x[i] = hx[i]; y[i] = hy[i]; }
	return k;
}

// Nearest point of the convex polygon (px, py, n) to (cx, cy); false if (cx, cy) is inside. *distance: how far outside.
bool NearestOnPolygon(const float* px, const float* py, int32_t n, float cx, float cy, float& ox, float& oy, float& distance)
{
	bool anyPositive = false, anyNegative = false;
	float best = 1e30f;
	for (int32_t i = 0; i < n; ++i) {
		const int32_t j = (i + 1) % n;
		const float ex = px[j] - px[i], ey = py[j] - py[i];
		const float cr = ex * (cy - py[i]) - ey * (cx - px[i]);
		if (cr > 0) { anyPositive = true; }
		if (cr < 0) { anyNegative = true; }
		const float len2 = ex * ex + ey * ey;
		float t = len2 > 0 ? ((cx - px[i]) * ex + (cy - py[i]) * ey) / len2 : 0.0f;
		t = t < 0 ? 0 : (t > 1 ? 1 : t);
		const float qx = px[i] + t * ex, qy = py[i] + t * ey;
		const float d2 = (cx - qx) * (cx - qx) + (cy - qy) * (cy - qy);
		if (d2 < best) { best = d2; ox = qx; oy = qy; }
	}
	const bool inside = !(anyPositive && anyNegative);
	distance = inside ? 0.0f : Sqrt(best);
	return !inside;
}

// City outline at the land altitude, in screen pixels of zoom index `zoom` (test18: of view rotation `rotation`).
void CityOutline(int32_t zoom, int32_t rotation, float* px, float* py)
{
	const Grid g = MakeGrid(zoom, 100, gCamOpen, gCamTerrain, false, rotation);
	const float w = static_cast<float>(gCamOpen.size) * 1024.0f;
	const float cx[4] = { 0.0f, w, w, 0.0f }, cz[4] = { 0.0f, 0.0f, w, w };
	for (int i = 0; i < 4; ++i) { WorldToPixel(g, cx[i], cz[i], px[i], py[i]); }
}

// Keeps the side of the line n.p <= d of the convex polygon (x, y, n) (at most 64 points out).
int32_t ClipHalfPlane(const float* x, const float* y, int32_t n, float nx, float ny, float d, float* ox, float* oy)
{
	int32_t m = 0;
	for (int32_t i = 0; i < n && m < 62; ++i) {
		const int32_t j = (i + 1) % n;
		const float vi = nx * x[i] + ny * y[i] - d, vj = nx * x[j] + ny * y[j] - d;
		if (vi <= 0) { ox[m] = x[i]; oy[m] = y[i]; ++m; }
		if ((vi < 0 && vj > 0) || (vi > 0 && vj < 0)) {
			const float t = vi / (vi - vj);
			ox[m] = x[i] + t * (x[j] - x[i]); oy[m] = y[i] + t * (y[j] - y[i]); ++m;
		}
	}
	return m;
}

float PolygonArea(const float* x, const float* y, int32_t n)
{
	float a = 0;
	for (int32_t i = 0; i < n; ++i) { const int32_t j = (i + 1) % n; a += x[i] * y[j] - x[j] * y[i]; }
	return a < 0 ? -a * 0.5f : a * 0.5f;
}

// Moves (qx, qy) by `step` towards the centre of the polygon (so that the next small move does not start on the edge).
void StepInside(const float* x, const float* y, int32_t n, float& qx, float& qy, float step)
{
	float mx = 0, my = 0;
	for (int32_t i = 0; i < n; ++i) { mx += x[i] / static_cast<float>(n); my += y[i] / static_cast<float>(n); }
	const float dx = mx - qx, dy = my - qy, dl = Sqrt(dx * dx + dy * dy);
	if (dl > step * 2.0f) { qx += dx / dl * step; qy += dy / dl * step; }
	else if (dl > 0.0f) { qx += dx * 0.5f; qy += dy * 0.5f; }
}

// 0.9.18: the screen centres allowed at zoom index `zoom` (screen pixels of that zoom, our picture grid), as a convex
// polygon. The screen rectangle must stay within the city outline widened by the limits of each side: for every
// direction n among the outline's edges and the screen axes, n.(centre) <= h_city(n) + h_limits(n) - h_screen(n).
// If the limits leave no room (city narrower or lower than the screen with these limits), the screen is first centred
// on that axis, then shrunk until a place is found: the camera is never stuck. Returns the count (0: none).
int32_t AllowedCentres(int32_t zoom, int32_t rotation, float* px, float* py, int32_t* fallbackOut = nullptr)
{
	// 1.1.0: zoom 3 (index 2): the screen stays within the band of neighbours kept (gBand3 city tiles beyond the city,
	// rounded corners, drawn here as a 12-point polygon inside it), instead of the outline widened by limits in pixels
	const bool band = zoom == 2 && gBand3 > 0;
	float ox[12], oy[12];
	int32_t on = 4;
	if (band) {
		const Grid g = MakeGrid(zoom, 100, gCamOpen, gCamTerrain, false, rotation);
		const float w = static_cast<float>(gCamOpen.size) * 1024.0f, r = static_cast<float>(gBand3) * 16.0f, k = r * 0.70710678f;
		const float gx[12] = { -r, -k, 0, w, w + k, w + r, w + r, w + k, w, 0, -k, -r };
		const float gz[12] = { 0, -k, -r, -r, -k, 0, w, w + k, w + r, w + r, w + k, w };
		for (int i = 0; i < 12; ++i) { WorldToPixel(g, gx[i], gz[i], ox[i], oy[i]); }
		on = 12;
	}
	else { CityOutline(zoom, rotation, ox, oy); }
	const int32_t* lim = gCamLimit[zoom];
	const float mL = band ? 0.0f : static_cast<float>(lim[0]), mU = band ? 0.0f : static_cast<float>(lim[1]);
	const float mR = band ? 0.0f : static_cast<float>(lim[2]), mD = band ? 0.0f : static_cast<float>(lim[3]);
	float cx = 0, cy = 0, minX = ox[0], maxX = ox[0], minY = oy[0], maxY = oy[0];
	for (int i = 0; i < on; ++i) {
		cx += ox[i] / static_cast<float>(on); cy += oy[i] / static_cast<float>(on);
		if (ox[i] < minX) { minX = ox[i]; } if (ox[i] > maxX) { maxX = ox[i]; }
		if (oy[i] < minY) { minY = oy[i]; } if (oy[i] > maxY) { maxY = oy[i]; }
	}
	float hn[16][3];
	for (int i = 0; i < on; ++i) {
		const int j = (i + 1) % on;
		float nx = oy[j] - oy[i], ny = ox[i] - ox[j], d = nx * ox[i] + ny * oy[i];
		if (nx * cx + ny * cy > d) { nx = -nx; ny = -ny; d = -d; }
		hn[i][0] = nx; hn[i][1] = ny; hn[i][2] = d;
	}
	const float axes[4][3] = { { 1, 0, maxX }, { -1, 0, -minX }, { 0, 1, maxY }, { 0, -1, -minY } };
	for (int i = 0; i < 4; ++i) { hn[on + i][0] = axes[i][0]; hn[on + i][1] = axes[i][1]; hn[on + i][2] = axes[i][2]; }
	const int32_t planes = on + 4;
	float w = static_cast<float>(ScreenWidth()), h = static_cast<float>(ScreenHeight());
	if (w < 0) { w = 0; }
	if (h < 0) { h = 0; }
	for (int32_t attempt = 0; attempt < 40; ++attempt) {
		float ax[64], ay[64], bx[64], by[64];
		const float big = 1e6f;
		ax[0] = cx - big; ay[0] = cy - big; ax[1] = cx + big; ay[1] = cy - big; ax[2] = cx + big; ay[2] = cy + big; ax[3] = cx - big; ay[3] = cy + big;
		int32_t n = 4;
		for (int i = 0; i < planes && n >= 3; ++i) {
			const float nx = hn[i][0], ny = hn[i][1];
			const float hLimits = (nx > 0 ? nx * mR : -nx * mL) + (ny > 0 ? ny * mD : -ny * mU);
			const float hScreen = (nx < 0 ? -nx : nx) * w * 0.5f + (ny < 0 ? -ny : ny) * h * 0.5f;
			n = ClipHalfPlane(ax, ay, n, nx, ny, hn[i][2] + hLimits - hScreen, bx, by);
			for (int32_t k = 0; k < n; ++k) { ax[k] = bx[k]; ay[k] = by[k]; }
		}
		if (n >= 3 && PolygonArea(ax, ay, n) > 0.01f) {
			for (int32_t k = 0; k < n; ++k) { px[k] = ax[k]; py[k] = ay[k]; }
			if (fallbackOut) { *fallbackOut = attempt; }
			return n;
		}
		if (attempt == 0) {	// centred on the axis where the screen cannot fit
			const float roomX = (maxX + mR) - (minX - mL) - 2.0f, roomY = (maxY + mD) - (minY - mU) - 2.0f;
			if (w > roomX) { w = roomX > 0 ? roomX : 0; }
			if (h > roomY) { h = roomY > 0 ? roomY : 0; }
		}
		else { w *= 0.85f; h *= 0.85f; }
	}
	// nothing: a tiny square on the city centre
	px[0] = cx - 0.5f; py[0] = cy - 0.5f; px[1] = cx + 0.5f; py[1] = cy - 0.5f; px[2] = cx + 0.5f; py[2] = cy + 0.5f; px[3] = cx - 0.5f; py[3] = cy + 0.5f;
	if (fallbackOut) { *fallbackOut = 40; }
	return 4;
}

// Logs once per city and zoom that the limits leave no room for the whole screen.
void NoteFallback(int32_t zoom, int32_t fallback)
{
	if (fallback == 0 || zoom < 0 || zoom > 5 || gCamFallbackLogged[zoom]) { return; }
	gCamFallbackLogged[zoom] = true;
	if (zoom == 2 && gBand3 > 0) {
		Log("Camera at zoom 3: the screen is larger than the neighbors kept (%d m beyond the city): it is kept centred on the city where it cannot fit.", gBand3 * 16);
		return;
	}
	Log("Camera at zoom %d: with these limits the screen does not fit in the city (%d / %d / %d / %d px): it is kept centred on the city where it cannot fit.",
		zoom + 1, gCamLimit[zoom][0], gCamLimit[zoom][1], gCamLimit[zoom][2], gCamLimit[zoom][3]);
}

// Requested target pos -> held target out. Returns true if it had to be held. *beyond: screen centre outside the outline.
bool HoldTarget(int32_t zoom, int32_t rotation, const float* pos, float* out, float* beyond)
{
	const Grid gt = MakeGrid(zoom, 100, gCamOpen, static_cast<int32_t>(pos[1] + (pos[1] >= 0 ? 0.5f : -0.5f)), false, rotation);
	float cx, cy;
	WorldToPixel(gt, pos[0], pos[2], cx, cy);
	float ox[32], oy[32];
	CityOutline(zoom, rotation, ox, oy);
	float qx, qy, d;
	NearestOnPolygon(ox, oy, 4, cx, cy, qx, qy, d);
	*beyond = d;
	if (!(gCamZooms & (1u << zoom))) { return false; }
	float hx[64], hy[64];
	int32_t fallback = 0;
	const int32_t n = AllowedCentres(zoom, rotation, hx, hy, &fallback);
	NoteFallback(zoom, fallback);
	if (n < 3 || !NearestOnPolygon(hx, hy, n, cx, cy, qx, qy, d)) { return false; }
	StepInside(hx, hy, n, qx, qy, 0.25f);
	Vertex v;
	PixelToWorld(gt, qx, qy, v);
	out[0] = v.x;
	out[1] = pos[1];
	out[2] = v.z;
	return true;
}

bool __fastcall NB_JumpToDetour(void* camera, void* /*edx*/, const float* pos)
{
	const int32_t wd = Watchdog::Enter(Watchdog::kJumpTo);
	float held[3];
	const uint8_t* control = gRenderer ? *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(gRenderer) + kRendererCameraControl) : nullptr;
	if (!gOff && gCamCity && gThumbnailDepth == 0 && pos && camera && camera == control) {
		const int32_t zoom = *reinterpret_cast<const int32_t*>(control + 0x108), rotation = *reinterpret_cast<const int32_t*>(control + 0x10C);
		const bool finite = pos[0] == pos[0] && pos[1] == pos[1] && pos[2] == pos[2] && pos[0] > -1e5f && pos[0] < 1e5f && pos[2] > -1e5f && pos[2] < 1e5f;
		if (zoom >= 0 && zoom < 6 && RotationHeld(rotation) && finite && gCamOpen.size > 0) {	// test18: the rotations with maps
			CamStats& st = gCamStats[zoom];
			++st.moves;
			float beyond = 0;
			const float asked[2] = { pos[0], pos[2] };
			if (HoldTarget(zoom, rotation, pos, held, &beyond)) { ++st.held; pos = held; }
			if (beyond > st.farthest) { st.farthest = beyond; }
			const float got[2] = { pos[0], pos[2] };
			Watchdog::Trace('J', zoom, asked, asked, got);
		}
	}
	const bool r = gJumpToOriginal(camera, pos);
	Watchdog::Leave(wd);
	return r;
}

// 0.9.15b: scrolling. cSC4CameraControl scrolls in 0x7CD330: target -> camera plane (0x7CBCE0, screen pixels from a
// fixed origin), + move, limited by 0x7CC650 against the polygon of the list camera+0x14C / +0x150 (8-byte points,
// active if the byte +0x148 is set), plane -> target. The game's polygon is the map widened by margins (too far, mostly
// upwards). At zooms 4 and 5 (rotation 0), our polygon replaces it during the call: the same rule as above, built in
// screen pixels with our grid, each corner taken to the world (land altitude) and to the plane by the game's own
// 0x7CBCE0, and turned like the game's. A camera already outside our polygon (zoomed in from a wider zoom near or past
// the edge) is brought back at its first move to the nearest point of the limit (0.9.17; 0.9.16 left it the game's
// limit, and it could go very far): never stuck, never further away.
const uintptr_t kCameraClip = 0x7CC650;     // thiscall(const float from[2], const float to[2], float out[2]), ret 0xC
const uint8_t kClipPrologue[6] = { 0x8A, 0x81, 0x48, 0x01, 0x00, 0x00 };
const uintptr_t kCameraToPlane = 0x7CBCE0;  // thiscall(const float world[3], float out[2]), ret 8
typedef void (__thiscall* ClipFn)(void* camera, const float* from, const float* to, float* out);
typedef void (__thiscall* ToPlaneFn)(void* camera, const float* world, float* out);
ClipFn gClipOriginal = nullptr;
float gClipPolygon[64][2];
bool gClipLogged = false;

float SignedArea(const float (*pts)[2], int32_t n)
{
	float a = 0;
	for (int32_t i = 0; i < n; ++i) { const int32_t j = (i + 1) % n; a += pts[i][0] * pts[j][1] - pts[j][0] * pts[i][1]; }
	return a * 0.5f;
}

// Our polygon in the camera plane (count, 0 if none); *unitsPerPixel: plane units per screen pixel (for the log).
int32_t BuildPlanePolygon(uint8_t* camera, int32_t zoom, int32_t rotation, float (*out)[2], float* unitsPerPixel)
{
	float hx[64], hy[64];
	int32_t fallback = 0;
	const int32_t n = AllowedCentres(zoom, rotation, hx, hy, &fallback);
	NoteFallback(zoom, fallback);
	if (n < 3) { return 0; }
	const Grid g = MakeGrid(zoom, 100, gCamOpen, gCamTerrain, false, rotation);
	const ToPlaneFn toPlane = GameFn<ToPlaneFn>(kCameraToPlane);
	for (int32_t i = 0; i < n; ++i) {
		Vertex v;
		PixelToWorld(g, hx[i], hy[i], v);
		const float world[3] = { v.x, static_cast<float>(gCamTerrain), v.z };
		toPlane(camera, world, out[i]);
	}
	// scale check on the first hull edge: plane units per screen pixel
	const float dpx = hx[1] - hx[0], dpy = hy[1] - hy[0], dux = out[1][0] - out[0][0], duy = out[1][1] - out[0][1];
	const float lp = Sqrt(dpx * dpx + dpy * dpy);
	*unitsPerPixel = lp > 0.01f ? Sqrt(dux * dux + duy * duy) / lp : 0.0f;
	// same turning direction as the game's polygon
	const float* game = *reinterpret_cast<float* const*>(camera + 0x14C);
	const float* gameEnd = *reinterpret_cast<float* const*>(camera + 0x150);
	const int32_t gameCount = static_cast<int32_t>((gameEnd - game) / 2);
	if (gameCount >= 3 && (SignedArea(reinterpret_cast<const float (*)[2]>(game), gameCount) > 0) != (SignedArea(out, n) > 0)) {
		for (int32_t i = 0, j = n - 1; i < j; ++i, --j) {
			const float t0 = out[i][0], t1 = out[i][1];
			out[i][0] = out[j][0]; out[i][1] = out[j][1];
			out[j][0] = t0; out[j][1] = t1;
		}
	}
	return n;
}

void ClipBody(uint8_t* camera, const float* from, const float* to, float* out);
void __fastcall NB_ClipDetour(uint8_t* camera, void* /*edx*/, const float* from, const float* to, float* out)
{
	const int32_t wd = Watchdog::Enter(Watchdog::kScrollLimit);
	ClipBody(camera, from, to, out);
	if (from && to && out) { Watchdog::Trace('S', camera ? *reinterpret_cast<const int32_t*>(camera + 0x108) : -1, from, to, out); }
	Watchdog::Leave(wd);
}

void ClipBody(uint8_t* camera, const float* from, const float* to, float* out)
{
	const uint8_t* control = gRenderer ? *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(gRenderer) + kRendererCameraControl) : nullptr;
	const bool finite = from && to && from[0] == from[0] && from[1] == from[1] && to[0] == to[0] && to[1] == to[1]
		&& from[0] > -1e7f && from[0] < 1e7f && from[1] > -1e7f && from[1] < 1e7f && to[0] > -1e7f && to[0] < 1e7f && to[1] > -1e7f && to[1] < 1e7f;
	if (!gOff && gCamCity && gThumbnailDepth == 0 && camera && camera == control && finite && out && camera[0x148] != 0
		&& *reinterpret_cast<void* const*>(camera + 0x14C) != *reinterpret_cast<void* const*>(camera + 0x150)) {
		const int32_t zoom = *reinterpret_cast<const int32_t*>(camera + 0x108), rotation = *reinterpret_cast<const int32_t*>(camera + 0x10C);
		if ((zoom >= 3 || (zoom == 2 && (gCamZooms & (1u << 2)))) && zoom <= 5 && RotationHeld(rotation) && gCamOpen.size > 0) {	// test18: the rotations with maps; 1.1.0: zoom 3
			CamStats& st = gCamStats[zoom];
			++st.moves;
			float unitsPerPixel = 0;
			const int32_t n = BuildPlanePolygon(camera, zoom, rotation, gClipPolygon, &unitsPerPixel);
			if (!gClipLogged && n >= 3) {
				gClipLogged = true;
				Log("Camera: scrolling at zoom %d held by CityScope (%d-point limit, %d.%03d plane unit(s) per screen pixel).", zoom + 1, n,
					Milli(unitsPerPixel) / 1000, Milli(unitsPerPixel) % 1000);
			}
			float qx = 0, qy = 0, outside = 0;
			float px[64], py[64];
			for (int32_t i = 0; i < n; ++i) { px[i] = gClipPolygon[i][0]; py[i] = gClipPolygon[i][1]; }
			const bool inside = n >= 3 && !NearestOnPolygon(px, py, n, from[0], from[1], qx, qy, outside);
			if ((gCamZooms & (1u << zoom)) && n >= 3 && !inside) {
				// outside our limit: the requested point if it is inside, else the nearest point of the limit (a hair inside)
				float tx = 0, ty = 0, d = 0;
				if (NearestOnPolygon(px, py, n, to[0], to[1], tx, ty, d)) {
					float cx = 0, cy = 0;
					for (int32_t i = 0; i < n; ++i) { cx += px[i] / static_cast<float>(n); cy += py[i] / static_cast<float>(n); }
					const float dx = cx - tx, dy = cy - ty, dl = Sqrt(dx * dx + dy * dy);
					const float hair = unitsPerPixel > 0 ? unitsPerPixel * 0.5f : 0.1f;
					if (dl > hair) { tx += dx / dl * hair; ty += dy / dl * hair; }
					out[0] = tx; out[1] = ty;
				}
				else { out[0] = to[0]; out[1] = to[1]; }
				++st.pulled;
			}
			else if ((gCamZooms & (1u << zoom)) && inside) {
				void** list = reinterpret_cast<void**>(camera + 0x14C);
				void* const savedBegin = list[0];
				void* const savedEnd = list[1];
				list[0] = gClipPolygon;
				list[1] = gClipPolygon + n;
				gClipOriginal(camera, from, to, out);
				list[0] = savedBegin;
				list[1] = savedEnd;
				if (out[0] != to[0] || out[1] != to[1]) { ++st.held; }
			}
			else { gClipOriginal(camera, from, to, out); }
			// how far the requested point is beyond the city outline (plane units -> screen pixels)
			float ox[32], oy[32];
			CityOutline(zoom, rotation, ox, oy);
			for (int i = 0; i < 4; ++i) {	// outline into the plane, like the polygon
				Vertex v;
				PixelToWorld(MakeGrid(zoom, 100, gCamOpen, gCamTerrain, false, rotation), ox[i], oy[i], v);
				const float world[3] = { v.x, static_cast<float>(gCamTerrain), v.z };
				float pl[2];
				GameFn<ToPlaneFn>(kCameraToPlane)(camera, world, pl);
				ox[i] = pl[0]; oy[i] = pl[1];
			}
			float beyond = 0;
			NearestOnPolygon(ox, oy, 4, to[0], to[1], qx, qy, beyond);
			if (unitsPerPixel > 0.0001f) { beyond /= unitsPerPixel; }
			if (beyond > st.farthest) { st.farthest = beyond; }
			return;
		}
	}
	gClipOriginal(camera, from, to, out);
}

}  // namespace

void SetSharp(bool sharp) { gSharp = sharp; }
void SetZoom45(int32_t tiles, bool zoom5FromZoom4) { gTiles45 = tiles; gZoom5 = zoom5FromZoom4; }
void SetCameraLimit(uint32_t zoomIndexMask, const int32_t limits[3][3][4])
{
	// 0.9.24: also called by "CityScope reload": after Install, only if the camera detours were put at start-up
	gCamZooms = (gInstalled && !gJumpToOriginal) ? 0u : ((zoomIndexMask & 0x38u) | (gBand3 > 0 ? 0x4u : 0u));
	for (int z = 0; z < 3; ++z) {
		for (int k = 0; k < 3; ++k) { for (int i = 0; i < 4; ++i) { gCamLimitBySize[z][k][i] = limits[z][k][i]; } }
		for (int i = 0; i < 4; ++i) { gCamLimit[3 + z][i] = limits[z][1][i]; }
	}
}

int32_t OpenCitySize() { return gCamCity ? gCamOpen.size : 0; }

// 1.1.0
void SetZoom3Band(int32_t tiles)
{
	gBand3 = tiles > 0 ? tiles : 0;
	if (gBand3 > 0 && !(gInstalled && !gJumpToOriginal)) { gCamZooms |= 1u << 2; }
	else { gCamZooms &= ~(1u << 2); }
}
void SetMemory(int32_t floorMB, bool shownZoomOnly) { gMemFloorMB = floorMB > 0 ? floorMB : 0; gShownOnly = shownZoomOnly; }
void SetHazeStrength(int32_t strength) { gHaze = strength < 0 ? 0 : (strength > 100 ? 100 : strength); }
void SetTextures(bool dxt, bool allCores) { gDxtWanted = dxt; gLendCores = allCores; }
bool SetHaze(bool on)
{
	if (gHazeOn == on) { return false; }
	gHazeOn = on;
	if (!gInstalled || !gSaved.ok || !gCamCity || !gRenderer) { return false; }  // the next city opens with it
	// the pictures loaded again with (without) the haze: the zoom on screen first (if all zooms are kept: the others after)
	if (gCursorView) { ShowCursorText(gCursorView, -1); }
	FreeQuads();
	gPendingZooms = 0;
	for (int32_t m = 0; m < gSaved.mapCount; ++m) {
		const int32_t z = gSaved.maps[m].zoom - 1;
		if (gSaved.maps[m].rotation == gRotation && z >= 0 && z < 6) { gPendingZooms |= 1u << z; }
	}
	StrCopy(gReloadWhy, sizeof(gReloadWhy), on ? " (haze on)" : " (haze off)");
	gRotationStart = GetTickCount();
	gRotationMs = 0;
	gRotationTiles = 0;
	gLastZoomLogged = gLastRotationLogged = -100;
	VSlot<RendererVoidFn>(gRenderer, kSlotForceFullRedraw)(gRenderer);
	return true;
}
bool HazeOn() { return gHazeOn; }
bool CameraHooked() { return gJumpToOriginal != nullptr; }
bool MouseHooked() { return gQueryDown != nullptr; }

void SetActive(bool on)
{
	gOff = !on;
	if (gOff && gHover >= 0) { SetHover(nullptr, -1); }
	if (gRenderer) { VSlot<RendererVoidFn>(gRenderer, kSlotForceFullRedraw)(gRenderer); }
}

bool IsActive() { return !gOff; }

bool SetCameraLimitLive(int32_t zoomIndex, const int32_t limits[4], int32_t jumpSide)
{
	if (zoomIndex < 3 || zoomIndex > 5) { return false; }
	for (int i = 0; i < 4; ++i) { gCamLimit[zoomIndex][i] = limits[i]; }
	if (gCamCity) { for (int i = 0; i < 4; ++i) { gCamLimitBySize[zoomIndex - 3][SizeIndex(gCamOpen.size)][i] = limits[i]; } }
	gCamFallbackLogged[zoomIndex] = false;
	ReloadZoom4Ring();  // 0.9.19: the tiles follow the new limits at once
	if (jumpSide < 0 || jumpSide > 3 || !gCamCity || !gRenderer || !gJumpToOriginal || !(gCamZooms & (1u << zoomIndex)) || gCamOpen.size <= 0) { return false; }
	uint8_t* control = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(gRenderer) + kRendererCameraControl);
	const int32_t rotation = control ? *reinterpret_cast<const int32_t*>(control + 0x10C) : -1;
	if (!control || *reinterpret_cast<const int32_t*>(control + 0x108) != zoomIndex || !RotationHeld(rotation)) { return false; }
	const float pos[3] = { *reinterpret_cast<const float*>(control + 0x44), *reinterpret_cast<const float*>(control + 0x48), *reinterpret_cast<const float*>(control + 0x4C) };
	const Grid gt = MakeGrid(zoomIndex, 100, gCamOpen, static_cast<int32_t>(pos[1] + (pos[1] >= 0 ? 0.5f : -0.5f)), false, rotation);
	float cx, cy;
	WorldToPixel(gt, pos[0], pos[2], cx, cy);
	float hx[64], hy[64];
	int32_t fallback = 0;
	const int32_t n = AllowedCentres(zoomIndex, rotation, hx, hy, &fallback);
	NoteFallback(zoomIndex, fallback);
	if (n < 3) { return false; }
	// along the screen axis of that side, from the current centre (kept inside the polygon's extent across)
	const bool across = jumpSide == 0 || jumpSide == 2;  // left / right: horizontal move
	float lo = 1e30f, hi = -1e30f;
	for (int32_t i = 0; i < n; ++i) {
		const float a = across ? hy[i] : hx[i];
		if (a < lo) { lo = a; } if (a > hi) { hi = a; }
	}
	float line = across ? cy : cx;
	const float pad = (hi - lo) > 2.0f ? 0.5f : (hi - lo) * 0.25f;
	if (line < lo + pad) { line = lo + pad; }
	if (line > hi - pad) { line = hi - pad; }
	float first = 1e30f, last = -1e30f;
	for (int32_t i = 0; i < n; ++i) {
		const int32_t j = (i + 1) % n;
		const float ai = across ? hy[i] : hx[i], aj = across ? hy[j] : hx[j];
		const float bi = across ? hx[i] : hy[i], bj = across ? hx[j] : hy[j];
		if ((ai <= line && aj >= line) || (aj <= line && ai >= line)) {
			const float b = (aj != ai) ? bi + (line - ai) / (aj - ai) * (bj - bi) : (bi < bj ? bi : bj);
			const float b2 = (aj != ai) ? b : (bi > bj ? bi : bj);
			if (b < first) { first = b; } if (b2 > last) { last = b2; }
		}
	}
	if (first > last) { return false; }
	const float hair = (last - first) > 1.0f ? 0.25f : 0.0f;
	const float along = (jumpSide == 0 || jumpSide == 1) ? first + hair : last - hair;
	const float qx = across ? along : line, qy = across ? line : along;
	Vertex v;
	PixelToWorld(gt, qx, qy, v);
	const float target[3] = { v.x, pos[1], v.z };
	gJumpToOriginal(control, target);
	return true;
}

void ConfigureMouse(bool clickable, const float overlay[3], StringFactory makeString, ClickHandler onClick)
{
	gOnClick = onClick;
	gClickable = clickable;
	for (int i = 0; i < 3; ++i) { gHoverColour[i] = overlay[i]; }
	gMakeString = makeString;
}

bool Install()
{
	for (int i = 0; i < 3; ++i) {
		const int slots[3] = { kSlotSet3DCameraView, kSlotAddViewObject, kSlotRemoveViewObject };
		if (reinterpret_cast<const uintptr_t*>(kRendererVtable)[slots[i]] != kSlotTargets[i]) {
			Log("Neighbors: unexpected renderer table (slot %d): disabled.", slots[i]);
			return false;
		}
	}
	void* trampoline = nullptr;
	if (!InstallEntryHook(kThumbnailFunction, reinterpret_cast<void*>(&NB_ThumbnailDetour), &trampoline)) {
		Log("Neighbors: cannot protect the game thumbnails: disabled.");
		return false;
	}
	gThumbnailOriginal = reinterpret_cast<ThumbnailFn>(trampoline);
	gQuads = static_cast<Quad*>(MemAlloc(sizeof(Quad) * kMaxQuads));
	if (!gQuads) { return false; }
	gObjects[0] = new (sObjectStorage[0]) ViewObject(false);
	gObjects[1] = new (sObjectStorage[1]) ViewObject(true);
	gInstalled = true;
	if (gCamZooms) {	// 0.9.15: camera held near the city at zooms 4 and 5
		bool same = true;
		for (int i = 0; i < 7; ++i) { same &= reinterpret_cast<const uint8_t*>(kCameraJumpTo)[i] == kJumpToPrologue[i]; }
		void* jump = nullptr;
		if (same && InstallEntryHook(kCameraJumpTo, reinterpret_cast<void*>(&NB_JumpToDetour), &jump)) {
			gJumpToOriginal = reinterpret_cast<JumpToFn>(jump);
			Log("Camera: held near the city at zoom(s)%s%s%s%s (limits beyond the city outline, side by side%s).", (gCamZooms & (1u << 2)) ? " 3" : "",
				(gCamZooms & (1u << 3)) ? " 4" : "", (gCamZooms & (1u << 4)) ? " 5" : "", (gCamZooms & (1u << 5)) ? " 6" : "",
				(gCamZooms & (1u << 2)) ? "; zoom 3: within the neighbors kept" : "");
		}
		else { Log("Camera: unexpected camera code (0x7CD810): not held."); gCamZooms = 0; }
		bool sameClip = gCamZooms != 0;
		for (int i = 0; i < 6 && sameClip; ++i) { sameClip = reinterpret_cast<const uint8_t*>(kCameraClip)[i] == kClipPrologue[i]; }
		void* clip = nullptr;
		if (sameClip && InstallEntryHook(kCameraClip, reinterpret_cast<void*>(&NB_ClipDetour), &clip)) { gClipOriginal = reinterpret_cast<ClipFn>(clip); }
		else if (gCamZooms) { Log("Camera: unexpected scrolling code (0x7CC650): scrolling not held."); }
	}
	if (gClickable) {
		if (HookQueryTool()) { Log("Neighbors: hover and click with the query tool."); }
		else { gClickable = false; }
	}
	return true;
}

namespace {
void OpenInternal(const Map* maps, int32_t mapCount, const City& open, const City* cities, int32_t count,
	const char* choice, int32_t altitude, bool halfPixel, int32_t distance, int32_t terrainAltitude, int32_t onlyZoom)
{
	const bool reload = onlyZoom >= 0;  // 0.9.19: only the quads of that zoom index, rebuilt (new camera limits; test19: or the
	                                    // view turned to another rotation, see FollowRotation)
	char rotationText[24] = "";  // test18: ", rotation 2" (named 1 to 4 as in the ini; nothing for the default view)
	if (gRotation != 0) { wsprintfA(rotationText, ", rotation %d", gRotation + 1); }
	if (!reload) {
	OnCityClosing();
	gCamOpen = open;
	gCamTerrain = terrainAltitude;
	memset(gCamFallbackLogged, 0, sizeof(gCamFallbackLogged));
	gClipLogged = false;
	memset(gCamStats, 0, sizeof(gCamStats));
	const int32_t sizeIndex = SizeIndex(open.size);
	for (int z = 0; z < 3; ++z) { for (int i = 0; i < 4; ++i) { gCamLimit[3 + z][i] = gCamLimitBySize[z][sizeIndex][i]; } }
	if (gCamZooms) {
		char z3[64] = "";
		if (gCamZooms & (1u << 2)) { wsprintfA(z3, "zoom 3 within the neighbors kept (%d m beyond the city), ", gBand3 * 16); }
		Log("Camera limits for this %s city (left / up / right / down px): %szoom 4 %d / %d / %d / %d, zoom 5 %d / %d / %d / %d, zoom 6 %d / %d / %d / %d.",
			kSizeNames[sizeIndex], z3, gCamLimit[3][0], gCamLimit[3][1], gCamLimit[3][2], gCamLimit[3][3], gCamLimit[4][0], gCamLimit[4][1], gCamLimit[4][2],
			gCamLimit[4][3], gCamLimit[5][0], gCamLimit[5][1], gCamLimit[5][2], gCamLimit[5][3]);
	}
	}
	void* renderer = *reinterpret_cast<void**>(kRendererGlobal);
	if (!renderer || *reinterpret_cast<uintptr_t*>(renderer) != kRendererVtable) {
		Log("Neighbors: renderer not found.");
		return;
	}

	// candidates: adjacent cities that have a picture in the map
	int32_t chosen[16];
	int32_t chosenCount = 0;
	int32_t forcedX = 0, forcedZ = 0;
	const bool all = StrEqualsNoCase(choice, "all");
	const bool forced = !all && ParseTwoInts(choice, &forcedX, &forcedZ, ' ');
	int32_t bestBack = -1, bestFront = -1, bestBackEdge = 0, bestFrontEdge = 0;
	for (int32_t i = 0; i < count && chosenCount < 16; ++i) {
		const City& c = cities[i];
		if (forced) {
			if (forcedX >= c.x && forcedX < c.x + c.size && forcedZ >= c.z && forcedZ < c.z + c.size && !(c.x == open.x && c.z == open.z)) {
				chosen[chosenCount++] = i;
			}
			continue;
		}
		if (!Touches(open, c)) { continue; }
		int32_t tiles = 0;
		for (int32_t m = 0; m < mapCount && tiles == 0; ++m) { if (maps[m].rotation == gRotation) { tiles = CountLayerTiles(maps[m].folder, c); } }
		if (tiles == 0) { if (!reload) { Log("  neighbor (%d, %d): not in the map yet.", c.x, c.z); } continue; }
		if (all) { chosen[chosenCount++] = i; continue; }
		const int32_t edge = SharedEdge(open, c);
		if (InFront(open, c)) { if (edge > bestFrontEdge) { bestFrontEdge = edge; bestFront = i; } }
		else if (edge > bestBackEdge) { bestBackEdge = edge; bestBack = i; }
	}
	if (!all && !forced) {
		if (bestBack >= 0) { chosen[chosenCount++] = bestBack; }
		else if (bestFront >= 0) { chosen[chosenCount++] = bestFront; }
	}
	if (chosenCount == 0) {
		Log("Neighbors: none to show (setting \"%s\").", choice);
		return;
	}

	// back to front, so that the neighbours overlap each other as on the map
	for (int32_t a = 1; a < chosenCount; ++a) {
		for (int32_t b = a; b > 0 && InFront(cities[chosen[b]], cities[chosen[b - 1]]); --b) {
			const int32_t t = chosen[b]; chosen[b] = chosen[b - 1]; chosen[b - 1] = t;
		}
	}
	// Cells of the region covered by a drawn city: a cliff is only cut where it falls on one of them.
	int32_t regionW = open.x + open.size, regionH = open.z + open.size;
	for (int32_t i = 0; i < count; ++i) {
		if (cities[i].x + cities[i].size > regionW) { regionW = cities[i].x + cities[i].size; }
		if (cities[i].z + cities[i].size > regionH) { regionH = cities[i].z + cities[i].size; }
	}
	uint8_t* occupied = nullptr;
	if (regionW > 0 && regionH > 0 && regionW <= 4096 && regionH <= 4096) {
		occupied = static_cast<uint8_t*>(MemAlloc(static_cast<size_t>(regionW) * regionH));
	}
	if (occupied) {
		for (int32_t i = 0; i < regionW * regionH; ++i) { occupied[i] = 0; }
		auto mark = [&](const City& c) {
			for (int32_t z = c.z; z < c.z + c.size; ++z) {
				for (int32_t x = c.x; x < c.x + c.size; ++x) {
					if (x >= 0 && z >= 0 && x < regionW && z < regionH) { occupied[z * regionW + x] = 1; }
				}
			}
		};
		// Only the cities actually drawn (and the open city) hide a cliff: in front of a city that is not shown,
		// the cliff stays, as on a border of the region.
		for (int32_t k = 0; k < chosenCount; ++k) { mark(cities[chosen[k]]); }
		mark(open);
	}
	gTargetCount = chosenCount;
	for (int32_t k = 0; k < chosenCount; ++k) {
		gTargets[k].c = cities[chosen[k]];
		StrCopy(gTargets[k].name, sizeof(gTargets[k].name), cities[chosen[k]].name);
	}
	int32_t backTiles = 0, frontTiles = 0;
	if (reload) { FreeQuadsOfZoom(onlyZoom); }
	// 1.1.0: only the zoom on screen at first (the others when the view changes zoom), if so set
	int32_t shownNow = -1;
	if (!reload && gShownOnly) {
		const uint8_t* camera = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(renderer) + kRendererCameraControl);
		if (camera) { shownNow = ShownZoom(*reinterpret_cast<const int32_t*>(camera + 0x108)); }
	}
	float towardsC = 0, towardsS = 0;
	YawCosSin(gRotation, towardsC, towardsS);  // the camera is towards (sin, cos) of the screen axis angle
	for (int32_t m = 0; m < mapCount; ++m) {
		const int32_t zoomIndex = maps[m].zoom - 1;
		if (maps[m].rotation != gRotation) { continue; }  // test18: one rotation loaded at a time
		if (reload && zoomIndex != onlyZoom) { continue; }
		if (shownNow >= 0 && zoomIndex != shownNow) { continue; }  // 1.1.0
		const Grid g = MakeGrid(zoomIndex, maps[m].resolution, open, altitude, halfPixel, gRotation);
		if (zoomIndex >= 0 && zoomIndex < 5) { gZoomGrid[zoomIndex] = g; gZoomGridSet[zoomIndex] = true; }
		Band band;
		band.on = distance > 0;
		band.towardsX = towardsS > 0 ? 1 : -1;
		band.towardsZ = towardsC > 0 ? 1 : -1;
		band.g = MakeGrid(zoomIndex, maps[m].resolution, open, terrainAltitude, halfPixel, gRotation);
		band.width = static_cast<float>(open.size) * 1024.0f;
		band.limit = static_cast<float>(distance) * 16.0f;
		band.occupied = occupied;
		band.occW = regionW;
		band.occH = regionH;
		band.openX = open.x;
		band.openZ = open.z;
		const bool band3 = zoomIndex == 2 && gBand3 > 0;  // 1.1.0: zoom 3 cut at gBand3 city tiles (unless NeighborDistance is shorter)
		if (band3 && (!band.on || distance > gBand3)) { band.on = true; band.limit = static_cast<float>(gBand3) * 16.0f; }
		int32_t mapBack = 0, mapFront = 0, mapRead = 0, mapListed = 0;
		// zoom 4 (and 5): only the tiles near the open city. Fixed: N tiles of 512 px. Auto (0.9.15): what the screen can
		// show with the camera held (centre at most (50 - K) % of the screen beyond the outline, plus half a screen),
		// i.e. (100 - K) % of the screen across and down, in pixels of this map (the zoom 5 view needs half of that).
		float ringX = 0, ringY = 0;
		char ringText[96] = "";
		if (zoomIndex == 3 && gTiles45 > 0) {
			ringX = ringY = static_cast<float>(gTiles45 * kTile);  // tiles of the map (as in 0.9.14)
			wsprintfA(ringText, "%d tile(s) of 512 px beyond the city", gTiles45);
		}
		bool autoRing = false;
		if (zoomIndex == 3 && gTiles45 < 0) {
			// 0.9.18: every view that shows the zoom 4 pictures must be held
			const uint32_t shown = (1u << 3) | (gZoom5 ? ((1u << 4) | (1u << 5)) : 0u);
			const bool held = (gCamZooms & shown) == shown && gJumpToOriginal && gClipOriginal;
			const int32_t w = ScreenWidth(), h = ScreenHeight();
			if (held && w > 0 && h > 0) {
				autoRing = true;
				ringX = ringY = 1.0f;
				wsprintfA(ringText, "auto: what the screen can reach with the camera held (screen %d x %d)", w, h);
			}
			else { StrCopy(ringText, sizeof(ringText), "whole neighbors (camera not held at every zoom that shows these pictures)"); }
		}
		const bool ring45 = ringX > 0 && ringY > 0;
		static Ring ringStorage;  // large: not on the stack
		Ring* const ring = &ringStorage;
		// 1.1.0: the neighbours sharing a side with the open city first (if memory runs short, a corner one is left out);
		// their quads are put back in drawing order afterwards
		int32_t order[16], orderCount = 0;
		for (int32_t pass = 0; pass < 2; ++pass) {
			for (int32_t k = 0; k < chosenCount; ++k) { if ((SharedEdge(open, cities[chosen[k]]) > 0) == (pass == 0)) { order[orderCount++] = k; } }
		}
		const int32_t quadStart = gQuadCount;
		gMemSkipped = 0;
		memset(&gPieces, 0, sizeof(gPieces));  // 1.1.0
		const uint32_t freeBeforeKB = FreeAddressKB();
		// 1.1.0: the computer's cores lent for the compression while this zoom loads (the game's threads kept on its own)
		gCompressThreads = 1;
		gCoresLent = false;
		if (gDxtWanted && gDxtState >= 0) {
			const int32_t cores = Tiles::LendCoresBegin(gLendCores);
			gCoresLent = Tiles::LendingCores();
			gCompressThreads = cores > 4 ? 4 : cores;
		}
		for (int32_t o = 0; o < orderCount; ++o) {
			if (o > 0 && gCoresLent) { Tiles::LendCoresKeep(); }  // threads the game made meanwhile back on its cores
			const int32_t k = order[o];
			const City& c = cities[chosen[k]];
			if (MemoryLow()) {
				++gMemSkipped;
				Log("  zoom %d%s: neighbor (%d, %d) not loaded, only %u MB of address space left (floor %d MB).", maps[m].zoom, rotationText, c.x, c.z, FreeAddressMB(), gMemFloorMB);
				continue;
			}
			const bool front = InFront(open, c);
			// a layer photographed at a lower resolution: laid on its own pixel grid, the card stretches it
			const int32_t res = LayerResolution(maps[m].folder, c, maps[m].resolution);
			int32_t n = 0, read = 0, listed = 0;
			gLoadingUpscaled = res < maps[m].resolution;
			const float layerScale = static_cast<float>(res) / static_cast<float>(maps[m].resolution);
			if (res == maps[m].resolution) {
				if (band3 && !FitsInBand(c, open, band.limit)) { MakeBandRing(*ring, band.g, open, band.limit, layerScale); }
				else { MakeRing(*ring, band.g, open, ring45 ? ringX : 0, ring45 ? ringY : 0, layerScale, autoRing); }
				n = LoadNeighbour(maps[m].folder, g, band, *ring, c, open, front, zoomIndex, k, &read, &listed);
			}
			else {
				const Grid gc = MakeGrid(zoomIndex, res, open, altitude, halfPixel, gRotation);
				Band bc = band;
				bc.g = MakeGrid(zoomIndex, res, open, terrainAltitude, halfPixel, gRotation);
				if (band3 && !FitsInBand(c, open, bc.limit)) { MakeBandRing(*ring, bc.g, open, bc.limit, layerScale); }
				else { MakeRing(*ring, bc.g, open, ring45 ? ringX : 0, ring45 ? ringY : 0, layerScale, autoRing); }
				n = LoadNeighbour(maps[m].folder, gc, bc, *ring, c, open, front, zoomIndex, k, &read, &listed);
			}
			(front ? mapFront : mapBack) += n;
			mapRead += read;
			mapListed += listed;
			if (gVerbose) {
				char tiles[64] = "";
				if (ring45 || band3) { wsprintfA(tiles, " (%d of its %d tiles read)", read, listed); }
				Log("  zoom %d%s: neighbor (%d, %d), size %d, %s the city: %d texture(s)%s%s.", maps[m].zoom, rotationText, c.x, c.z, c.size, front ? "in front of" : "behind", n,
					res != maps[m].resolution ? (res < maps[m].resolution ? ", low resolution" : ", other resolution") : "", tiles);
			}
		}
		if (gCoresLent) { Tiles::LendCoresEnd(); }  // 1.1.0
		// drawing order (back to front) as before 1.1.0: by neighbour, the order of each neighbour's pieces kept (the
		// pieces are many since 1.1.0: placed by counting, not by insertion)
		if (gQuadCount - quadStart > 1) {
			Quad* sorted = static_cast<Quad*>(MemAlloc(sizeof(Quad) * static_cast<size_t>(gQuadCount - quadStart)));
			if (sorted) {
				int32_t at = 0;
				for (int32_t target = 0; target < 16; ++target) {
					for (int32_t i = quadStart; i < gQuadCount; ++i) { if (gQuads[i].target == target) { sorted[at++] = gQuads[i]; } }
				}
				if (at == gQuadCount - quadStart) { memcpy(gQuads + quadStart, sorted, sizeof(Quad) * static_cast<size_t>(at)); }
				MemFree(sorted);
			}
		}
		gLoadedZooms |= 1u << zoomIndex;
		const char* why = gReloadWhy[0] ? gReloadWhy : (gRotationLoading ? " (view turned)" : (reload ? " (reloaded for the new camera limits)" : ""));
		if (band3) {
			Log("Neighbors at zoom %d%s%s: %d texture(s) behind, %d in front (map at %d %%), kept up to %d m beyond the city: %d of %d layer tiles read.",
				maps[m].zoom, rotationText, why, mapBack, mapFront, maps[m].resolution, static_cast<int32_t>(band.limit), mapRead, mapListed);
		}
		else if (ring45) {
			Log("Neighbors at zoom %d%s%s: %d texture(s) behind, %d in front (map at %d %%), %s: %d of %d layer tiles read.",
				maps[m].zoom, rotationText, why, mapBack, mapFront, maps[m].resolution, ringText, mapRead, mapListed);
		}
		else if (zoomIndex == 3) {
			Log("Neighbors at zoom %d%s%s: %d texture(s) behind, %d in front (map at %d %%), %s.", maps[m].zoom, rotationText, why, mapBack, mapFront, maps[m].resolution,
				ringText[0] ? ringText : "whole neighbors (NeighborTilesZoom45=0)");
		}
		else { Log("Neighbors at zoom %d%s%s: %d texture(s) behind, %d in front (map at %d %%).", maps[m].zoom, rotationText, why, mapBack, mapFront, maps[m].resolution); }
		if (gMemSkipped) {
			Log("Neighbors at zoom %d%s: memory short (%u MB of address space left, floor %d MB): %d neighbor(s) left out or cut.", maps[m].zoom, rotationText,
				FreeAddressMB(), gMemFloorMB, gMemSkipped);
		}
		if (gPieces.cells > 0) {	// 1.1.0: the pieces, their format, the memory and the time
			int64_t freq = 0;
			QueryPerformanceFrequency(&freq);
			const int32_t ms = freq > 0 ? static_cast<int32_t>(static_cast<double>(gPieces.ticks) * 1000.0 / static_cast<double>(freq)) : 0;
			const uint32_t freeAfterKB = FreeAddressKB();
			char format[96];
			if (gPieces.dxt1 + gPieces.dxt5 == 0) { StrCopy(format, sizeof(format), "32-bit"); }
			else if (gPieces.dxt5 == 0) { StrCopy(format, sizeof(format), "DXT1"); }
			else if (gPieces.dxt1 == 0) { StrCopy(format, sizeof(format), "DXT5 (smoothed pictures)"); }
			else { wsprintfA(format, "%d DXT1, %d DXT5 (smoothed pictures)", gPieces.dxt1, gPieces.dxt5); }
			char threads[40] = "";
			if (gPieces.dxt1 + gPieces.dxt5 > 0) {
				wsprintfA(threads, ", compressed in %d ms on %d thread(s)%s", ms, gCompressThreads, gCoresLent ? " (cores lent)" : "");
			}
			Log("  zoom %d%s: %d cell(s) of 512 px, %d with empty parts: %d piece(s) of 512 px, %d of 256, %d of 128 (%d empty block(s) of 128 px left out); %s, %u KB (32-bit whole cells: %u KB)%s; masks for the mouse %u KB; address space %u MB -> %u MB.",
				maps[m].zoom, rotationText, gPieces.cells, gPieces.partial, gPieces.pieces[0], gPieces.pieces[1], gPieces.pieces[2], gPieces.emptyBlocks, format,
				gPieces.dataBytes >> 10, static_cast<uint32_t>(gPieces.cells) * 1024u, threads, gPieces.maskBytes >> 10, freeBeforeKB >> 10, freeAfterKB >> 10);
			if (gPieces.fadedTexels > 0) { Log("  zoom %d%s: %d half-transparent texel(s) (alpha 1 to 127) made transparent by DXT1.", maps[m].zoom, rotationText, gPieces.fadedTexels); }
			if (zoomIndex >= 0 && zoomIndex < 6) {
				Measure& mz = gMeasure[zoomIndex];
				mz.active = true;
				mz.zoom = zoomIndex;
				mz.textures = 0;
				mz.texturesKB = 0;
				mz.dataKB = gPieces.dataBytes >> 10;
			}
		}
		backTiles += mapBack;
		frontTiles += mapFront;
	}
	MemFree(occupied);
	if (reload) {
		for (int i = 0; i < 2; ++i) {
			if (gObjects[i] && !gObjects[i]->registered && (i == 0 ? backTiles : frontTiles) > 0) {
				gObjects[i]->registered = VSlot<AddViewObjectFn>(renderer, kSlotAddViewObject)(renderer, gObjects[i], i == 0 ? 0 : 2, i == 0 ? 0x7FFFFFFF : 0xFFFFFFFF);
			}
		}
		return;
	}
	gRenderer = renderer;
	gCamCity = true;
	gDrawLogged[0] = gDrawLogged[1] = false;
	gLastZoomLogged = gLastRotationLogged = -100;
	if (backTiles > 0) {
		gObjects[0]->registered = VSlot<AddViewObjectFn>(renderer, kSlotAddViewObject)(renderer, gObjects[0], 0, 0x7FFFFFFF);
	}
	if (frontTiles > 0) {
		gObjects[1]->registered = VSlot<AddViewObjectFn>(renderer, kSlotAddViewObject)(renderer, gObjects[1], 2, 0xFFFFFFFF);
	}
	Log("Neighbors: city (%d, %d) size %d, %d neighbor(s), %d tiles beyond the city, plane altitude %d m%s.",
		open.x, open.z, open.size, chosenCount, distance, altitude, gRotationsWithMaps != 1 ? ", pictures of the view rotation loaded (the others when the view turns)" : "");
}

}  // namespace

void OnCityOpened(const Map* maps, int32_t mapCount, const City& open, const City* cities, int32_t count,
	const char* choice, int32_t altitude, bool halfPixel, int32_t distance, int32_t terrainAltitude)
{
	if (!gInstalled) { return; }
	// 0.9.19: kept for a reload of the zoom 4 ring when the camera limits change
	gSaved.ok = false;
	MemFree(gSaved.cities);
	gSaved.cities = static_cast<City*>(MemAlloc(sizeof(City) * (count > 0 ? count : 1)));
	// test18: the rotations that have maps; the view's is loaded if it has some, else the default view's, else the first found
	gRotationsWithMaps = 0;
	for (int32_t i = 0; i < mapCount; ++i) { if (maps[i].rotation >= 0 && maps[i].rotation < 4) { gRotationsWithMaps |= 1u << maps[i].rotation; } }
	{
		void* renderer = *reinterpret_cast<void**>(kRendererGlobal);
		const uint8_t* camera = renderer ? *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(renderer) + kRendererCameraControl) : nullptr;
		const int32_t view = camera ? *reinterpret_cast<const int32_t*>(camera + 0x10C) : 0;
		gRotation = 0;
		if (RotationHeld(view)) { gRotation = view; }
		else if (!RotationHeld(0)) { for (int32_t r = 3; r >= 0; --r) { if (RotationHeld(r)) { gRotation = r; } } }
		if (gRotationsWithMaps & ~1u) {
			char list[12];
			int32_t n = 0;
			for (int32_t r = 0; r < 4; ++r) { if (RotationHeld(r)) { if (n) { list[n++] = '+'; } list[n++] = static_cast<char>('1' + r); } }
			list[n] = 0;
			Log("Neighbors: CityScope photos in view rotations %s; the view is in rotation %d: rotation %d loaded.", list, view + 1, gRotation + 1);
		}
	}
	if (gSaved.cities && mapCount <= 16) {
		for (int32_t i = 0; i < count; ++i) { gSaved.cities[i] = cities[i]; }
		for (int32_t i = 0; i < mapCount; ++i) { gSaved.maps[i] = maps[i]; }
		gSaved.mapCount = mapCount; gSaved.count = count; gSaved.open = open;
		StrCopy(gSaved.choice, sizeof(gSaved.choice), choice);
		gSaved.altitude = altitude; gSaved.halfPixel = halfPixel; gSaved.distance = distance; gSaved.terrain = terrainAltitude;
	}
	const bool filled = gSaved.cities && mapCount <= 16;
	OpenInternal(maps, mapCount, open, cities, count, choice, altitude, halfPixel, distance, terrainAltitude, -1);
	gSaved.ok = filled;
}

namespace {
void ReloadZoom4Ring()
{
	if (!gSaved.ok || !gCamCity || gTiles45 >= 0 || !gRenderer) { return; }
	if (gShownOnly && !((gLoadedZooms >> 3) & 1)) { return; }  // 1.1.0: loaded with the new limits when the view comes to it
	bool has4 = false;
	for (int32_t i = 0; i < gSaved.mapCount; ++i) { has4 |= gSaved.maps[i].zoom == 4; }
	if (!has4) { return; }
	const uint32_t t0 = GetTickCount();
	gPendingZooms &= ~(1u << 3);  // test19: loaded now
	OpenInternal(gSaved.maps, gSaved.mapCount, gSaved.open, gSaved.cities, gSaved.count, gSaved.choice, gSaved.altitude, gSaved.halfPixel,
		gSaved.distance, gSaved.terrain, 3);
	Log("Neighbors: zoom 4 tiles reloaded in %u ms.", GetTickCount() - t0);
}
}  // namespace

// test18: the view turned to another rotation that has maps; test19: or zooms of the rotation are still to load
bool RotationChanged()
{
	if (!gInstalled || !gSaved.ok || !gCamCity || !gRenderer || gOff || gThumbnailDepth > 0) { return false; }
	const uint8_t* camera = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(gRenderer) + kRendererCameraControl);
	const int32_t view = camera ? *reinterpret_cast<const int32_t*>(camera + 0x10C) : -1;
	if ((view != gRotation && RotationHeld(view)) || gPendingZooms != 0) { return true; }
	// 1.1.0: only the zoom on screen in memory: the view changed zoom
	const int32_t shown = gShownOnly && camera ? ShownZoom(*reinterpret_cast<const int32_t*>(camera + 0x108)) : -1;
	return shown >= 0 && shown < 6 && !((gLoadedZooms >> shown) & 1) && HasMap(shown);
}

// One step: the view turned -> the previous rotation's pictures freed and the zoom on screen loaded; then, at each call,
// one more zoom of the rotation (the one on screen first if the player zoomed meanwhile).
void FollowRotation()
{
	if (!RotationChanged()) { return; }
	const uint8_t* camera = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(gRenderer) + kRendererCameraControl);
	const int32_t view = *reinterpret_cast<const int32_t*>(camera + 0x10C);
	const int32_t shown = ShownZoom(*reinterpret_cast<const int32_t*>(camera + 0x108));
	const bool turned = view != gRotation && RotationHeld(view);
	if (turned) {
		gRotationFrom = gRotation;
		gRotation = view;
		if (gCursorView) { ShowCursorText(gCursorView, -1); }
		FreeQuads();  // the pictures of the previous rotation (gTargets are filled again by OpenInternal)
		gPendingZooms = 0;
		for (int32_t m = 0; m < gSaved.mapCount; ++m) {
			const int32_t z = gSaved.maps[m].zoom - 1;
			if (gSaved.maps[m].rotation == gRotation && z >= 0 && z < 6) { gPendingZooms |= 1u << z; }
		}
		gRotationStart = GetTickCount();
		gRotationMs = 0;
		gRotationTiles = 0;
	}
	// 1.1.0: only the zoom on screen in memory: that one, and the others freed
	char freed[24] = "";
	if (gShownOnly) {
		gPendingZooms = (shown >= 0 && shown < 6 && !((gLoadedZooms >> shown) & 1) && HasMap(shown)) ? (1u << shown) : 0u;
		if (gPendingZooms) {
			for (int32_t z = 0; z < 6; ++z) {
				if (z == shown || !((gLoadedZooms >> z) & 1)) { continue; }
				FreeQuadsOfZoom(z);
				char d[4];
				wsprintfA(d, freed[0] ? "+%d" : "%d", z + 1);
				StrAppend(freed, sizeof(freed), d);
			}
		}
	}
	if (gShownOnly && !turned && !gReloadWhy[0] && gPendingZooms) { StrCopy(gReloadWhy, sizeof(gReloadWhy), " (view zoomed)"); }
	int32_t zoom = (shown >= 0 && shown < 6 && ((gPendingZooms >> shown) & 1)) ? shown : -1;
	for (int32_t z = 0; z < 6 && zoom < 0; ++z) { if ((gPendingZooms >> z) & 1) { zoom = z; } }
	if (zoom < 0) { gPendingZooms = 0; return; }
	gPendingZooms &= ~(1u << zoom);
	const uint32_t t0 = GetTickCount();
	const int32_t before = gQuadCount;
	gRotationLoading = true;
	OpenInternal(gSaved.maps, gSaved.mapCount, gSaved.open, gSaved.cities, gSaved.count, gSaved.choice, gSaved.altitude, gSaved.halfPixel,
		gSaved.distance, gSaved.terrain, zoom);
	gRotationLoading = false;
	const uint32_t ms = GetTickCount() - t0;
	gRotationMs += ms;
	gRotationTiles += gQuadCount - before;
	char next[24] = "";
	for (int32_t z = 0; z < 6; ++z) {
		if (!((gPendingZooms >> z) & 1)) { continue; }
		char d[4];
		wsprintfA(d, next[0] ? "+%d" : "%d", z + 1);
		StrAppend(next, sizeof(next), d);
	}
	if (turned) {
		Log("Neighbors: view turned from rotation %d to rotation %d: zoom %d%s loaded in %u ms (%d tile(s))%s%s.", gRotationFrom + 1, gRotation + 1, zoom + 1,
			zoom == shown ? " (on screen)" : "", ms, gQuadCount - before, next[0] ? ", then zoom(s) " : "", next);
	}
	else if (gShownOnly) {
		Log("Neighbors: zoom %d%s loaded in %u ms (%d tile(s))%s%s%s.", zoom + 1, gReloadWhy, ms, gQuadCount - before,
			freed[0] ? "; zoom(s) " : "", freed, freed[0] ? " freed (only the zoom on screen kept in memory)" : "");
	}
	else { Log("Neighbors: rotation %d, zoom %d%s%s loaded in %u ms (%d tile(s)).", gRotation + 1, zoom + 1, zoom == shown ? " (on screen)" : "", gReloadWhy, ms, gQuadCount - before); }
	if (gShownOnly) { gReloadWhy[0] = 0; }
	else if (gPendingZooms == 0) { gReloadWhy[0] = 0; }
	if (gPendingZooms == 0 && !gShownOnly) {
		Log("Neighbors: rotation %d: every zoom loaded (%d tile(s), %u ms of loading, %u ms since the view turned).", gRotation + 1, gRotationTiles, gRotationMs,
			GetTickCount() - gRotationStart);
	}
	gLastZoomLogged = gLastRotationLogged = -100;  // "shown" logged again at the next draw
	gDrawLogged[0] = gDrawLogged[1] = false;
	VSlot<RendererVoidFn>(gRenderer, kSlotForceFullRedraw)(gRenderer);
}

void OnCityClosing()
{
	if (!gInstalled) { return; }
	for (ViewObject* o : gObjects) {
		if (o && o->registered && gRenderer) {
			VSlot<RemoveViewObjectFn>(gRenderer, kSlotRemoveViewObject)(gRenderer, o);
			o->registered = false;
		}
	}
	if (gCursorView) { ShowCursorText(gCursorView, -1); }
	if (gQuadCount > 0) {	// 1.1.0: the textures held now (reloads delete theirs on the way), and how many were made in all
		int32_t held = 0;
		for (int32_t i = 0; i < gQuadCount; ++i) { if (gQuads[i].texture) { ++held; } }
		Log("Neighbors: %d tile(s) and %d texture(s) freed (%d texture(s) made while the city was open).", gQuadCount, held, gTexturesCreated);
	}
	for (int32_t z = 2; z <= 5; ++z) {	// 0.9.15: how far the camera went (in screen widths of that zoom; 1.1.0: zoom 3 too)
		const CamStats& st = gCamStats[z];
		if (st.moves == 0) { continue; }
		const int32_t w = ScreenWidth() > 0 ? ScreenWidth() : 1;
		const int32_t hundredths = static_cast<int32_t>(st.farthest * 100.0f / static_cast<float>(w) + 0.5f);
		Log("Camera at zoom %d: %d move(s), %d held at the limit, %d brought back from outside; requested screen centre up to %d px beyond the city outline (%d.%02d screen width)%s.",
			z + 1, st.moves, st.held, st.pulled, static_cast<int32_t>(st.farthest), hundredths / 100, hundredths % 100,
			(gCamZooms & (1u << z)) ? "" : " - not held at this zoom");
	}
	memset(gCamStats, 0, sizeof(gCamStats));
	gCamCity = false;
	gSaved.ok = false;
	gPendingZooms = 0;  // test19
	gReloadWhy[0] = 0;
	FreeQuads();
	gTexturesCreated = gTextureFailures = 0;
	gRenderer = nullptr;
}

}  // namespace Neighbours
