#include <vise/offline_core.hpp>
#include <vise.hpp>

#include "fault_isolation_config.hpp"
#include "../offline_module.hpp"
#include "../offline_plugin.hpp"
#include "../offline_plugin_manager.hpp"

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#ifdef exception_code
#  undef exception_code
#endif

namespace {

using vise::offline::Core;
using vise::offline::PluginLoadError;
using vise::offline::PluginManager;
using vise::offline::start_offline_plugin;

struct LogEntry {
    vise_log_level_t level = VISE_LOG_INFO;
    std::string text;
};

struct CapturedLogs {
    unsigned hello_init = 0;
    unsigned hello_ticks = 0;
    unsigned fault_init_leaked_ticks = 0;
    unsigned fault_tick_entries = 0;
    unsigned fault_tick_unexpected_shutdowns = 0;
    std::vector<LogEntry> entries;
};

void capture_log(void* ctx, vise_log_level_t level, vise_str_view_t message) noexcept
{
    auto& logs = *static_cast<CapturedLogs*>(ctx);
    const auto text = message.data ? vise::view(message) : std::string_view{};
    if (text == "hello-asi loaded")
        ++logs.hello_init;
    if (text == "hello-asi tick")
        ++logs.hello_ticks;
    if (text == "fault-init leaked tick")
        ++logs.fault_init_leaked_ticks;
    if (text == "fault-tick entering")
        ++logs.fault_tick_entries;
    if (text == "fault-tick unexpected shutdown")
        ++logs.fault_tick_unexpected_shutdowns;

    try {
        logs.entries.push_back(LogEntry{level, std::string(text)});
    } catch (...) {
    }
}

int fail(const char* reason)
{
    std::fprintf(stderr, "VISE fault isolation tests: %s\n", reason);
    return 1;
}

bool contains(std::string_view text, std::string_view needle) noexcept
{
    return text.find(needle) != std::string_view::npos;
}

#if defined(_WIN32) && defined(_MSC_VER)
bool has_error_log(const CapturedLogs& logs,
                   std::string_view first_needle,
                   std::string_view second_needle) noexcept
{
    for (const auto& entry : logs.entries) {
        if (entry.level == VISE_LOG_ERROR &&
            contains(entry.text, first_needle) &&
            contains(entry.text, second_needle)) {
            return true;
        }
    }
    return false;
}
#endif

int test_fault_during_init()
{
    CapturedLogs logs;
    Core core(capture_log, &logs);

    {
        OfflineModule module(fault_init_fixture);
        if (!module.loaded())
            return fail("could not load fault-init.asi");

        Core::Plugin session(core);
        const auto diagnostic = start_offline_plugin(module, session);

        if (diagnostic.error != PluginLoadError::init_failed ||
            diagnostic.status != VISE_ERR_INTERNAL ||
            session.info() != nullptr ||
            !contains(diagnostic.message, "fault-init.asi")) {
            std::fprintf(stderr, "unexpected fault-init diagnostic: %s\n",
                         diagnostic.message.c_str());
            return fail("fault-init.asi did not report init failure cleanly");
        }

#if defined(_WIN32) && defined(_MSC_VER)
        if (diagnostic.start.failure != Core::StartFailure::plugin_faulted ||
            !diagnostic.start.fault.faulted ||
            diagnostic.start.fault.exception_code != 0xC0000005u ||
            !session.faulted() ||
            !session.last_fault().faulted ||
            session.last_fault().exception_code != 0xC0000005u) {
            std::fprintf(stderr, "unexpected fault-init fault metadata: %s\n",
                         diagnostic.message.c_str());
            return fail("fault-init.asi did not record access_violation SEH fault");
        }

        if (!contains(diagnostic.message, "faulted during vise_plugin_init") ||
            !contains(diagnostic.message, "access_violation") ||
            !contains(diagnostic.message, "fault-init.asi")) {
            std::fprintf(stderr, "unexpected fault-init message: %s\n",
                         diagnostic.message.c_str());
            return fail("fault-init.asi diagnostic message missing expected fields");
        }

        if (!has_error_log(logs, "access_violation", "fault-init.asi"))
            return fail("core did not log access_violation for fault-init.asi");
#endif
    }

    if (core.dispatch(0.016) != VISE_OK || logs.fault_init_leaked_ticks != 0)
        return fail("fault-init.asi leaked a registered tick callback after init fault");

    {
        PluginManager manager(core);
        const auto pm_diag = manager.load_plugin(fault_init_fixture);
        if (pm_diag.error != PluginLoadError::init_failed ||
            pm_diag.status != VISE_ERR_INTERNAL ||
            manager.loaded_count() != 0 ||
            !contains(pm_diag.message, "fault-init.asi")) {
            std::fprintf(stderr, "unexpected PluginManager fault-init diagnostic: %s\n",
                         pm_diag.message.c_str());
            return fail("PluginManager did not reject fault-init.asi cleanly");
        }

#if defined(_WIN32) && defined(_MSC_VER)
        if (pm_diag.start.failure != Core::StartFailure::plugin_faulted ||
            !pm_diag.start.fault.faulted ||
            pm_diag.start.fault.exception_code != 0xC0000005u ||
            !contains(pm_diag.message, "faulted during vise_plugin_init") ||
            !contains(pm_diag.message, "access_violation")) {
            std::fprintf(stderr, "unexpected PluginManager fault-init message: %s\n",
                         pm_diag.message.c_str());
            return fail("PluginManager fault-init diagnostic missing SEH details");
        }
#endif
    }

    if (core.dispatch(0.016) != VISE_OK || logs.fault_init_leaked_ticks != 0)
        return fail("PluginManager leaked a fault-init.asi tick callback");

    return 0;
}

int test_fault_during_tick_isolation()
{
    CapturedLogs logs;
    Core core(capture_log, &logs);

    {
        OfflineModule fault_module(fault_tick_fixture);
        if (!fault_module.loaded())
            return fail("could not load fault-tick.asi");

        OfflineModule hello_module(hello_fixture);
        if (!hello_module.loaded())
            return fail("could not load hello.asi");

        Core::Plugin fault_session(core);
        Core::Plugin hello_session(core);

        const auto fault_diag = start_offline_plugin(fault_module, fault_session);
        if (fault_diag.error != PluginLoadError::none ||
            fault_diag.status != VISE_OK ||
            fault_session.faulted() ||
            !fault_session.info() ||
            !fault_session.info()->name.data ||
            vise::view(fault_session.info()->name) != "fault-tick-fixture") {
            std::fprintf(stderr, "fault-tick.asi init failed: %s\n", fault_diag.message.c_str());
            return fail("fault-tick.asi did not initialize cleanly");
        }

        const auto hello_diag = start_offline_plugin(hello_module, hello_session);
        if (hello_diag.error != PluginLoadError::none ||
            hello_diag.status != VISE_OK ||
            hello_session.faulted() ||
            !hello_session.info() ||
            !hello_session.info()->name.data ||
            vise::view(hello_session.info()->name) != "hello-asi" ||
            logs.hello_init != 1) {
            std::fprintf(stderr, "hello.asi init failed: %s\n", hello_diag.message.c_str());
            return fail("hello.asi did not initialize cleanly");
        }

        for (unsigned tick = 0; tick < 3; ++tick) {
            if (core.dispatch(0.016) != VISE_OK)
                return fail("core.dispatch failed during side-by-side tick isolation test");
        }

#if defined(_WIN32) && defined(_MSC_VER)
        if (!fault_session.faulted() ||
            !fault_session.last_fault().faulted ||
            fault_session.last_fault().exception_code != 0xC0000005u ||
            fault_session.info() != nullptr) {
            return fail("fault-tick.asi did not record access_violation fault and quarantine");
        }

        if (!has_error_log(logs, "access_violation", "fault-tick.asi"))
            return fail("core did not log access_violation for fault-tick.asi");

        if (logs.fault_tick_entries != 1)
            return fail("fault-tick.asi was not quarantined after faulting on tick 1");

        if (logs.fault_tick_unexpected_shutdowns != 0)
            return fail("quarantined fault-tick.asi unexpectedly had shutdown invoked");

        if (logs.hello_ticks != 3 || hello_session.faulted())
            return fail("hello.asi did not survive and execute all 3 ticks");

        // Stopping an already-quarantined session must remain a no-op without invoking shutdown.
        fault_session.stop();
        if (logs.fault_tick_unexpected_shutdowns != 0)
            return fail("stop() on quarantined fault-tick.asi unexpectedly invoked shutdown");
#else
        if (fault_session.faulted() || logs.fault_tick_entries != 3 || logs.hello_ticks != 3)
            return fail("unexpected non-Windows side-by-side tick counts");
        fault_session.stop();
#endif

        hello_session.stop();
        if (hello_session.info() != nullptr)
            return fail("hello.asi did not stop cleanly");
    }

    if (core.dispatch(0.016) != VISE_OK || logs.hello_ticks != 3)
        return fail("callbacks executed after stopping hello.asi and unloading modules");

#if defined(_WIN32) && defined(_MSC_VER)
    if (logs.fault_tick_unexpected_shutdowns != 0)
        return fail("destroying quarantined fault-tick.asi unexpectedly invoked shutdown");
#endif

    return 0;
}

} // namespace

int main()
{
    if (const int status = test_fault_during_init(); status != 0)
        return status;
    if (const int status = test_fault_during_tick_isolation(); status != 0)
        return status;

    std::puts("VISE fault isolation tests: init fault rollback and tick quarantine passed");
    return 0;
}
