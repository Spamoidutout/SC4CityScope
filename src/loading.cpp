// Loading screen of the traversals: see loading.h. Same window kit as confirm.cpp.
#include "loading.h"
#include "sc4_ifaces.h"
#include "fixedstring.h"
#include "watchdog.h"  // 1.1.0: the windows made, named by the exit guard

inline void* operator new(size_t, void* where) noexcept { return where; }

namespace Loading {
namespace {

// ids of ui/make_dialog.py
const uint32_t kUIGroup = 0x7C3A9E11, kScreen = 0x2, kScreenRoot = 0x7C3A0002, kBackground = 0x200, kTitle = 0x210, kSubtitle = 0x211;
const uint32_t kUIScriptServiceID = 0x5A356E15, kUIScriptServiceIID = 0xFA3562FA;
const uint32_t kIIDWinGen = 0x5386D516, kIIDWinText = 0x212CDC1F;
const uint32_t kWinSC4App = 0x6104489A;
const uint32_t kWinFlagAcceptFocus = 0x8000;
// as the game's own loading screen ("Loading <city>" / its progress line), measured on a screenshot
const uint32_t kTitleColour = 0xFFFFFFFF, kSubtitleColour = 0xFF8A96BE;
const int32_t kSubtitleGap = 37;                       // top of the subtitle below the top of the title
// the fonts of the game's loading screen (exe 0x9C2253 / 0x9C2276): its built-in Arta 20 and Arta 12, font styles
// 0x28963C70 / 0x68963C4C. A UI script cannot name them (only named styles). cIGZWinText (cGZWinText, vtable 0xAE0118)
// keeps a font style id (+0xE0) and the font made from it (+0xDC); the font is dropped and made again from the style id
// when the window is created again (0x9C183F / 0x9C17DF): so the style id is set, SetFontStyle = slot 19 (0x9C16FD).
// the game's bold styles chosen in the game (27/11): title 0x4A9C7970, text 0x0A9C7973
const uint32_t gTitleFont = 0x4A9C7970, gSubtitleFont = 0x0A9C7973;
const int kSetFontStyle = 19;

// cIGZWin
const int kGetParentWin = 11, kChildAdd = 14, kChildRemove = 15, kPullToFront = 23, kGetChildFromID = 34;
const int kChildDestroy = 17;  // 1.1.0: see menu.cpp (ChildRemove only moves the screen to another parent)
const int kGetW = 41, kGetH = 42, kGetL = 43, kGetT = 44, kSetSize = 53, kMoveTo = 56;
const int kGetFlag = 67, kSetFlag = 68, kShow = 69, kHide = 70;
const int kAsIGZWin = 3, kSetCaption = 4, kSetTextColour = 10, kSetBackgroundOpaque = 16;

template <typename R, typename... A> R Call(void* object, int slot, A... args)
{
	typedef R(__thiscall* Fn)(void*, A...);
	return (*reinterpret_cast<Fn* const*>(object))[slot](object, args...);
}

struct UIResKey { uint32_t type, group, instance; };

void* gGen = nullptr;  // cIGZWinGen
void* gWin = nullptr;  // cIGZWin
int32_t gW = 0, gH = 0;
char gTitle[96] = "", gSubtitle[160] = "";
alignas(8) uint8_t sCaptionStorage[sizeof(FixedString)];
FixedString* gCaption = nullptr;

void* Target(cISC4App* app)
{
	void* main = app ? app->GetMainWindow() : nullptr;
	void* parent = main ? Call<void*>(main, kGetChildFromID, kWinSC4App) : nullptr;
	return parent ? parent : main;
}

// a line over the whole width of the screen: the game centres the text in it (align=center in the script)
void Place(uint32_t id, int32_t top)
{
	void* t = Call<void*>(gWin, kGetChildFromID, id);
	if (!t) { return; }
	Call<bool>(t, kMoveTo, 0, top);
	Call<bool>(t, kSetSize, gW, Call<int32_t>(t, kGetH));
}

void Caption(uint32_t id, const char* text, uint32_t colour, uint32_t fontStyle)
{
	void* c = Call<void*>(gWin, kGetChildFromID, id);
	void* t = nullptr;
	if (!c || !Call<bool>(c, 0, kIIDWinText, &t) || !t) { return; }
	Call<bool>(t, kSetFontStyle, fontStyle);
	if (!gCaption) { gCaption = new (sCaptionStorage) FixedString(""); }
	gCaption->FromChar(text);
	Call<bool>(t, kSetBackgroundOpaque, false);
	Call<bool>(t, kSetTextColour, colour);
	Call<bool>(t, kSetCaption, static_cast<const cIGZString*>(gCaption));
	Call<uint32_t>(t, 2);  // Release
}

void Layout()
{
	if (!gWin) { return; }
	if (Call<int32_t>(gWin, kGetL) != 0 || Call<int32_t>(gWin, kGetT) != 0) { Call<bool>(gWin, kMoveTo, 0, 0); }
	if (Call<int32_t>(gWin, kGetW) != gW || Call<int32_t>(gWin, kGetH) != gH) { Call<bool>(gWin, kSetSize, gW, gH); }
	void* bg = Call<void*>(gWin, kGetChildFromID, kBackground);
	if (bg) { Call<bool>(bg, kMoveTo, 0, 0); Call<bool>(bg, kSetSize, gW, gH); }
	const int32_t top = gH / 2 - 30;
	Place(kTitle, top);
	Place(kSubtitle, top + kSubtitleGap);
}

}  // namespace

bool Show(cIGZFrameWork* fw, cISC4App* app)
{
	if (gWin) { Keep(app); return true; }
	void* ui = nullptr;
	if (!fw || !app || !fw->GetSystemService(kUIScriptServiceID, kUIScriptServiceIID, &ui) || !ui) { return false; }
	void* parent = Target(app);
	UIResKey key = { 0, kUIGroup, kScreen };
	void* gen = nullptr;
	const bool ok = parent && Call<bool>(ui, 3, static_cast<const UIResKey*>(&key), parent, kScreenRoot, kIIDWinGen, &gen) && gen;
	Call<uint32_t>(ui, 2);
	if (!ok) { return false; }
	gGen = gen;
	gWin = Call<void*>(gen, kAsIGZWin);
	Watchdog::NoteWindow(gWin, "loading screen");
	Watchdog::NoteWindow(gGen, "loading screen (its WinGen)");
	if (Call<bool>(gWin, kGetFlag, kWinFlagAcceptFocus)) { Call<bool>(gWin, kSetFlag, kWinFlagAcceptFocus, false); }
	gW = gH = 0;
	Keep(app);
	SetText(gTitle, gSubtitle);
	Call<bool>(gWin, kShow);
	return true;
}

void SetText(const char* title, const char* subtitle)
{
	if (title != gTitle) { StrCopy(gTitle, sizeof(gTitle), title ? title : ""); }
	if (subtitle != gSubtitle) { StrCopy(gSubtitle, sizeof(gSubtitle), subtitle ? subtitle : ""); }
	if (!gWin) { return; }
	Caption(kTitle, gTitle, kTitleColour, gTitleFont);
	Caption(kSubtitle, gSubtitle, kSubtitleColour, gSubtitleFont);
	Layout();
}

void Keep(cISC4App* app)
{
	if (!gWin) { return; }
	void* parent = Target(app);
	if (!parent) { return; }
	void* p = Call<void*>(gWin, kGetParentWin);
	if (p != parent) {
		if (p) { Call<bool>(p, kChildRemove, gWin); }
		Call<bool>(parent, kChildAdd, gWin);
	}
	gW = Call<int32_t>(parent, kGetW);
	gH = Call<int32_t>(parent, kGetH);
	Layout();
	Call<bool>(gWin, kPullToFront);
}

void Hide()
{
	if (!gWin) { return; }
	Call<bool>(gWin, kHide);
	void* p = Call<void*>(gWin, kGetParentWin);
	if (p) { Call<bool>(p, kChildDestroy, gWin); }  // 1.1.0: closed as the game closes its windows
	Call<uint32_t>(gGen, 2);
	gGen = gWin = nullptr;
}

bool IsShown() { return gWin != nullptr; }

}  // namespace Loading
