#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vise::luau {

// Button bits. The low 16 are the documented XInput `wButtons` layout; the two above them are
// ours, so the analog triggers can be asked about like any other button ("LT" / "RT").
inline constexpr std::uint32_t pad_dpad_up = 0x0001u;
inline constexpr std::uint32_t pad_dpad_down = 0x0002u;
inline constexpr std::uint32_t pad_dpad_left = 0x0004u;
inline constexpr std::uint32_t pad_dpad_right = 0x0008u;
inline constexpr std::uint32_t pad_start = 0x0010u;
inline constexpr std::uint32_t pad_back = 0x0020u;
inline constexpr std::uint32_t pad_left_stick = 0x0040u;
inline constexpr std::uint32_t pad_right_stick = 0x0080u;
inline constexpr std::uint32_t pad_left_shoulder = 0x0100u;
inline constexpr std::uint32_t pad_right_shoulder = 0x0200u;
inline constexpr std::uint32_t pad_a = 0x1000u;
inline constexpr std::uint32_t pad_b = 0x2000u;
inline constexpr std::uint32_t pad_x = 0x4000u;
inline constexpr std::uint32_t pad_y = 0x8000u;
inline constexpr std::uint32_t pad_left_trigger = 0x10000u;
inline constexpr std::uint32_t pad_right_trigger = 0x20000u;

// Axis order in PadState::axes.
inline constexpr std::size_t pad_axis_lx = 0u;
inline constexpr std::size_t pad_axis_ly = 1u;
inline constexpr std::size_t pad_axis_rx = 2u;
inline constexpr std::size_t pad_axis_ry = 3u;
inline constexpr std::size_t pad_axis_lt = 4u;
inline constexpr std::size_t pad_axis_rt = 5u;
inline constexpr std::size_t pad_axis_count = 6u;

struct PadState {
    bool connected = false;
    std::uint32_t buttons = 0u;
    // Sticks in [-1, 1] with the dead zone removed (up and right are positive);
    // triggers in [0, 1].
    std::array<float, pad_axis_count> axes{};

    bool operator==(const PadState&) const = default;
};

// Resolves a case-insensitive button name ("A", "LB", "DPAD_UP", "LT", "START", ... and the
// PlayStation names "CROSS", "L1", "R2", "OPTIONS", ...) to its button bit, or 0 if unknown.
std::uint32_t resolve_pad_button(std::string_view name) noexcept;

// Resolves a case-insensitive axis name ("LX", "LY", "RX", "RY", "LT", "RT") to its index in
// PadState::axes, or -1 if unknown.
int resolve_pad_axis(std::string_view name) noexcept;

// Turns one raw XInput gamepad report into a PadState: removes the stick dead zones, scales
// to [-1, 1] / [0, 1], and sets the trigger button bits past the trigger threshold.
PadState make_pad_state(std::uint16_t buttons, std::uint8_t left_trigger,
                        std::uint8_t right_trigger, std::int16_t lx, std::int16_t ly,
                        std::int16_t rx, std::int16_t ry) noexcept;

// Turns pad polling on (the first call also polls at once). Until a script asks about the
// pad, poll_pad_backend() does nothing.
void request_pad_polling() noexcept;

// Reads the pad once per tick. On Windows this calls `XInputGetState` from the XInput module
// the process has already loaded (in the game: VISE's own `xinput1_4.dll`), so scripts read
// the state the game reads: the physical pad or the vise-mnk virtual pad, minus the buttons
// vise-menu masks while it is open. No XInput module is ever loaded for this. Elsewhere, and
// when no such module is loaded, the pad reads as not connected.
void poll_pad_backend() noexcept;

// The state the last poll read.
const PadState& current_pad_state() noexcept;

// Forgets the polled state on plugin shutdown.
void shutdown_pad_backend() noexcept;

} // namespace vise::luau
