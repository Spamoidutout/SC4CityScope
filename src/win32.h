#pragma once
// Minimal Win32 declarations (no Windows SDK available in the build environment).
#include "sc4_types.h"

typedef void* HANDLE;
typedef void* HMODULE;
typedef int BOOL;
typedef unsigned long DWORD;
typedef long LONG;

#define WINAPI __stdcall
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define GENERIC_WRITE 0x40000000
#define FILE_SHARE_READ 0x00000001
#define CREATE_ALWAYS 2
#define OPEN_ALWAYS 4
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_END 2
#define PAGE_EXECUTE_READWRITE 0x40
#define MEM_COMMIT 0x1000
#define MEM_RESERVE 0x2000
#define HEAP_ZERO_MEMORY 0x00000008
#define DLL_PROCESS_ATTACH 1

struct SYSTEMTIME_ {
	uint16_t wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
};

struct VS_FIXEDFILEINFO_ {
	DWORD dwSignature, dwStrucVersion, dwFileVersionMS, dwFileVersionLS, dwProductVersionMS,
		dwProductVersionLS, dwFileFlagsMask, dwFileFlags, dwFileOS, dwFileType, dwFileSubtype,
		dwFileDateMS, dwFileDateLS;
};

extern "C" {
	__declspec(dllimport) DWORD WINAPI GetModuleFileNameA(HMODULE hModule, char* lpFilename, DWORD nSize);
	__declspec(dllimport) HANDLE WINAPI CreateFileA(const char* lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
		void* lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplateFile);
	__declspec(dllimport) BOOL WINAPI WriteFile(HANDLE hFile, const void* lpBuffer, DWORD nNumberOfBytesToWrite,
		DWORD* lpNumberOfBytesWritten, void* lpOverlapped);
	__declspec(dllimport) BOOL WINAPI FlushFileBuffers(HANDLE hFile);
	__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE hObject);
	__declspec(dllimport) BOOL WINAPI VirtualProtect(void* lpAddress, size_t dwSize, DWORD flNewProtect, DWORD* lpflOldProtect);
	__declspec(dllimport) void* WINAPI VirtualAlloc(void* lpAddress, size_t dwSize, DWORD flAllocationType, DWORD flProtect);
	__declspec(dllimport) BOOL WINAPI FlushInstructionCache(HANDLE hProcess, const void* lpBaseAddress, size_t dwSize);
	__declspec(dllimport) HANDLE WINAPI GetCurrentProcess(void);
	__declspec(dllimport) BOOL WINAPI TerminateProcess(HANDLE hProcess, unsigned int uExitCode);  // 1.1.0: exit guard
	__declspec(dllimport) HMODULE WINAPI GetModuleHandleA(const char* lpModuleName);  // test28
	__declspec(dllimport) void* WINAPI GetProcAddress(HMODULE hModule, const char* lpProcName);  // test28
	struct MEMORYSTATUS { DWORD dwLength, dwMemoryLoad; size_t dwTotalPhys, dwAvailPhys, dwTotalPageFile, dwAvailPageFile, dwTotalVirtual, dwAvailVirtual; };
	__declspec(dllimport) void WINAPI GlobalMemoryStatus(MEMORYSTATUS* lpBuffer);  // test26: address space left
	__declspec(dllimport) HANDLE WINAPI GetProcessHeap(void);
	__declspec(dllimport) void* WINAPI HeapAlloc(HANDLE hHeap, DWORD dwFlags, size_t dwBytes);
	__declspec(dllimport) void* WINAPI HeapReAlloc(HANDLE hHeap, DWORD dwFlags, void* lpMem, size_t dwBytes);
	__declspec(dllimport) BOOL WINAPI HeapFree(HANDLE hHeap, DWORD dwFlags, void* lpMem);
	__declspec(dllimport) void WINAPI GetLocalTime(SYSTEMTIME_* lpSystemTime);
	__declspec(dllimport) BOOL WINAPI QueryPerformanceCounter(int64_t* lpPerformanceCount);
	__declspec(dllimport) BOOL WINAPI QueryPerformanceFrequency(int64_t* lpFrequency);
	__declspec(dllimport) DWORD WINAPI GetPrivateProfileStringA(const char* lpAppName, const char* lpKeyName,
		const char* lpDefault, char* lpReturnedString, DWORD nSize, const char* lpFileName);
	__declspec(dllimport) unsigned int WINAPI GetPrivateProfileIntA(const char* lpAppName, const char* lpKeyName,
		int nDefault, const char* lpFileName);
	__declspec(dllimport) BOOL WINAPI WritePrivateProfileStringA(const char* lpAppName, const char* lpKeyName,
		const char* lpString, const char* lpFileName);
	__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE hLibModule);

	// user32
	__declspec(dllimport) int __cdecl wsprintfA(char* buffer, const char* format, ...);
	__declspec(dllimport) int WINAPI wvsprintfA(char* buffer, const char* format, __builtin_va_list args);

	// version
	__declspec(dllimport) DWORD WINAPI GetFileVersionInfoSizeA(const char* lptstrFilename, DWORD* lpdwHandle);
	__declspec(dllimport) BOOL WINAPI GetFileVersionInfoA(const char* lptstrFilename, DWORD dwHandle, DWORD dwLen, void* lpData);
	__declspec(dllimport) BOOL WINAPI VerQueryValueA(const void* pBlock, const char* lpSubBlock, void** lplpBuffer, unsigned int* puLen);
}
