#pragma once

#include <string_view>

namespace vise::luau {

// Resolves a case-insensitive friendly key name (e.g. "F7", "W", "SPACE", "SHIFT",
// "NUMPAD5", "CTRL", "ENTER") to a Win32 virtual-key code in [0, 255], or -1 if unknown.
int resolve_virtual_key(std::string_view name) noexcept;

// Dynamically resolves user32.dll (GetAsyncKeyState + GetForegroundWindow +
// GetWindowThreadProcessId) via KERNEL32.dll on Windows so vise-luau.asi keeps
// strictly KERNEL32.dll-only static imports. Returns false when the current process
// is not foreground, when vk is out of range, or on non-Windows platforms.
bool is_virtual_key_down_foreground(int vk) noexcept;

} // namespace vise::luau
