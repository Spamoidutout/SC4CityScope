#pragma once
// 0.9.27: loading screen of the traversals (UI script 0x2 of CityScope.dat): the game's background texture over
// the whole game window, two lines of text in the middle, as the game's own loading screen. Shown when a traversal opens its first city, kept on top of the
// region and city views (Keep, from OnIdle), hidden when the traversal ends. The photos are not affected: the thumbnail
// renderer reads the frame right after the 3D view is redrawn, before the interface is drawn over it.
#include "common.h"

class cIGZFrameWork;
class cISC4App;

namespace Loading {

bool Show(cIGZFrameWork* fw, cISC4App* app);  // false when the window cannot be made (CityScope.dat missing or old)
void SetText(const char* title, const char* subtitle);  // two lines, as the game's loading screen
void Keep(cISC4App* app);                      // on top, over the whole game window, after view changes
void Hide();
bool IsShown();

}  // namespace Loading
