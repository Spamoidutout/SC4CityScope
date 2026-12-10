#pragma once
// Confirmation box in the game's style (UI script of CityScope.dat, made with the Maxis window kit):
// 5 lines of text on a light panel, four buttons one above the other (0.9.28). Opened, closed and polled from OnIdle only; the mouse message only
// notes the button pressed then released.
#include "common.h"

class cIGZFrameWork;
class cISC4App;
class cIGZMessage2;

namespace Confirm {

const uint32_t kMouseMessage = 0xFA0C6390;  // to subscribe once (PostAppInit)

// false when the window cannot be made (CityScope.dat missing from Plugins).
bool Open(cIGZFrameWork* fw, cISC4App* app, const char* const lines[5], const char* const buttons[4]);
void Close();
bool IsOpen();
void OnMouseMessage(cIGZMessage2* msg);
int32_t Result();  // 0 = waiting, 1 to 4 = the button (from the top)

}  // namespace Confirm
