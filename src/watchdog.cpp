#include "watchdog.h"

extern "C" {
	__declspec(dllimport) HANDLE WINAPI CreateThread(void*, size_t, DWORD(WINAPI*)(void*), void*, DWORD, DWORD*);
	__declspec(dllimport) DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
	__declspec(dllimport) HANDLE WINAPI OpenThread(DWORD access, BOOL inherit, DWORD id);
	__declspec(dllimport) DWORD WINAPI SuspendThread(HANDLE);
	__declspec(dllimport) DWORD WINAPI ResumeThread(HANDLE);
	__declspec(dllimport) BOOL WINAPI GetThreadContext(HANDLE, void*);
	__declspec(dllimport) DWORD WINAPI GetCurrentThreadId(void);
	__declspec(dllimport) size_t WINAPI VirtualQuery(const void*, void*, size_t);
	__declspec(dllimport) DWORD WINAPI GetTickCount(void);
	__declspec(dllimport) void WINAPI Sleep(DWORD);
	__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
	extern uint8_t __ImageBase;
}

namespace Watchdog {
namespace {

const DWORD kStallMs = 5000;
const uintptr_t kGameTextBegin = 0x401000, kGameTextEnd = 0xA80000;

volatile LONG gBeats = 0;
volatile LONG gArmed = 0;
volatile DWORD gMainId = 0;
volatile int32_t gWhere = kNone;
bool gStarted = false;

struct Crumb { DWORD tick; char kind; signed char zoom; float v[6]; };
const int32_t kCrumbs = 12;
Crumb gCrumbs[kCrumbs];
volatile LONG gCrumbNext = 0;

struct MemInfo { void* base; void* allocBase; DWORD allocProtect; size_t size; DWORD state, protect, type; };

const char* WhereName(int32_t w)
{
	switch (w) {
	case kJumpTo: return "camera jump (JumpTo)";
	case kScrollLimit: return "scroll limit";
	case kDraw: return "drawing the neighbors";
	case kMouse: return "mouse over the neighbors";
	case kCheat: return "cheat code";
	default: return "none";
	}
}

uintptr_t DllBegin() { return reinterpret_cast<uintptr_t>(&__ImageBase); }
uintptr_t DllEnd()
{
	const uint8_t* b = &__ImageBase;
	const uint32_t pe = *reinterpret_cast<const uint32_t*>(b + 0x3C);
	return DllBegin() + *reinterpret_cast<const uint32_t*>(b + pe + 0x50);  // SizeOfImage
}

// "0x007CC7B0" or "CityScope+0x1A2B"
void Where(char* out, uintptr_t a)
{
	if (a >= DllBegin() && a < DllEnd()) { wsprintfA(out, "CityScope+0x%X", static_cast<unsigned>(a - DllBegin())); }
	else { wsprintfA(out, "0x%08X", static_cast<unsigned>(a)); }
}

// tenths, signed, for the log (wsprintf has no floats)
void Tenths(char* out, float v)
{
	if (!(v == v)) { StrCopy(out, 8, "nan"); return; }
	if (v > 2e9f || v < -2e9f) { StrCopy(out, 8, "huge"); return; }
	const int32_t t = static_cast<int32_t>(v * 10.0f + (v >= 0 ? 0.5f : -0.5f));
	const int32_t a = t < 0 ? -t : t;
	wsprintfA(out, "%s%d.%d", t < 0 ? "-" : "", a / 10, a % 10);
}

// Is the code just before `a` a call (so that `a` is a return address)? e8 rel32, ff /2 forms of 2, 3, 6 or 7 bytes.
bool AfterCall(uintptr_t a)
{
	const uint8_t* p = reinterpret_cast<const uint8_t*>(a);
	if (p[-5] == 0xE8) { return true; }
	if (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10 && (p[-1] & 0xC0) == 0xC0) { return true; }   // call reg
	if (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10 && (p[-1] & 0xC7) < 0x08 && (p[-1] & 7) != 4 && (p[-1] & 7) != 5) { return true; }  // call [reg]
	if (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10 && (p[-2] & 0xC0) == 0x40) { return true; }    // call [reg + d8]
	if (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10 && ((p[-5] & 0xC0) == 0x80 || (p[-5] & 0xC7) == 0x05)) { return true; }  // call [reg + d32] / [abs]
	if (p[-7] == 0xFF && (p[-6] & 0x38) == 0x10 && (p[-6] & 0xC0) == 0x80 && (p[-6] & 7) == 4) { return true; }  // call [sib + d32]
	if (p[-4] == 0xFF && (p[-3] & 0x38) == 0x10 && (p[-3] & 0xC0) == 0x40 && (p[-3] & 7) == 4) { return true; }  // call [sib + d8]
	return false;
}

void Report(DWORD stalledMs)
{
	const DWORD id = gMainId;
	HANDLE h = id ? OpenThread(0x0002 | 0x0008 | 0x0040, 0, id) : nullptr;  // suspend/resume, get context, query
	if (!h) { Log("Watchdog: the game has not responded for %u s (main thread not reachable).", static_cast<unsigned>(stalledMs / 1000)); return; }
	alignas(16) static uint8_t context[0x2CC];
	memset(context, 0, sizeof(context));
	*reinterpret_cast<DWORD*>(context) = 0x10001;  // CONTEXT_i386 | CONTEXT_CONTROL
	uintptr_t returns[24];
	int32_t returnCount = 0;
	Crumb crumbs[kCrumbs];
	LONG crumbNext = 0;
	int32_t where = kNone;
	uintptr_t eip = 0, esp = 0;
	bool got = false;
	if (SuspendThread(h) != static_cast<DWORD>(-1)) {
		if (GetThreadContext(h, context)) {
			got = true;
			eip = *reinterpret_cast<DWORD*>(context + 0xB8);
			esp = *reinterpret_cast<DWORD*>(context + 0xC4);
			MemInfo mi;
			if (esp && VirtualQuery(reinterpret_cast<const void*>(esp), &mi, sizeof(mi)) == sizeof(mi) && mi.state == 0x1000) {
				const uintptr_t end = reinterpret_cast<uintptr_t>(mi.base) + mi.size;
				const uintptr_t stop = (end - esp > 64 * 1024) ? esp + 64 * 1024 : end;
				int32_t game = 0;
				for (uintptr_t p = esp & ~3u; p + 4 <= stop && returnCount < 24; p += 4) {
					const uintptr_t v = *reinterpret_cast<const uint32_t*>(p);
					const bool inDll = v >= DllBegin() + 0x1000 && v < DllEnd();
					const bool inGame = v >= kGameTextBegin && v < kGameTextEnd;
					if ((inDll || (inGame && game < 16)) && AfterCall(v)) { returns[returnCount++] = v; if (inGame) { ++game; } }
				}
			}
		}
		for (int32_t i = 0; i < kCrumbs; ++i) { crumbs[i] = gCrumbs[i]; }
		crumbNext = gCrumbNext;
		where = gWhere;
		ResumeThread(h);
	}
	CloseHandle(h);
	// logged only once the main thread runs again (Log takes a lock the main thread may hold)
	char at[40] = "?";
	if (got) { Where(at, eip); }
	Log("Watchdog: the game has not responded for %u s. Main thread at %s; inside CityScope: %s.", static_cast<unsigned>(stalledMs / 1000), at, WhereName(where));
	if (returnCount > 0) {
		char line[900];
		int32_t n = wsprintfA(line, "Watchdog: code addresses on its stack (most recent first):");
		for (int32_t i = 0; i < returnCount && n < 860; ++i) { char a[40]; Where(a, returns[i]); n += wsprintfA(line + n, " %s", a); }
		Log("%s", line);
	}
	const DWORD now = GetTickCount();
	for (int32_t k = 0; k < kCrumbs; ++k) {
		const Crumb& c = crumbs[(crumbNext + k) % kCrumbs];
		if (c.kind == 0) { continue; }
		char v[6][24];
		for (int i = 0; i < 6; ++i) { Tenths(v[i], c.v[i]); }
		if (c.kind == 'J') {
			Log("Watchdog: %u ms before: camera jump at zoom %d: asked (%s, %s) m => kept (%s, %s) m.", static_cast<unsigned>(now - c.tick), c.zoom + 1, v[0], v[1], v[4], v[5]);
		}
		else {
			Log("Watchdog: %u ms before: scroll limit at zoom %d: from (%s, %s) to (%s, %s) => (%s, %s) (camera plane).", static_cast<unsigned>(now - c.tick),
				c.zoom + 1, v[0], v[1], v[2], v[3], v[4], v[5]);
		}
	}
}

volatile LONG gStop = 0;   // 0.9.27
HANDLE gThread = nullptr;

DWORD WINAPI Run(void*)
{
	LONG last = gBeats;
	DWORD lastChange = GetTickCount();
	bool reported = false;
	while (!gStop) {
		Sleep(250);
		if (gStop) { break; }
		const LONG b = gBeats;
		const DWORD now = GetTickCount();
		if (b != last) {
			if (reported) { Log("Watchdog: the game responds again after %u s (a long save or load is normal; a freeze is not).", static_cast<unsigned>((now - lastChange) / 1000)); }
			last = b;
			lastChange = now;
			reported = false;
			continue;
		}
		if (!gArmed) { lastChange = now; continue; }
		if (!reported && now - lastChange >= kStallMs) {
			reported = true;
			Report(now - lastChange);
		}
	}
	return 0;
}

}  // namespace

void Start()
{
	if (gStarted) { return; }
	gStarted = true;
	gMainId = GetCurrentThreadId();
	gThread = CreateThread(nullptr, 64 * 1024, Run, nullptr, 0, nullptr);  // 0.9.27: handle kept, to wait for its end
	if (gThread) { Log("Watchdog: watching for freezes in the city view (5 s)."); }
}

void Beat()
{
	gMainId = GetCurrentThreadId();
	++gBeats;
}

void Arm(bool on) { gArmed = on ? 1 : 0; }

void Stop()
{
	gArmed = 0;
	gStop = 1;
	if (!gThread) { return; }
	const bool ended = WaitForSingleObject(gThread, 1000) == 0;
	CloseHandle(gThread);
	gThread = nullptr;
	Log("  watchdog thread %s.", ended ? "ended" : "STILL RUNNING after 1 s");
}

void Trace(char kind, int32_t zoom, const float* a, const float* b, const float* c)
{
	const LONG i = gCrumbNext;
	Crumb& k = gCrumbs[i % kCrumbs];
	k.tick = GetTickCount();
	k.kind = kind;
	k.zoom = static_cast<signed char>(zoom);
	const float* src[3] = { a, b, c };
	for (int j = 0; j < 3; ++j) { k.v[j * 2] = src[j] ? src[j][0] : 0.0f; k.v[j * 2 + 1] = src[j] ? src[j][1] : 0.0f; }
	gCrumbNext = (i + 1) % kCrumbs;
}

int32_t Enter(int32_t where) { const int32_t p = gWhere; gWhere = where; return p; }
void Leave(int32_t previous) { gWhere = previous; }

}  // namespace Watchdog
