#include "core/Win32Ime.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <imm.h>

namespace Win32Ime {

static int RaylibKeyToVirtualKey(int rk) {
    // ASCII letters A-Z (65..90) and digits 0-9 (48..57) match Win32 VK codes directly
    if (rk >= 65 && rk <= 90) return rk;
    if (rk >= 48 && rk <= 57) return rk;
    // Function keys F1..F12 (raylib 290..301 -> VK_F1..VK_F12)
    if (rk >= 290 && rk <= 301) return VK_F1 + (rk - 290);

    switch (rk) {
        case 32:  return VK_SPACE;
        case 39:  return VK_OEM_7;       // '
        case 44:  return VK_OEM_COMMA;   // ,
        case 45:  return VK_OEM_MINUS;   // -
        case 46:  return VK_OEM_PERIOD;  // .
        case 47:  return VK_OEM_2;       // /
        case 59:  return VK_OEM_1;       // ;
        case 61:  return VK_OEM_PLUS;    // =
        case 91:  return VK_OEM_4;       // [
        case 92:  return VK_OEM_5;       // backslash
        case 93:  return VK_OEM_6;       // ]
        case 96:  return VK_OEM_3;       // `
        case 256: return VK_ESCAPE;
        case 257: return VK_RETURN;
        case 258: return VK_TAB;
        case 259: return VK_BACK;
        case 262: return VK_RIGHT;
        case 263: return VK_LEFT;
        case 264: return VK_DOWN;
        case 265: return VK_UP;
        case 340: return VK_LSHIFT;
        case 341: return VK_LCONTROL;
        case 342: return VK_LMENU;
        case 344: return VK_RSHIFT;
        case 345: return VK_RCONTROL;
        case 346: return VK_RMENU;
        default:  return 0;
    }
}

void SetImeEnabled(void* nativeWindowHandle, bool enabled) {
    if (!nativeWindowHandle) return;
    HWND hwnd = static_cast<HWND>(nativeWindowHandle);
    if (!IsWindow(hwnd)) return;

    if (!enabled) {
        if (HIMC himc = ImmGetContext(hwnd)) {
            ImmNotifyIME(himc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(hwnd, himc);
        }
        ImmAssociateContextEx(hwnd, nullptr, 0);
    } else {
        ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT);
    }
}

bool IsRaylibKeyDownPhysical(int raylibKey) {
    int vk = RaylibKeyToVirtualKey(raylibKey);
    if (vk <= 0) return false;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

} // namespace Win32Ime

#else

namespace Win32Ime {

void SetImeEnabled(void* /*nativeWindowHandle*/, bool /*enabled*/) {}
bool IsRaylibKeyDownPhysical(int /*raylibKey*/) { return false; }

} // namespace Win32Ime

#endif
