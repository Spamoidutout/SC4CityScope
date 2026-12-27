#include "common.h"

HMODULE gThisModule = nullptr;

// ---- memory -------------------------------------------------------------

void* MemAlloc(size_t size) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size); }
void* MemRealloc(void* p, size_t size)
{
	if (!p) { return MemAlloc(size); }
	return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, size);
}
void MemFree(void* p) { if (p) { HeapFree(GetProcessHeap(), 0, p); } }

// ---- strings ------------------------------------------------------------

size_t StrLen(const char* s)
{
	size_t n = 0;
	while (s[n]) { ++n; }
	return n;
}

void StrCopy(char* dest, size_t destSize, const char* src)
{
	if (destSize == 0) { return; }
	size_t i = 0;
	for (; i + 1 < destSize && src[i]; ++i) { dest[i] = src[i]; }
	dest[i] = '\0';
}

void StrAppend(char* dest, size_t destSize, const char* src)
{
	size_t len = StrLen(dest);
	if (len < destSize) { StrCopy(dest + len, destSize - len, src); }
}

static char ToLower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool StrEqualsNoCase(const char* a, const char* b)
{
	while (*a && *b) {
		if (ToLower(*a) != ToLower(*b)) { return false; }
		++a; ++b;
	}
	return *a == *b;
}

// ---- paths --------------------------------------------------------------

void GetPathNextToDll(char* dest, size_t destSize, const char* fileName)
{
	char modulePath[520];
	DWORD len = GetModuleFileNameA(gThisModule, modulePath, sizeof(modulePath));
	if (len == 0 || len >= sizeof(modulePath)) {
		StrCopy(dest, destSize, fileName);
		return;
	}
	// cut after the last backslash
	int cut = -1;
	for (DWORD i = 0; i < len; ++i) {
		if (modulePath[i] == '\\' || modulePath[i] == '/') { cut = static_cast<int>(i); }
	}
	modulePath[cut + 1] = '\0';
	StrCopy(dest, destSize, modulePath);
	StrAppend(dest, destSize, fileName);
}

// ---- log ----------------------------------------------------------------

static HANDLE sLogFile = INVALID_HANDLE_VALUE;

void LogOpen(const char* fileName)
{
	char path[600];
	GetPathNextToDll(path, sizeof(path), fileName);
	sLogFile = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (sLogFile != INVALID_HANDLE_VALUE) {
		static const uint8_t bom[3] = { 0xEF, 0xBB, 0xBF }; // UTF-8, so that Notepad shows accents correctly
		DWORD written = 0;
		WriteFile(sLogFile, bom, 3, &written, nullptr);
	}
}

extern "C" {
	__declspec(dllimport) LONG WINAPI InterlockedExchange(volatile LONG*, LONG);
	__declspec(dllimport) void WINAPI Sleep(DWORD);
	__declspec(dllimport) DWORD WINAPI GetTickCount(void);
}
static volatile LONG sLogLock = 0;  // Log is also called from the map assembly threads

void Log(const char* format, ...)
{
	if (sLogFile == INVALID_HANDLE_VALUE) { return; }
	while (InterlockedExchange(&sLogLock, 1)) { Sleep(0); }

	char line[1100];
	SYSTEMTIME_ t;
	GetLocalTime(&t);
	int n = wsprintfA(line, "%02u:%02u:%02u.%03u  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);

	__builtin_va_list args;
	__builtin_va_start(args, format);
	n += wvsprintfA(line + n, format, args); // wvsprintfA writes at most 1024 chars
	__builtin_va_end(args);

	line[n++] = '\r';
	line[n++] = '\n';
	DWORD written = 0;
	WriteFile(sLogFile, line, static_cast<DWORD>(n), &written, nullptr);
	FlushFileBuffers(sLogFile); // keep the log complete even if the game crashes right after
	InterlockedExchange(&sLogLock, 0);
}

void LogTry(const char* text, uint32_t waitMs)
{
	if (sLogFile == INVALID_HANDLE_VALUE) { return; }
	const DWORD start = GetTickCount();
	bool locked = false;
	while (!(locked = InterlockedExchange(&sLogLock, 1) == 0) && GetTickCount() - start < waitMs) { Sleep(1); }
	char line[1100];
	SYSTEMTIME_ t;
	GetLocalTime(&t);
	int n = wsprintfA(line, "%02u:%02u:%02u.%03u  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
	for (const char* p = text; *p && n < 1090; ++p) { line[n++] = *p; }
	line[n++] = '\r';
	line[n++] = '\n';
	DWORD written = 0;
	WriteFile(sLogFile, line, static_cast<DWORD>(n), &written, nullptr);
	FlushFileBuffers(sLogFile);
	if (locked) { InterlockedExchange(&sLogLock, 0); }
}

void LogHexBytes(const char* label, const void* address, size_t count)
{
	char buffer[200];
	const uint8_t* p = static_cast<const uint8_t*>(address);
	int n = 0;
	for (size_t i = 0; i < count && n < 180; ++i) {
		n += wsprintfA(buffer + n, "%02X ", p[i]);
	}
	buffer[n] = '\0';
	Log("%s 0x%08X : %s", label, reinterpret_cast<uintptr_t>(address), buffer);
}

// ---- game version -------------------------------------------------------
// Same logic as SC4Fix / memo33's thumbnail fix: file version 1.1.x.y -> x, with a fallback sentinel byte.

uint16_t DetectGameVersion()
{
	char exePath[520];
	if (GetModuleFileNameA(nullptr, exePath, sizeof(exePath)) != 0) {
		DWORD handle = 0;
		DWORD size = GetFileVersionInfoSizeA(exePath, &handle);
		if (size > 0) {
			void* data = MemAlloc(size);
			if (data) {
				VS_FIXEDFILEINFO_* info = nullptr;
				unsigned int infoLen = 0;
				uint16_t version = 0;
				if (GetFileVersionInfoA(exePath, 0, size, data)
					&& VerQueryValueA(data, "\\", reinterpret_cast<void**>(&info), &infoLen)
					&& info && infoLen >= sizeof(VS_FIXEDFILEINFO_) && info->dwSignature == 0xFEEF04BD) {
					uint32_t major = info->dwFileVersionMS >> 16;
					uint32_t minor = info->dwFileVersionMS & 0xFFFF;
					uint32_t revision = info->dwFileVersionLS >> 16;
					if (major == 1 && minor == 1) { version = static_cast<uint16_t>(revision); }
				}
				MemFree(data);
				if (version != 0) { return version; }
			}
		}
	}

	// Fallback used by SC4Fix: a byte that differs between the known builds.
	const uint8_t sentinel = *reinterpret_cast<const volatile uint8_t*>(0x6E5000);
	switch (sentinel) {
	case 0x8B: return 610;
	case 0xFF: return 638;
	case 0x24: return 640;
	case 0x0F: return 641;
	default:   return 0;
	}
}
