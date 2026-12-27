#pragma once
// 0.9.19: freeze detector. The game's main thread beats (OnIdle); when armed (a city open, no traversal) and no beat
// came for 5 s, a background thread suspends the main thread for a moment, notes where it is (instruction pointer and
// return addresses on its stack, in the game or in CityScope), resumes it, and logs that with the last camera moves.
// When the beats come back, the length of the stall is logged (a long save or load is not a freeze).
#include "common.h"

namespace Watchdog {

void Start();       // once, from the main thread
void Beat();        // main thread, every OnIdle
void Arm(bool on);  // watch only when on
void Stop();        // 0.9.27: when the game quits: its thread ends (waited for 1 s at most)
// 1.1.0 (exit guard): where the game's main thread is now ("Main thread at 0x...; code addresses on its stack: ..."),
// without logging (the caller writes it)
void DescribeMainThread(char* out, size_t cap);
// 1.1.0: a window CityScope made (main thread), named if the game hangs on it at its exit (the latest 32 kept)
void NoteWindow(const void* win, const char* what);
// 1.1.0 (exit guard): when the game's loop over a window's children (exe 0x99DD6F) never ends, the child it
// cannot remove (its pointer is the argument of the call that returns to 0x99DD9E), its table and ID, the window
// manager's deferral, its parents up to the root, which of them CityScope made. "" when that loop is not on the stack.
void DescribeStuckWindow(char* out, size_t cap);

// Breadcrumbs (main thread): kind 'J' JumpTo, 'S' scroll limit; zoom index; three 2D points.
void Trace(char kind, int32_t zoom, const float* a, const float* b, const float* c);

// Where the main thread is in CityScope (0 = not in a CityScope detour). Returns the previous value.
int32_t Enter(int32_t where);
void Leave(int32_t previous);
enum Where { kNone = 0, kJumpTo = 1, kScrollLimit = 2, kDraw = 3, kMouse = 4, kCheat = 5 };

}  // namespace Watchdog
