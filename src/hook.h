#pragma once
#include "common.h"

// Redirects the first instructions of `target` to `detour` and builds a trampoline
// that runs the overwritten instructions and jumps back, so that the original
// function can still be called through *outTrampoline.
// The prologue is decoded at run time (HDE32), which also lets this hook chain
// correctly if another plugin already placed a 5-byte jump at `target`.
// Returns false (and logs why) without modifying anything if the prologue cannot be relocated safely.
bool InstallEntryHook(uintptr_t target, void* detour, void** outTrampoline);

// Decodes and logs the first instructions at `address` (diagnostics only, read-only).
void LogPrologue(uintptr_t address);
