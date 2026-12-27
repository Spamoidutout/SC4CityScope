// Confirmation box: see confirm.h. Window slots from the Maxis window kit (docs/TECHNIQUE.md, section 7).
#include "confirm.h"
#include "sc4_ifaces.h"
#include "fixedstring.h"
#include "watchdog.h"  // 1.1.0: the windows made, named by the exit guard

inline void* operator new(size_t, void* where) noexcept { return where; }

namespace Confirm {
namespace {

// ids of tools/../ui/make_dialog.py
const uint32_t kUIGroup = 0x7C3A9E11, kDialog = 0x1, kDialogRoot = 0x7C3A0001;
const uint32_t kTextFirst = 0x10, kLines = 5;
const int32_t kMaxLineEstimate = 330;  // 0.9.26: about 386 px in the game, for text windows 404 px wide
const uint32_t kButtons = 4;  // 0.9.28: one above the other, captions centred by the game (align=center)
const uint32_t kCaps[kButtons] = { 0x21, 0x22, 0x23, 0x24 }, kHits[kButtons] = { 0x40, 0x41, 0x42, 0x43 };

const uint32_t kUIScriptServiceID = 0x5A356E15, kUIScriptServiceIID = 0xFA3562FA;
const uint32_t kIIDWinGen = 0x5386D516, kIIDWinText = 0x212CDC1F, kIIDMouseMessage = 0x1A0C615F;
const uint32_t kWinSC4App = 0x6104489A;
const uint32_t kWinFlagAcceptFocus = 0x8000;
const uint32_t kMouseLeftDown = 7, kMouseLeftUp = 10;
const uint32_t kTextColour = 0xFF3F4967;

// cIGZWin
const int kGetParentWin = 11, kChildAdd = 14, kChildRemove = 15, kPullToFront = 23, kGetChildFromID = 34;
const int kChildDestroy = 17;  // 1.1.0: see menu.cpp (ChildRemove only moves the box to another parent)
const int kGetW = 41, kGetH = 42, kGetL = 43, kGetT = 44, kMoveTo = 56;
const int kGetFlag = 67, kSetFlag = 68, kShow = 69, kHide = 70;
// cIGZWinGen: AsIGZWin 3 ; cIGZWinText: SetCaption 4, SetTextColor(uint32) 10, SetBackgroundOpaque 16
const int kAsIGZWin = 3, kSetCaption = 4, kSetTextColour = 10, kSetBackgroundOpaque = 16;

template <typename R, typename... A> R Call(void* object, int slot, A... args)
{
	typedef R(__thiscall* Fn)(void*, A...);
	return (*reinterpret_cast<Fn* const*>(object))[slot](object, args...);
}

struct UIResKey { uint32_t type, group, instance; };

void* gGen = nullptr;     // cIGZWinGen
void* gWin = nullptr;     // cIGZWin
uint32_t gPressed = 0, gResult = 0;
// no C runtime: global constructors never run, so the string is built in place at its first use
alignas(8) uint8_t sCaptionStorage[sizeof(FixedString)];
FixedString* gCaption = nullptr;

void AbsolutePos(void* w, int32_t& x, int32_t& y)
{
	x = y = 0;
	for (int depth = 0; w && depth < 16; ++depth) {
		x += Call<int32_t>(w, kGetL);
		y += Call<int32_t>(w, kGetT);
		w = Call<void*>(w, kGetParentWin);
	}
}

bool Inside(void* w, int32_t x, int32_t y)
{
	if (!w) { return false; }
	int32_t ax = 0, ay = 0;
	AbsolutePos(w, ax, ay);
	return x >= ax && x < ax + Call<int32_t>(w, kGetW) && y >= ay && y < ay + Call<int32_t>(w, kGetH);
}

void* Child(uint32_t id) { return gWin ? Call<void*>(gWin, kGetChildFromID, id) : nullptr; }

void SetText(uint32_t id, const char* text)
{
	void* c = Child(id);
	void* t = nullptr;
	if (!c || !Call<bool>(c, 0, kIIDWinText, &t) || !t) { return; }
	if (!gCaption) { gCaption = new (sCaptionStorage) FixedString(""); }
	gCaption->FromChar(text ? text : "");
	Call<bool>(t, kSetBackgroundOpaque, false);
	Call<bool>(t, kSetTextColour, kTextColour);
	Call<bool>(t, kSetCaption, static_cast<const cIGZString*>(gCaption));
	Call<uint32_t>(t, 2);  // Release
}

int32_t EstimateWidth(const char* s)
{
	int32_t w = 0;
	for (; *s; ++s) {
		const char ch = *s;
		if (ch == ' ' || ch == 'i' || ch == 'l' || ch == 'j' || ch == 't' || ch == 'f' || ch == ':' || ch == '.' || ch == '\'') { w += 4; }
		else if (ch == 'm' || ch == 'w' || ch == 'M' || ch == 'W') { w += 10; }
		else if (ch >= 'A' && ch <= 'Z') { w += 8; }
		else { w += 7; }
	}
	return w;
}

uint32_t ButtonAt(int32_t x, int32_t y)
{
	for (uint32_t i = 0; i < kButtons; ++i) {
		if (Inside(Child(kHits[i]), x, y)) { return i + 1; }
	}
	return 0;
}

}  // namespace

bool Open(cIGZFrameWork* fw, cISC4App* app, const char* const lines[5], const char* const buttons[4])
{
	if (gWin) { Close(); }
	void* ui = nullptr;
	if (!fw || !app || !fw->GetSystemService(kUIScriptServiceID, kUIScriptServiceIID, &ui) || !ui) { return false; }
	void* main = app->GetMainWindow();
	void* parent = main ? Call<void*>(main, kGetChildFromID, kWinSC4App) : nullptr;
	if (!parent) { parent = main; }
	UIResKey key = { 0, kUIGroup, kDialog };
	void* gen = nullptr;
	const bool ok = parent && Call<bool>(ui, 3, static_cast<const UIResKey*>(&key), parent, kDialogRoot, kIIDWinGen, &gen) && gen;
	Call<uint32_t>(ui, 2);
	if (!ok) { return false; }
	gGen = gen;
	gWin = Call<void*>(gen, kAsIGZWin);
	Watchdog::NoteWindow(gWin, "change of city window");
	Watchdog::NoteWindow(gGen, "change of city window (its WinGen)");
	void* p = Call<void*>(gWin, kGetParentWin);
	if (p != parent) {
		if (p) { Call<bool>(p, kChildRemove, gWin); }
		Call<bool>(parent, kChildAdd, gWin);
	}
	if (Call<bool>(gWin, kGetFlag, kWinFlagAcceptFocus)) { Call<bool>(gWin, kSetFlag, kWinFlagAcceptFocus, false); }
	for (uint32_t i = 0; i < kLines; ++i) {
		// 0.9.26: the text windows are 404 px wide and EstimateWidth is about 17 % short of the game's font (seen in the game):
		// a longer line (a long city name) is cut with "..." instead of running out of the box
		char fit[160];
		StrCopy(fit, sizeof(fit), lines[i] ? lines[i] : "");
		if (EstimateWidth(fit) > kMaxLineEstimate) {
			size_t n = StrLen(fit);
			while (n > 0 && (fit[n] = '\0', EstimateWidth(fit) + 12 > kMaxLineEstimate)) { --n; }
			StrAppend(fit, sizeof(fit), "...");
		}
		SetText(kTextFirst + i, fit);
	}
	for (uint32_t i = 0; i < kButtons; ++i) { SetText(kCaps[i], buttons[i]); }
	// centred on screen
	const int32_t pw = Call<int32_t>(parent, kGetW), ph = Call<int32_t>(parent, kGetH);
	const int32_t w = Call<int32_t>(gWin, kGetW), h = Call<int32_t>(gWin, kGetH);
	int32_t x = (pw - w) / 2, y = (ph - h) / 2;
	if (x < 0) { x = 0; }
	if (y < 0) { y = 0; }
	Call<bool>(gWin, kMoveTo, x, y);
	Call<bool>(gWin, kShow);
	Call<bool>(gWin, kPullToFront);
	gPressed = gResult = 0;
	return true;
}

void Close()
{
	if (!gWin) { return; }
	Call<bool>(gWin, kHide);
	void* p = Call<void*>(gWin, kGetParentWin);
	if (p) { Call<bool>(p, kChildDestroy, gWin); }  // 1.1.0: closed as the game closes its windows
	Call<uint32_t>(gGen, 2);
	gGen = gWin = nullptr;
	gPressed = gResult = 0;
}

bool IsOpen() { return gWin != nullptr; }

void OnMouseMessage(cIGZMessage2* msg)
{
	if (!gWin || gResult != 0 || !msg) { return; }
	void* m = nullptr;
	if (!msg->QueryInterface(kIIDMouseMessage, &m) || !m) { return; }
	struct Point { int32_t x, y; } pt = { 0, 0 };
	const uint32_t event = Call<uint32_t>(m, 9);
	typedef Point* (__thiscall* PosFn)(void*, Point*);
	(*reinterpret_cast<PosFn* const*>(m))[10](m, &pt);
	Call<uint32_t>(m, 2);
	if (event == kMouseLeftDown) { gPressed = ButtonAt(pt.x, pt.y); }
	else if (event == kMouseLeftUp) {
		const uint32_t b = ButtonAt(pt.x, pt.y);
		if (b != 0 && b == gPressed) { gResult = b; }
		gPressed = 0;
	}
}

int32_t Result() { return static_cast<int32_t>(gResult); }

}  // namespace Confirm
