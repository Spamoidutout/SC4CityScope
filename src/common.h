#pragma once
#include "win32.h"

extern "C" void* __cdecl memset(void* dest, int value, size_t count);
extern "C" void* __cdecl memcpy(void* dest, const void* src, size_t count);
extern "C" void* __cdecl memmove(void* dest, const void* src, size_t count);

// ---- memory -------------------------------------------------------------
void* MemAlloc(size_t size);
void* MemRealloc(void* p, size_t size);
void MemFree(void* p);

// ---- strings ------------------------------------------------------------
size_t StrLen(const char* s);
void StrCopy(char* dest, size_t destSize, const char* src);
void StrAppend(char* dest, size_t destSize, const char* src);
bool StrEqualsNoCase(const char* a, const char* b);

// ---- paths --------------------------------------------------------------
// Fills `dest` with "<folder of this DLL>\<fileName>".
void GetPathNextToDll(char* dest, size_t destSize, const char* fileName);
extern HMODULE gThisModule;

// ---- log ----------------------------------------------------------------
void LogOpen(const char* fileName);
void Log(const char* format, ...);
// 1.1.0: a fixed line, waiting at most waitMs for the log's lock (then written anyway): the exit guard and the DLL
// unloading, where the thread holding the lock may be stopped for good
void LogTry(const char* text, uint32_t waitMs);
void LogHexBytes(const char* label, const void* address, size_t count);

// ---- game version -------------------------------------------------------
// Returns 641 for SimCity 4 1.1.641, the revision number for other 1.1.x builds, 0 if unknown.
uint16_t DetectGameVersion();
