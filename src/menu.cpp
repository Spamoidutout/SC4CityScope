// See menu.h. Same window kit as regionbutton.cpp / loading.cpp.
#include "menu.h"
#include "sc4_ifaces.h"
#include "watchdog.h"  // 1.1.0: the windows made, named by the exit guard

inline void* operator new(size_t, void* where) noexcept { return where; }

namespace Menu {
namespace {

// ids of ui/make_dialog.py
const uint32_t kUIGroup = 0x7C3A9E11, kMenuScript = 0x4, kMenuRoot = 0x7C3A0004, kButtonScript = 0x5, kButtonRoot = 0x7C3A0005;
const uint32_t kBackground = 0x400, kButton = 0x6F480D10;
const int32_t kItemCount = 6;
const uint32_t kItems[kItemCount] = { 0x6F480D11, 0x6F480D12, 0x6F480D13, 0x6F480D14, 0x6F480D15, 0x6F480D16 };
const int kItemActions[kItemCount] = { kNeighbours, kRegion, kFull, kMap, kRotations, kRotations };
const int32_t kMapItem = 3, kSouthView = 4, kFourViews = 5;  // the map item; the two icons of the last slot, one shown at a time

const uint32_t kUIScriptServiceID = 0x5A356E15, kUIScriptServiceIID = 0xFA3562FA, kIIDWinGen = 0x5386D516;
const uint32_t kGZMsgUICommand = 3, kGZButtonClicked = 0x287259F6;
// IGZWinBMP (cGZWinBMP, attributes 0x95002C): slot 4 SetImage(cIGZBuffer*) (as the game at 0x438607, and the image
// attribute at 0x950168). IGZWinBtn (cGZWinBtn, vtable 0xADDD50): slot 9 SetToggle(bool) (0x9B1BD6: flag 1).
const uint32_t kIIDWinBMP = 0xC12CEA13, kIIDWinBtn = 0x8810;
const int kSetImage = 4, kSetToggle = 9;
// The game's picture of a key, as the image attribute of GZWinBMP loads it (0x95014E): 0x94C4E0, cdecl, group in eax,
// instance pushed, returns a cIGZBuffer* that the caller releases. Here: the background of the game's top right menu.
const uintptr_t kImageByKey = 0x94C4E0;
const uint32_t kBackgroundGroup = 0x1ABE787D, kBackgroundInstance = 0x1441630D;
const uintptr_t kBufferFactory = 0xB43C9C;  // vtable[3](cIGZBuffer**), as neighbours.cpp
// Lock flags of the game's own copies (thumbnail averages 0x5DD200): 0x40 to read, 0x8040 to write.
const uint32_t kLockRead = 0x40, kLockWrite = 0x8040;
// placement from the bottom right corner of the region view (the player's picture at 1920 x 1080: button at
// (1815, 1023), background at (1602, 935))
const int32_t kButtonRight = 105, kButtonBottom = 57, kMenuRight = 318, kMenuBottom = 145;

// cIGZWin
// 1.1.0: kChildDestroy 17 (0x99E344, the same in every window class of the game): the child shut down (a
// GZWinGen unsubscribes from the message server at 0x99A841, so the server no longer holds it), taken off its parent,
// dropped by the window manager, released. ChildRemove (15, 0x99E2BD) only took it off its parent: the server kept it
// alive to the end of the game, and its late shutdown, the window manager gone, looped forever (the exit hang).
const int kGetParentWin = 11, kChildDestroy = 17, kPullToFront = 23, kGetChildFromID = 34, kGetChildAs = 37;
const int kGetW = 41, kGetH = 42, kGetL = 43, kGetT = 44, kMoveTo = 56, kSetFlag = 68, kShow = 69, kHide = 70, kIsVisible = 71;
const uint32_t kWinFlagEnabled = 2;  // winflag_enabled (attribute 0xF01B, 0x956B6D)
const int kAsIGZWin = 3, kAddMessageFilter = 116, kRemoveMessageFilter = 117;

template <typename R, typename... A> R Call(void* object, int slot, A... args)
{
	typedef R(__thiscall* Fn)(void*, A...);
	return (*reinterpret_cast<Fn* const*>(object))[slot](object, args...);
}

struct UIResKey { uint32_t type, group, instance; };

void* gMenuGen = nullptr;    // cIGZWinGen of each script
void* gButtonGen = nullptr;
void* gMenuWin = nullptr;    // cIGZWin
void* gButtonWin = nullptr;
void* gParent = nullptr;     // the region view
ActionHandler gHandler = nullptr;
bool gOpen = false;
int32_t gW = -1, gH = -1;    // size of the region view when placed
int32_t gBusy = -1, gFour = -1;
int32_t gEnabled[kItemCount] = { -1, -1, -1, -1, -1, -1 };  // as last set (-1: not yet)

typedef bool(__thiscall* CreateBufferFn)(void*, cIGZBuffer**);

cIGZBuffer* ImageByKey(uint32_t group, uint32_t instance)
{
	cIGZBuffer* result = nullptr;
	__asm {
		mov eax, group
		push instance
		mov ecx, kImageByKey
		call ecx
		add esp, 4
		mov result, eax
	}
	return result;
}

// The game's menu background turned upside down (its bubble then sits around the button, bottom right): a buffer of
// the same size and format, rows in the other order, given to the background window. why: the reason when it fails.
bool TurnBackground(char* why, size_t cap)
{
	void* bmp = nullptr;
	if (!Call<bool>(gMenuWin, kGetChildAs, kBackground, kIIDWinBMP, &bmp) || !bmp) { StrCopy(why, cap, "no picture window"); return false; }
	cIGZBuffer* src = ImageByKey(kBackgroundGroup, kBackgroundInstance);
	if (!src) { Call<uint32_t>(bmp, 2); StrCopy(why, cap, "the game's picture 1ABE787D-1441630D not found"); return false; }
	const int32_t w = src->Width(), h = src->Height();
	const uint32_t bpp = src->GetBitsPerPixel();
	cIGZBuffer* dst = nullptr;
	void* factory = *reinterpret_cast<void**>(kBufferFactory);
	bool ok = false;
	if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || bpp != 32) { wsprintfA(why, "unexpected picture (%d x %d, %u bits)", w, h, bpp); }
	else if (!factory || !(*reinterpret_cast<CreateBufferFn* const*>(factory))[3](factory, &dst) || !dst) {
		StrCopy(why, cap, "no buffer");
	}
	else if (!dst->Init(static_cast<uint32_t>(w), static_cast<uint32_t>(h), static_cast<cGZBufferColorType::eColorType>(9), 32)) {
		StrCopy(why, cap, "buffer not made");
	}
	else {
		const bool locked = src->Lock(kLockRead) && dst->Lock(kLockWrite);
		const uint8_t* from = locked ? reinterpret_cast<const uint8_t*>(src->GetColorSurfaceBits()) : nullptr;
		uint8_t* to = locked ? reinterpret_cast<uint8_t*>(dst->GetColorSurfaceBits()) : nullptr;
		const uint32_t fromStride = locked ? src->GetColorSurfaceStride() : 0, toStride = locked ? dst->GetColorSurfaceStride() : 0;
		if (from && to && fromStride >= static_cast<uint32_t>(w) * 4 && toStride >= static_cast<uint32_t>(w) * 4) {
			for (int32_t y = 0; y < h; ++y) { memcpy(to + y * toStride, from + (h - 1 - y) * fromStride, static_cast<size_t>(w) * 4); }
		}
		else {  // no direct access to the pixels: one by one
			for (int32_t y = 0; y < h; ++y) {
				for (int32_t x = 0; x < w; ++x) { dst->SetPixel(x, y, src->GetPixel(x, h - 1 - y)); }
			}
		}
		if (locked) { src->Unlock(kLockRead); dst->Unlock(kLockWrite); }
		uint32_t key = 0;
		if (src->GetTransparentColor(key)) { dst->SetTransparency(key); }
		Call<bool>(bmp, kSetImage, dst);
		wsprintfA(why, "%d x %d%s", w, h, from && to ? "" : ", pixel by pixel");
		ok = true;
	}
	if (dst) { dst->Release(); }
	src->Release();
	Call<uint32_t>(bmp, 2);
	return ok;
}

void* Item(int32_t k) { return gMenuWin ? Call<void*>(gMenuWin, kGetChildFromID, kItems[k]) : nullptr; }

void SetToggle(bool on)
{
	void* btn = nullptr;
	if (gButtonWin && Call<bool>(gButtonWin, kGetChildAs, kButton, kIIDWinBtn, &btn) && btn) {
		Call<bool>(btn, kSetToggle, on);
		Call<uint32_t>(btn, 2);
	}
}

void SetOpen(bool open)
{
	gOpen = open;
	if (!gMenuWin) { return; }
	if (open) {
		Call<bool>(gMenuWin, kShow);
		Call<bool>(gMenuWin, kPullToFront);
		if (gButtonWin) { Call<bool>(gButtonWin, kPullToFront); }  // the button over the bubble of the background
	}
	else { Call<bool>(gMenuWin, kHide); }
	SetToggle(open);  // the picture "open" of the button while the menu is shown (no hover picture then, as the game)
}

void Place()
{
	if (!gParent) { return; }
	gW = Call<int32_t>(gParent, kGetW);
	gH = Call<int32_t>(gParent, kGetH);
	if (gButtonWin) { Call<bool>(gButtonWin, kMoveTo, gW - kButtonRight, gH - kButtonBottom); }
	if (gMenuWin) { Call<bool>(gMenuWin, kMoveTo, gW - kMenuRight, gH - kMenuBottom); }
}

class MenuFilter final : public cIGZWinMessageFilter
{
public:
	bool QueryInterface(uint32_t riid, void** ppvObj) override
	{
		if (riid == GZIID_cIGZWinMessageFilter || riid == GZIID_cIGZUnknown) { *ppvObj = this; return true; }
		return false;
	}
	uint32_t AddRef(void) override { return 1; }
	uint32_t Release(void) override { return 1; }
	bool DoMessage(cIGZWin*, cGZMessage& message) override
	{
		const uint32_t* m = reinterpret_cast<const uint32_t*>(&message);  // type, data1, data2 (id of the button), data3
		if (m[0] != kGZMsgUICommand || m[1] != kGZButtonClicked) { return false; }
		if (m[2] == kButton) { SetOpen(!gOpen); return false; }
		for (int32_t k = 0; k < kItemCount; ++k) {
			if (m[2] != kItems[k]) { continue; }
			const int action = kItemActions[k];
			if (!gOpen || (gBusy == 1 && action != kRotations)) { return false; }  // hidden, or greyed (the gear: refused by the handler)
			if (action != kRotations) { SetOpen(false); }  // after the view rotations, the menu stays: the new icon is seen
			if (gHandler) { gHandler(action, "CityScope menu"); }
			return false;
		}
		return false;
	}
};
alignas(8) uint8_t sFilterStorage[sizeof(MenuFilter)];
MenuFilter* gFilter = nullptr;

void* Load(void* ui, uint32_t script, uint32_t root, void*& gen)
{
	UIResKey key = { 0, kUIGroup, script };
	gen = nullptr;
	if (!Call<bool>(ui, 3, static_cast<const UIResKey*>(&key), gParent, root, kIIDWinGen, &gen) || !gen) { gen = nullptr; return nullptr; }
	void* win = Call<void*>(gen, kAsIGZWin);
	Watchdog::NoteWindow(win, script == kMenuScript ? "region menu" : "region button");
	Watchdog::NoteWindow(gen, script == kMenuScript ? "region menu (its WinGen)" : "region button (its WinGen)");
	if (win && gFilter) { Call<bool>(win, kAddMessageFilter, static_cast<cIGZWinMessageFilter*>(gFilter)); }
	return win;
}

void Unload(void*& gen, void*& win)
{
	if (win) {
		if (gFilter) { Call<bool>(win, kRemoveMessageFilter, static_cast<cIGZWinMessageFilter*>(gFilter)); }
		void* p = Call<void*>(win, kGetParentWin);
		if (p) { Call<bool>(p, kChildDestroy, win); }  // 1.1.0: closed as the game closes its windows
	}
	if (gen) { Call<uint32_t>(gen, 2); }
	gen = win = nullptr;
}

void AbsolutePos(void* w, int32_t& x, int32_t& y)
{
	x = y = 0;
	for (int depth = 0; w && depth < 16; ++depth) {
		x += Call<int32_t>(w, kGetL);
		y += Call<int32_t>(w, kGetT);
		w = Call<void*>(w, kGetParentWin);
	}
}

}  // namespace

bool Attach(cIGZFrameWork* fw, void* regionRoot, ActionHandler handler, char* report, size_t reportSize)
{
	Detach();
	void* ui = nullptr;
	if (!fw || !regionRoot || !fw->GetSystemService(kUIScriptServiceID, kUIScriptServiceIID, &ui) || !ui) { return false; }
	if (!gFilter) { gFilter = new (sFilterStorage) MenuFilter(); }
	gParent = regionRoot;
	gHandler = handler;
	gMenuWin = Load(ui, kMenuScript, kMenuRoot, gMenuGen);      // first: the button, made after it, is drawn over it
	gButtonWin = Load(ui, kButtonScript, kButtonRoot, gButtonGen);
	Call<uint32_t>(ui, 2);
	if (!gMenuWin || !gButtonWin) { Detach(); return false; }
	gOpen = false;
	Call<bool>(gMenuWin, kHide);
	char why[96] = "";
	const bool turned = TurnBackground(why, sizeof(why));
	if (!turned) {  // shown the right way up it would point the wrong way: the items stay, without it
		void* bg = Call<void*>(gMenuWin, kGetChildFromID, kBackground);
		if (bg) { Call<bool>(bg, kHide); }
	}
	gBusy = gFour = -1;
	for (int32_t k = 0; k < kItemCount; ++k) { gEnabled[k] = -1; }
	Place();
	SetToggle(false);
	Call<bool>(gButtonWin, kShow);
	wsprintfA(report, "button at (%d, %d), menu at (%d, %d) in a view of %d x %d; menu background upside down: %s (%s)",
		gW - kButtonRight, gH - kButtonBottom, gW - kMenuRight, gH - kMenuBottom, gW, gH, turned ? "yes" : "NO, hidden", why);
	(void)reportSize;
	return true;
}

void Detach()
{
	Unload(gMenuGen, gMenuWin);
	Unload(gButtonGen, gButtonWin);
	gParent = nullptr;
	gOpen = false;
	gW = gH = -1;
}

void Update(bool busy, bool fourViews, bool mapReady)
{
	if (!gParent || !gMenuWin) { return; }
	if (Call<int32_t>(gParent, kGetW) != gW || Call<int32_t>(gParent, kGetH) != gH) { Place(); }
	gBusy = busy ? 1 : 0;
	for (int32_t k = 0; k < kItemCount; ++k) {
		const bool enabled = k == kSouthView || k == kFourViews ? true : !busy && (k != kMapItem || mapReady);
		if (gEnabled[k] == (enabled ? 1 : 0)) { continue; }
		void* item = Item(k);
		if (item) { Call<bool>(item, kSetFlag, kWinFlagEnabled, enabled); }  // greyed: the first picture of the icon
		gEnabled[k] = enabled ? 1 : 0;
	}
	if (gFour != (fourViews ? 1 : 0)) {
		gFour = fourViews ? 1 : 0;
		void* south = Item(kSouthView);
		void* four = Item(kFourViews);
		if (south) { if (fourViews) { Call<bool>(south, kHide); } else { Call<bool>(south, kShow); } }
		if (four) { if (fourViews) { Call<bool>(four, kShow); } else { Call<bool>(four, kHide); } }
	}
}

bool ButtonContains(int32_t x, int32_t y)
{
	if (!gButtonWin || !Call<bool>(gButtonWin, kIsVisible)) { return false; }
	int32_t ax = 0, ay = 0;
	AbsolutePos(gButtonWin, ax, ay);
	return x >= ax && x < ax + Call<int32_t>(gButtonWin, kGetW) && y >= ay && y < ay + Call<int32_t>(gButtonWin, kGetH);
}

bool IsOpen() { return gOpen; }

bool IsAttached() { return gParent && gMenuWin; }

}  // namespace Menu
