#pragma once

#include <array>
#include <cstdint>
#include <string>

// Windows <excpt.h> (pulled in by <windows.h>) defines `exception_code` as an
// alias for `_exception_code`, which collides with `FaultReport::exception_code`.
#ifdef exception_code
#  undef exception_code
#endif

namespace vise::core {

// Captures details of an unhandled hardware/OS fault intercepted while
// executing a guarded callback.
struct FaultReport {
    bool faulted = false;
    std::uint32_t exception_code = 0;
    std::uint64_t exception_address = 0;
    std::uint64_t module_base = 0;
    std::uint64_t module_rva = 0;
    std::array<char, 128> module_name{};
};

using GuardedFn = void (*)(void* user);

// Invokes fn(user) inside a platform fault boundary.
// On Windows (MSVC), catches structured exceptions via SEH while allowing
// debugger exceptions (EXCEPTION_BREAKPOINT, EXCEPTION_SINGLE_STEP) to
// propagate normally, and resolves the faulting module base, RVA, and UTF-8
// basename using KERNEL32.dll APIs only.
// On non-Windows platforms, invokes fn(user) directly and returns faulted=false.
// A null fn is a no-op and returns faulted=false.
FaultReport invoke_guarded(GuardedFn fn, void* user) noexcept;

// Returns a short, stable snake_case identifier for a Windows exception code
// (for example "access_violation" or "int_divide_by_zero"), or
// "unknown_exception" for unrecognized codes.
const char* fault_code_name(std::uint32_t exception_code) noexcept;

// Formats a FaultReport into a single-line human-readable summary such as
// "access_violation (0xC0000005) at vise_fault_guard_tests.exe+0x1234".
std::string format_fault_report(const FaultReport& report);

} // namespace vise::core
