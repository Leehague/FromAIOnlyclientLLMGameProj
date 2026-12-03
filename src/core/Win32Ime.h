#pragma once

// Isolated Windows IME & physical virtual-key helper.
// Kept separate from raylib.h to avoid Win32/raylib symbol collisions (CloseWindow, Rectangle, DrawText, etc.).
namespace Win32Ime {

// Associates or disassociates the Win32 IME context on the given native window handle (HWND).
// Disable during gameplay & key-rebinding so Windows Korean IME does not convert WASD/K/Q into VK_PROCESSKEY.
// Enable only while a text input field (e.g. lobby character name) is focused.
void SetImeEnabled(void* nativeWindowHandle, bool enabled);

// Direct physical key state fallback (GetAsyncKeyState) mapped from raylib KEY_* numeric codes.
// Returns false on non-Windows platforms or unmapped key codes.
bool IsRaylibKeyDownPhysical(int raylibKey);

} // namespace Win32Ime
