#include <vise/fault_guard.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#if defined(_WIN32) && defined(_MSC_VER)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  ifdef exception_code
#    undef exception_code
#  endif
#endif

namespace vise::core {
namespace {

#if defined(_WIN32) && defined(_MSC_VER)

static_assert(static_cast<std::uint32_t>(EXCEPTION_ACCESS_VIOLATION) == 0xC0000005u);
static_assert(static_cast<std::uint32_t>(EXCEPTION_INT_DIVIDE_BY_ZERO) == 0xC0000094u);
static_assert(static_cast<std::uint32_t>(EXCEPTION_ILLEGAL_INSTRUCTION) == 0xC000001Du);
static_assert(static_cast<std::uint32_t>(EXCEPTION_STACK_OVERFLOW) == 0xC00000FDu);
static_assert(static_cast<std::uint32_t>(EXCEPTION_PRIV_INSTRUCTION) == 0xC0000096u);
static_assert(static_cast<std::uint32_t>(EXCEPTION_BREAKPOINT) == 0x80000003u);
static_assert(static_cast<std::uint32_t>(EXCEPTION_SINGLE_STEP) == 0x80000004u);

struct CapturedFault {
    std::uint32_t exception_code = 0;
    std::uintptr_t exception_address = 0;
};

LONG seh_filter(EXCEPTION_POINTERS* info, CapturedFault* out) noexcept
{
    if (!info || !info->ExceptionRecord)
        return EXCEPTION_CONTINUE_SEARCH;

    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_BREAKPOINT || code == EXCEPTION_SINGLE_STEP)
        return EXCEPTION_CONTINUE_SEARCH;

    if (out) {
        out->exception_code = static_cast<std::uint32_t>(code);
        out->exception_address =
            reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

// Isolated SEH helper containing no objects requiring C++ stack unwinding.
__declspec(noinline) bool invoke_seh_raw(GuardedFn fn, void* user, CapturedFault* out) noexcept
{
    __try {
        fn(user);
        return false;
    } __except (seh_filter(GetExceptionInformation(), out)) {
        return true;
    }
}

void copy_utf8_basename(const wchar_t* wide_path,
                        std::size_t wide_len,
                        std::array<char, 128>& out_name) noexcept
{
    out_name.fill('\0');
    if (!wide_path || wide_len == 0u)
        return;

    std::size_t base_start = 0u;
    for (std::size_t i = wide_len; i > 0u; --i) {
        const wchar_t ch = wide_path[i - 1u];
        if (ch == L'\\' || ch == L'/') {
            base_start = i;
            break;
        }
    }

    const wchar_t* base_ptr = wide_path + base_start;
    const std::size_t base_len = wide_len - base_start;
    if (base_len == 0u)
        return;

    const int max_direct = static_cast<int>(out_name.size() - 1u);
    const int direct_written = WideCharToMultiByte(
        CP_UTF8,
        0,
        base_ptr,
        static_cast<int>(base_len),
        out_name.data(),
        max_direct,
        nullptr,
        nullptr);
    if (direct_written > 0) {
        out_name[static_cast<std::size_t>(direct_written)] = '\0';
        return;
    }

    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        out_name[0] = '\0';
        return;
    }

    std::array<char, 512> staging{};
    const int staged_written = WideCharToMultiByte(
        CP_UTF8,
        0,
        base_ptr,
        static_cast<int>(base_len),
        staging.data(),
        static_cast<int>(staging.size() - 1u),
        nullptr,
        nullptr);
    if (staged_written <= 0) {
        out_name[0] = '\0';
        return;
    }

    std::size_t copy_len = out_name.size() - 1u;
    const auto staged_size = static_cast<std::size_t>(staged_written);
    if (copy_len > staged_size)
        copy_len = staged_size;

    // Avoid splitting a multi-byte UTF-8 sequence when truncating.
    while (copy_len > 0u &&
           copy_len < staged_size &&
           (static_cast<unsigned char>(staging[copy_len]) & 0xC0u) == 0x80u) {
        --copy_len;
    }

    if (copy_len > 0u)
        std::memcpy(out_name.data(), staging.data(), copy_len);
    out_name[copy_len] = '\0';
}

void resolve_faulting_module(std::uintptr_t address, FaultReport& report) noexcept
{
    if (address == 0u)
        return;

    HMODULE module = nullptr;
    const BOOL found = GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(address),
        &module);
    if (found == 0 || module == nullptr)
        return;

    const auto base = reinterpret_cast<std::uintptr_t>(module);
    report.module_base = static_cast<std::uint64_t>(base);
    if (address >= base)
        report.module_rva = static_cast<std::uint64_t>(address - base);

    std::array<wchar_t, 1024> path_buf{};
    const DWORD path_len = GetModuleFileNameW(
        module,
        path_buf.data(),
        static_cast<DWORD>(path_buf.size()));
    if (path_len == 0u)
        return;

    const std::size_t actual_len =
        (path_len >= path_buf.size()) ? (path_buf.size() - 1u) : static_cast<std::size_t>(path_len);
    path_buf[actual_len] = L'\0';
    copy_utf8_basename(path_buf.data(), actual_len, report.module_name);
}

#endif

void append_hex_u32_fixed(std::string& out, std::uint32_t value)
{
    static constexpr char digits[] = "0123456789ABCDEF";
    out.append("0x");
    for (std::size_t i = 0u; i < 8u; ++i) {
        const unsigned shift = static_cast<unsigned>((7u - i) * 4u);
        out.push_back(digits[(value >> shift) & 0x0Fu]);
    }
}

void append_hex_u64_compact(std::string& out, std::uint64_t value)
{
    static constexpr char digits[] = "0123456789ABCDEF";
    out.append("0x");
    if (value == 0u) {
        out.push_back('0');
        return;
    }

    char buf[16]{};
    std::size_t count = 0u;
    while (value != 0u) {
        buf[count++] = digits[value & 0x0Fu];
        value >>= 4u;
    }
    while (count > 0u) {
        out.push_back(buf[--count]);
    }
}

} // namespace

FaultReport invoke_guarded(GuardedFn fn, void* user) noexcept
{
    FaultReport report{};
    if (!fn)
        return report;

#if defined(_WIN32) && defined(_MSC_VER)
    CapturedFault captured{};
    if (!invoke_seh_raw(fn, user, &captured))
        return report;

    report.faulted = true;
    report.exception_code = captured.exception_code;
    report.exception_address = static_cast<std::uint64_t>(captured.exception_address);
    resolve_faulting_module(captured.exception_address, report);
    return report;
#else
    fn(user);
    return report;
#endif
}

const char* fault_code_name(std::uint32_t exception_code) noexcept
{
    switch (exception_code) {
    case 0xC0000005u: return "access_violation";
    case 0xC0000006u: return "in_page_error";
    case 0xC0000008u: return "invalid_handle";
    case 0xC000001Du: return "illegal_instruction";
    case 0xC0000025u: return "noncontinuable_exception";
    case 0xC0000026u: return "invalid_disposition";
    case 0xC000008Cu: return "array_bounds_exceeded";
    case 0xC000008Du: return "flt_denormal_operand";
    case 0xC000008Eu: return "flt_divide_by_zero";
    case 0xC000008Fu: return "flt_inexact_result";
    case 0xC0000090u: return "flt_invalid_operation";
    case 0xC0000091u: return "flt_overflow";
    case 0xC0000092u: return "flt_stack_check";
    case 0xC0000093u: return "flt_underflow";
    case 0xC0000094u: return "int_divide_by_zero";
    case 0xC0000095u: return "int_overflow";
    case 0xC0000096u: return "priv_instruction";
    case 0xC00000FDu: return "stack_overflow";
    case 0x80000001u: return "guard_page";
    case 0x80000002u: return "datatype_misalignment";
    case 0x80000003u: return "breakpoint";
    case 0x80000004u: return "single_step";
    default:          return "unknown_exception";
    }
}

std::string format_fault_report(const FaultReport& report)
{
    if (!report.faulted)
        return "no_fault";

    std::string out;
    out.reserve(96u);
    out.append(fault_code_name(report.exception_code));
    out.append(" (");
    append_hex_u32_fixed(out, report.exception_code);
    out.append(") at ");

    std::size_t name_len = 0u;
    while (name_len < report.module_name.size() && report.module_name[name_len] != '\0')
        ++name_len;

    if (name_len > 0u) {
        out.append(std::string_view(report.module_name.data(), name_len));
        out.push_back('+');
        append_hex_u64_compact(out, report.module_rva);
    } else if (report.module_base != 0u) {
        out.append("module(");
        append_hex_u64_compact(out, report.module_base);
        out.append(")+");
        append_hex_u64_compact(out, report.module_rva);
    } else {
        append_hex_u64_compact(out, report.exception_address);
    }

    return out;
}

} // namespace vise::core
