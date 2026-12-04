#include <vise/fault_guard.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace {

using vise::core::FaultReport;
using vise::core::fault_code_name;
using vise::core::format_fault_report;
using vise::core::invoke_guarded;

#define CHECK(...)                                                                 \
    do {                                                                           \
        if (!(__VA_ARGS__)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #__VA_ARGS__); \
            return false;                                                          \
        }                                                                          \
    } while (false)

struct NormalState {
    int counter = 0;
    int delta = 0;
};

void normal_callback(void* user)
{
    auto* state = static_cast<NormalState*>(user);
    if (state)
        state->counter += state->delta;
}

bool test_normal_and_null_callbacks()
{
    NormalState state{10, 32};
    const FaultReport normal_report = invoke_guarded(normal_callback, &state);
    CHECK(!normal_report.faulted);
    CHECK(normal_report.exception_code == 0u);
    CHECK(normal_report.exception_address == 0u);
    CHECK(normal_report.module_base == 0u);
    CHECK(normal_report.module_rva == 0u);
    CHECK(normal_report.module_name[0] == '\0');
    CHECK(state.counter == 42);
    CHECK(format_fault_report(normal_report) == "no_fault");

    const FaultReport null_report = invoke_guarded(nullptr, &state);
    CHECK(!null_report.faulted);
    CHECK(null_report.exception_code == 0u);
    CHECK(null_report.exception_address == 0u);
    CHECK(null_report.module_base == 0u);
    CHECK(null_report.module_rva == 0u);
    CHECK(null_report.module_name[0] == '\0');
    CHECK(state.counter == 42);

    const FaultReport null_both = invoke_guarded(nullptr, nullptr);
    CHECK(!null_both.faulted);
    return true;
}

bool test_code_names_and_formatting()
{
    CHECK(std::string_view(fault_code_name(0xC0000005u)) == "access_violation");
    CHECK(std::string_view(fault_code_name(0xC0000094u)) == "int_divide_by_zero");
    CHECK(std::string_view(fault_code_name(0xC000001Du)) == "illegal_instruction");
    CHECK(std::string_view(fault_code_name(0xC00000FDu)) == "stack_overflow");
    CHECK(std::string_view(fault_code_name(0xC0000096u)) == "priv_instruction");
    CHECK(std::string_view(fault_code_name(0x12345678u)) == "unknown_exception");

    FaultReport synthetic{};
    synthetic.faulted = true;
    synthetic.exception_code = 0xC0000005u;
    synthetic.exception_address = 0x00007FF600001234ull;
    synthetic.module_base = 0x00007FF600000000ull;
    synthetic.module_rva = 0x1234u;
    constexpr std::string_view name = "vise_fault_guard_tests.exe";
    std::memcpy(synthetic.module_name.data(), name.data(), name.size());
    synthetic.module_name[name.size()] = '\0';

    CHECK(format_fault_report(synthetic) ==
          "access_violation (0xC0000005) at vise_fault_guard_tests.exe+0x1234");

    FaultReport unresolved{};
    unresolved.faulted = true;
    unresolved.exception_code = 0xC000001Du;
    unresolved.exception_address = 0x00007FF60000ABCDull;
    CHECK(format_fault_report(unresolved) ==
          "illegal_instruction (0xC000001D) at 0x7FF60000ABCD");
    return true;
}

#if defined(_WIN32) && defined(_MSC_VER)

struct NullReadArgs {
    volatile int sink = 0;
};

__declspec(noinline) void trigger_null_pointer_read(void* user)
{
    auto* args = static_cast<NullReadArgs*>(user);
    volatile std::uintptr_t null_addr = 0u;
    const auto* bad_ptr = reinterpret_cast<const volatile int*>(null_addr);
    const int value = *bad_ptr;
    if (args)
        args->sink = value;
}

struct DivideArgs {
    volatile int numerator = 1;
    volatile int denominator = 0;
    volatile int result = 0;
};

__declspec(noinline) void trigger_int_divide_by_zero(void* user)
{
    auto* args = static_cast<DivideArgs*>(user);
    const int lhs = args->numerator;
    const int rhs = args->denominator;
    args->result = lhs / rhs;
}

bool test_windows_seh_fault_isolation()
{
    NullReadArgs null_args{};
    const FaultReport av_report = invoke_guarded(trigger_null_pointer_read, &null_args);
    CHECK(av_report.faulted);
    CHECK(av_report.exception_code == 0xC0000005u);
    CHECK(av_report.exception_address != 0u);
    CHECK(av_report.module_base != 0u);
    CHECK(av_report.module_rva != 0u);
    CHECK(av_report.exception_address == av_report.module_base + av_report.module_rva);
    CHECK(av_report.module_name[0] != '\0');
    CHECK(std::string_view(fault_code_name(av_report.exception_code)) == "access_violation");

    const std::string av_text = format_fault_report(av_report);
    CHECK(av_text.find("access_violation") != std::string::npos);
    CHECK(av_text.find("0xC0000005") != std::string::npos);
    CHECK(av_text.find(av_report.module_name.data()) != std::string::npos);

    DivideArgs div_args{1, 0, 0};
    const FaultReport div_report = invoke_guarded(trigger_int_divide_by_zero, &div_args);
    CHECK(div_report.faulted);
    CHECK(div_report.exception_code == 0xC0000094u);
    CHECK(div_report.exception_address != 0u);
    CHECK(div_report.module_base != 0u);
    CHECK(div_report.module_rva != 0u);
    CHECK(div_report.exception_address == div_report.module_base + div_report.module_rva);
    CHECK(div_report.module_name[0] != '\0');
    CHECK(std::string_view(fault_code_name(div_report.exception_code)) == "int_divide_by_zero");

    const std::string div_text = format_fault_report(div_report);
    CHECK(div_text.find("int_divide_by_zero") != std::string::npos);
    CHECK(div_text.find("0xC0000094") != std::string::npos);

    // Host must remain healthy after both faults and execute follow-up callbacks cleanly.
    NormalState follow_up{100, 23};
    const FaultReport ok_report = invoke_guarded(normal_callback, &follow_up);
    CHECK(!ok_report.faulted);
    CHECK(ok_report.exception_code == 0u);
    CHECK(follow_up.counter == 123);
    return true;
}

#endif

} // namespace

int main()
{
    if (!test_normal_and_null_callbacks())
        return 1;
    if (!test_code_names_and_formatting())
        return 1;
#if defined(_WIN32) && defined(_MSC_VER)
    if (!test_windows_seh_fault_isolation())
        return 1;
#endif

    std::puts("VISE fault guard tests passed");
    return 0;
}
