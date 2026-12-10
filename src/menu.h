#pragma once
// test22: the CityScope button of the region view, bottom right, and its menu (UI scripts 0x4 and 0x5 of CityScope.dat).
// Left click: the menu opens or closes. The right click is read by the DLL from the game's mouse messages
// (ButtonContains). The pictures are the game's own, named by their key: the menu background is turned upside down in
// memory (the one of the game's top right menu), nothing of the game is copied into CityScope.dat.
#include "common.h"

class cIGZFrameWork;

namespace Menu {

enum Action { kNeighbours = 1, kRegion = 2, kFull = 3, kMap = 4, kRotations = 5 };
typedef void (*ActionHandler)(int action, const char* source);

// regionRoot: the region view's window (0xEA659793), which holds both windows. False: CityScope.dat missing or old.
bool Attach(cIGZFrameWork* fw, void* regionRoot, ActionHandler handler, char* report, size_t reportSize);
void Detach();  // when the region view closes

// Each idle tick in the region view: placed again from the corner when the view changes size, items greyed while
// CityScope is busy, icon of the view rotations (south view only / four views). test23: the "open the html map" item
// also greyed while the region has no finished map; the view rotations are never greyed (no grey icon: a click while
// CityScope is busy reaches the handler, which refuses it).
void Update(bool busy, bool fourViews, bool mapReady);
bool IsAttached();

bool ButtonContains(int32_t x, int32_t y);  // a point of the screen on the CityScope button (right click)
bool IsOpen();

}  // namespace Menu
