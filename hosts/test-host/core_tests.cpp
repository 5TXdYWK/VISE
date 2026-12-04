#include <vise/offline_core.hpp>
#include <vise.hpp>

#include <array>
#include <cstdio>
#include <string_view>

namespace {

using vise::offline::Core;

#define CHECK(...) do { \
    if (!(__VA_ARGS__)) { \
        std::fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #__VA_ARGS__); \
        return false; \
    } \
} while (false)

const vise_host_api_v1* first_api;
const vise_host_api_v1* second_api;

vise_status_t VISE_CALL init_first(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    first_api = host;
    return vise::fill_info(info, "first", "1", "test");
}

vise_status_t VISE_CALL init_second(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    second_api = host;
    return vise::fill_info(info, "second", "1", "test");
}

void VISE_CALL count_tick(void* user, double)
{
    if (user)
        ++*static_cast<int*>(user);
}

bool registration()
{
    Core core;
    Core::Plugin first(core);
    Core::Plugin second(core);
    CHECK(first.start(init_first) == VISE_OK);
    CHECK(second.start(init_second) == VISE_OK);
    const vise::Host api(first_api);
    const vise::Host other(second_api);

    CHECK(api.has_capability("script_tick"));
    CHECK(!api.has_capability("overlay"));
    CHECK(api.query_capability("script_tick", nullptr) == VISE_ERR_INVALID_ARG);
    CHECK(api.register_tick(count_tick, nullptr, nullptr) == VISE_ERR_INVALID_ARG);
    vise_handle_t rejected{1, 1};
    CHECK(api.register_tick(nullptr, nullptr, &rejected) == VISE_ERR_INVALID_ARG);
    CHECK(rejected.id == 0 && rejected.generation == 0);
    CHECK(api.unregister_tick({}) == VISE_ERR_NOT_FOUND);

    std::array<int, Core::tick_capacity> calls{};
    std::array<vise_handle_t, Core::tick_capacity> handles{};
    for (std::size_t i = 0; i < handles.size(); ++i)
        CHECK(api.register_tick(count_tick, &calls[i], &handles[i]) == VISE_OK);
    rejected = handles.front();
    CHECK(api.register_tick(count_tick, &calls.front(), &rejected) == VISE_ERR_ALREADY_REGISTERED);
    CHECK(rejected.id == 0 && rejected.generation == 0);
    rejected = handles.front();
    CHECK(api.register_tick(count_tick, nullptr, &rejected) == VISE_ERR_OUT_OF_MEMORY);
    CHECK(rejected.id == 0 && rejected.generation == 0);
    CHECK(other.unregister_tick(handles.front()) == VISE_ERR_NOT_FOUND);
    CHECK(core.dispatch(0.25) == VISE_OK);
    for (int count : calls)
        CHECK(count == 1);

    const auto old = handles.front();
    CHECK(api.unregister_tick(old) == VISE_OK);
    CHECK(api.unregister_tick(old) == VISE_ERR_NOT_FOUND);
    vise_handle_t reused{};
    CHECK(other.register_tick(count_tick, &calls[1], &reused) == VISE_OK);
    CHECK(reused.id == old.id && reused.generation != old.generation);
    CHECK(other.unregister_tick(old) == VISE_ERR_NOT_FOUND);
    CHECK(api.unregister_tick(reused) == VISE_ERR_NOT_FOUND);
    first.stop();
    CHECK(core.dispatch(0.25) == VISE_OK);
    CHECK(calls.front() == 1 && calls[1] == 2);
    CHECK(other.unregister_tick(reused) == VISE_OK);
    return true;
}

struct DispatchTrace {
    Core& core;
    vise::Host api;
    vise_handle_t remove{};
    vise_handle_t added{};
    vise_status_t nested = VISE_ERR_INTERNAL;
    vise_status_t removal = VISE_ERR_INTERNAL;
    vise_status_t addition = VISE_ERR_INTERNAL;
    std::array<char, 8> events{};
    std::size_t count = 0;
    double delta = 0;

    void record(char event, double dt) noexcept
    {
        if (count < events.size())
            events[count] = event;
        ++count;
        delta = dt;
    }
};

void VISE_CALL tick_c(void* user, double dt)
{
    static_cast<DispatchTrace*>(user)->record('C', dt);
}

void VISE_CALL tick_d(void* user, double dt)
{
    static_cast<DispatchTrace*>(user)->record('D', dt);
}

void VISE_CALL tick_b(void* user, double dt)
{
    static_cast<DispatchTrace*>(user)->record('B', dt);
}

void VISE_CALL tick_a(void* user, double dt)
{
    auto& trace = *static_cast<DispatchTrace*>(user);
    trace.record('A', dt);
    if (trace.count == 1) {
        trace.nested = trace.core.dispatch(dt);
        trace.removal = trace.api.unregister_tick(trace.remove);
        trace.addition = trace.api.register_tick(tick_d, user, &trace.added);
    }
}

bool dispatch()
{
    Core core;
    Core::Plugin first(core);
    Core::Plugin second(core);
    CHECK(first.start(init_first) == VISE_OK);
    CHECK(second.start(init_second) == VISE_OK);
    const vise::Host api(first_api);
    const vise::Host other(second_api);
    DispatchTrace trace{core, api};
    vise_handle_t a{}, c{};
    CHECK(api.register_tick(tick_a, &trace, &a) == VISE_OK);
    CHECK(api.register_tick(tick_b, &trace, &trace.remove) == VISE_OK);
    CHECK(other.register_tick(tick_c, &trace, &c) == VISE_OK);
    CHECK(core.dispatch(0.25) == VISE_OK);
    CHECK(trace.nested == VISE_ERR_UNAVAILABLE);
    CHECK(trace.removal == VISE_OK && trace.addition == VISE_OK);
    CHECK(trace.added.id == trace.remove.id && trace.added.generation != trace.remove.generation);
    CHECK(trace.count == 2 && std::string_view(trace.events.data(), 2) == "AC");
    CHECK(trace.delta == 0.25);
    CHECK(core.dispatch(0.5) == VISE_OK);
    CHECK(trace.count == 5 && std::string_view(trace.events.data(), 5) == "ACACD");
    CHECK(trace.delta == 0.5);
    return true;
}

int rejected_calls;
vise_handle_t rejected_handle;

vise_status_t VISE_CALL init_rejected(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const auto filled = init_first(host, info);
    if (filled != VISE_OK)
        return filled;

    const vise::Host api(host);
    const auto status = api.register_tick(count_tick, &rejected_calls, &rejected_handle);
    return status == VISE_OK ? VISE_ERR_INTERNAL : status;
}

vise_status_t VISE_CALL init_bad_metadata(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const auto status = init_rejected(host, info);
    if (status != VISE_ERR_INTERNAL)
        return status;

    ++info->abi_major;
    return VISE_OK;
}

bool lifecycle()
{
    Core core;
    Core::Plugin survivor(core);
    CHECK(survivor.start(init_second) == VISE_OK);
    const vise::Host other(second_api);
    vise_handle_t survivor_handle{};
    int survivor_calls = 0;
    CHECK(other.register_tick(count_tick, &survivor_calls, &survivor_handle) == VISE_OK);
    {
        Core::Plugin plugin(core);
        CHECK(plugin.start(nullptr) == VISE_ERR_INVALID_ARG);
        CHECK(plugin.start(init_rejected) == VISE_ERR_INTERNAL);
        const vise::Host api(first_api);
        CHECK(plugin.info() == nullptr);
        CHECK(api.unregister_tick(rejected_handle) == VISE_ERR_NOT_FOUND);
        CHECK(core.dispatch(1) == VISE_OK && rejected_calls == 0 && survivor_calls == 1);

        CHECK(plugin.start(init_bad_metadata) == VISE_ERR_ABI_MISMATCH);
        CHECK(plugin.info() == nullptr);
        CHECK(api.unregister_tick(rejected_handle) == VISE_ERR_NOT_FOUND);

        CHECK(plugin.start(init_first) == VISE_OK);
        CHECK(plugin.start(init_second) == VISE_ERR_ALREADY_REGISTERED);
        CHECK(plugin.info() && vise::view(plugin.info()->name) == "first");
        vise_handle_t current{};
        CHECK(api.register_tick(count_tick, &rejected_calls, &current) == VISE_OK);
        CHECK(current.id == rejected_handle.id && current.generation != rejected_handle.generation);
        CHECK(api.unregister_tick(rejected_handle) == VISE_ERR_NOT_FOUND);
        CHECK(core.dispatch(1) == VISE_OK && rejected_calls == 1 && survivor_calls == 2);

        plugin.stop();
        plugin.stop();
        CHECK(plugin.info() == nullptr);
        CHECK(!api.has_capability("script_tick"));
        CHECK(api.unregister_tick(current) == VISE_ERR_NOT_FOUND);
        vise_handle_t denied = current;
        CHECK(api.register_tick(count_tick, &rejected_calls, &denied) == VISE_ERR_UNAVAILABLE);
        CHECK(denied.id == 0 && denied.generation == 0);
        CHECK(core.dispatch(1) == VISE_OK && rejected_calls == 1 && survivor_calls == 3);

        CHECK(plugin.start(init_first) == VISE_OK);
        vise_handle_t restarted{};
        CHECK(api.register_tick(count_tick, &rejected_calls, &restarted) == VISE_OK);
        CHECK(restarted.id == current.id && restarted.generation != current.generation);
        CHECK(api.unregister_tick(current) == VISE_ERR_NOT_FOUND);
    }
    CHECK(core.dispatch(1) == VISE_OK && rejected_calls == 1 && survivor_calls == 4);
    return true;
}

vise_status_t VISE_CALL init_bad_name(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const auto status = init_rejected(host, info);
    if (status != VISE_ERR_INTERNAL)
        return status;

    info->name = {nullptr, 1};
    return VISE_OK;
}

struct ShutdownTrace {
    Core* core = nullptr;
    unsigned calls = 0;
    bool same_api = false;
    vise_status_t removal = VISE_ERR_INTERNAL;
    vise_status_t registration = VISE_ERR_INTERNAL;
    vise_status_t dispatch = VISE_ERR_INTERNAL;
};

ShutdownTrace shutdown_trace;

void VISE_CALL shutdown_probe(const vise_host_api_v1* host)
{
    const vise::Host api(host);
    ++shutdown_trace.calls;
    shutdown_trace.same_api = host == first_api;
    shutdown_trace.removal = api.unregister_tick(rejected_handle);
    vise_handle_t handle{};
    shutdown_trace.registration = api.register_tick(count_tick, nullptr, &handle);
    shutdown_trace.dispatch = shutdown_trace.core->dispatch(1);
}

bool shutdown()
{
    Core core;
    shutdown_trace.core = &core;
    {
        Core::Plugin plugin(core);
        CHECK(plugin.start(init_rejected, shutdown_probe) == VISE_ERR_INTERNAL);
        CHECK(shutdown_trace.calls == 0);
        CHECK(plugin.start(init_bad_metadata, shutdown_probe) == VISE_ERR_ABI_MISMATCH);
        CHECK(shutdown_trace.calls == 1 && shutdown_trace.same_api);
        CHECK(shutdown_trace.removal == VISE_OK);
        CHECK(shutdown_trace.registration == VISE_ERR_UNAVAILABLE);
        CHECK(shutdown_trace.dispatch == VISE_ERR_UNAVAILABLE);
        CHECK(plugin.start(init_bad_name, shutdown_probe) == VISE_ERR_INVALID_ARG);
        CHECK(shutdown_trace.calls == 2 && shutdown_trace.removal == VISE_OK);
        CHECK(plugin.info() == nullptr);
        CHECK(vise::Host(first_api).unregister_tick(rejected_handle) == VISE_ERR_NOT_FOUND);
        CHECK(core.dispatch(1) == VISE_OK && rejected_calls == 0);

        CHECK(plugin.start(init_first, shutdown_probe) == VISE_OK);
        const vise::Host api(first_api);
        CHECK(api.register_tick(count_tick, &rejected_calls, &rejected_handle) == VISE_OK);
        plugin.stop();
        plugin.stop();
        CHECK(shutdown_trace.calls == 3 && shutdown_trace.removal == VISE_OK);
        CHECK(api.unregister_tick(rejected_handle) == VISE_ERR_NOT_FOUND);
        CHECK(plugin.start(init_first, shutdown_probe) == VISE_OK);
    }
    CHECK(shutdown_trace.calls == 4);
    CHECK(core.dispatch(1) == VISE_OK && rejected_calls == 0);
    return true;
}

struct DeferredStopTrace {
    Core::Plugin& session;
    std::array<char, 4> events{};
    std::size_t count = 0;

    void record(char event) noexcept
    {
        if (count < events.size())
            events[count] = event;
        ++count;
    }
};

DeferredStopTrace* deferred_trace;

void VISE_CALL request_stop(void* userdata, double)
{
    auto& trace = *static_cast<DeferredStopTrace*>(userdata);
    trace.record('B');
    trace.session.stop();
    trace.session.stop();
    trace.record('E');
}

void VISE_CALL finish_deferred_stop(const vise_host_api_v1*)
{
    deferred_trace->record('S');
}

bool deferred_stop()
{
    Core core;
    Core::Plugin stopping(core);
    Core::Plugin survivor(core);
    DeferredStopTrace trace{stopping};
    deferred_trace = &trace;
    CHECK(stopping.start(init_first, finish_deferred_stop) == VISE_OK);
    CHECK(survivor.start(init_second) == VISE_OK);

    const vise::Host first(first_api);
    const vise::Host second(second_api);
    vise_handle_t request{}, skipped{}, peer{};
    int skipped_count = 0;
    int peer_count = 0;
    CHECK(first.register_tick(request_stop, &trace, &request) == VISE_OK);
    CHECK(first.register_tick(count_tick, &skipped_count, &skipped) == VISE_OK);
    CHECK(second.register_tick(count_tick, &peer_count, &peer) == VISE_OK);

    CHECK(core.dispatch(1) == VISE_OK);
    CHECK(trace.count == 3 && std::string_view(trace.events.data(), 3) == "BES");
    CHECK(stopping.info() == nullptr && skipped_count == 0 && peer_count == 1);
    CHECK(first.unregister_tick(request) == VISE_ERR_NOT_FOUND);
    CHECK(first.unregister_tick(skipped) == VISE_ERR_NOT_FOUND);
    stopping.stop();
    CHECK(core.dispatch(1) == VISE_OK);
    CHECK(trace.count == 3 && skipped_count == 0 && peer_count == 2);
    return true;
}

vise_status_t VISE_CALL init_major_mismatch_full(const vise_host_api_v1*,
                                                 vise_plugin_info_v1* info)
{
    const auto status = vise::fill_info(info, "major-full", "1", "test");
    if (status != VISE_OK)
        return status;
    info->abi_major = static_cast<uint16_t>(VISE_ABI_MAJOR + 1);
    info->abi_minor = 0;
    return VISE_OK;
}

vise_status_t VISE_CALL init_major_mismatch_short(const vise_host_api_v1*,
                                                  vise_plugin_info_v1* info)
{
    info->size = 8;
    info->abi_major = static_cast<uint16_t>(VISE_ABI_MAJOR + 1);
    info->abi_minor = 2;
    return VISE_OK;
}

vise_status_t VISE_CALL init_minor_too_new(const vise_host_api_v1*, vise_plugin_info_v1* info)
{
    const auto status = vise::fill_info(info, "minor-new", "1", "test");
    if (status != VISE_OK)
        return status;
    info->abi_minor = static_cast<uint16_t>(VISE_ABI_MINOR + 1);
    return VISE_OK;
}

vise_status_t VISE_CALL init_size_zero(const vise_host_api_v1*, vise_plugin_info_v1* info)
{
    info->size = 0;
    return VISE_OK;
}

vise_status_t VISE_CALL init_size_eight_matching_major(const vise_host_api_v1*,
                                                       vise_plugin_info_v1* info)
{
    info->size = 8;
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = VISE_ABI_MINOR;
    return VISE_OK;
}

vise_status_t VISE_CALL init_reject_host_abi_empty(const vise_host_api_v1*,
                                                   vise_plugin_info_v1*)
{
    return VISE_ERR_ABI_MISMATCH;
}

vise_status_t VISE_CALL init_reject_host_abi_header(const vise_host_api_v1*,
                                                    vise_plugin_info_v1* info)
{
    info->size = 8;
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = static_cast<uint16_t>(VISE_ABI_MINOR + 1);
    return VISE_ERR_ABI_MISMATCH;
}

struct BusyStartTrace {
    Core::Plugin& target;
    vise_status_t status = VISE_OK;
    bool called = false;
};

void VISE_CALL start_from_tick(void* user, double)
{
    auto& trace = *static_cast<BusyStartTrace*>(user);
    trace.called = true;
    trace.status = trace.target.start(init_second);
}

bool diagnostics()
{
    Core core;
    Core::Plugin plugin(core);

    // missing_entry
    CHECK(plugin.start(nullptr) == VISE_ERR_INVALID_ARG);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::missing_entry);
        CHECK(d.status == VISE_ERR_INVALID_ARG);
        CHECK(d.expected_info_size == sizeof(vise_plugin_info_v1));
        CHECK(d.reported_info_size == 0);
        CHECK(d.host_abi_major == VISE_ABI_MAJOR && d.host_abi_minor == VISE_ABI_MINOR);
        CHECK(!d.has_reported_abi);
    }

    // abi_major_mismatch (full info size)
    CHECK(plugin.start(init_major_mismatch_full) == VISE_ERR_ABI_MISMATCH);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::abi_major_mismatch);
        CHECK(d.status == VISE_ERR_ABI_MISMATCH);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == sizeof(vise_plugin_info_v1));
        CHECK(d.reported_abi_major == VISE_ABI_MAJOR + 1);
        CHECK(d.reported_abi_minor == 0);
    }

    // abi_major_mismatch (size >= 8 and < sizeof(vise_plugin_info_v1))
    CHECK(plugin.start(init_major_mismatch_short) == VISE_ERR_ABI_MISMATCH);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::abi_major_mismatch);
        CHECK(d.status == VISE_ERR_ABI_MISMATCH);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == 8);
        CHECK(d.reported_abi_major == VISE_ABI_MAJOR + 1);
        CHECK(d.reported_abi_minor == 2);
    }

    // abi_minor_too_new
    CHECK(plugin.start(init_minor_too_new) == VISE_ERR_ABI_MISMATCH);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::abi_minor_too_new);
        CHECK(d.status == VISE_ERR_ABI_MISMATCH);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == sizeof(vise_plugin_info_v1));
        CHECK(d.reported_abi_major == VISE_ABI_MAJOR);
        CHECK(d.reported_abi_minor == VISE_ABI_MINOR + 1);
    }

    // info_size_too_small (size == 0, without ABI header)
    CHECK(plugin.start(init_size_zero) == VISE_ERR_ABI_MISMATCH);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::info_size_too_small);
        CHECK(d.status == VISE_ERR_ABI_MISMATCH);
        CHECK(!d.has_reported_abi);
        CHECK(d.reported_info_size == 0);
        CHECK(d.expected_info_size == sizeof(vise_plugin_info_v1));
    }

    // info_size_too_small (size == 8 with matching major ABI)
    CHECK(plugin.start(init_size_eight_matching_major) == VISE_ERR_ABI_MISMATCH);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::info_size_too_small);
        CHECK(d.status == VISE_ERR_ABI_MISMATCH);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == 8);
        CHECK(d.reported_abi_major == VISE_ABI_MAJOR);
        CHECK(d.reported_abi_minor == VISE_ABI_MINOR);
    }

    // plugin_rejected_host_abi (without ABI header)
    CHECK(plugin.start(init_reject_host_abi_empty) == VISE_ERR_ABI_MISMATCH);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::plugin_rejected_host_abi);
        CHECK(d.status == VISE_ERR_ABI_MISMATCH);
        CHECK(!d.has_reported_abi);
        CHECK(d.reported_info_size == 0);
    }

    // plugin_rejected_host_abi (with ABI header)
    CHECK(plugin.start(init_reject_host_abi_header) == VISE_ERR_ABI_MISMATCH);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::plugin_rejected_host_abi);
        CHECK(d.status == VISE_ERR_ABI_MISMATCH);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == 8);
        CHECK(d.reported_abi_major == VISE_ABI_MAJOR);
        CHECK(d.reported_abi_minor == VISE_ABI_MINOR + 1);
    }

    // invalid_metadata_view
    CHECK(plugin.start(init_bad_name) == VISE_ERR_INVALID_ARG);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::invalid_metadata_view);
        CHECK(d.status == VISE_ERR_INVALID_ARG);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == sizeof(vise_plugin_info_v1));
    }

    // init_failed
    CHECK(plugin.start(init_rejected) == VISE_ERR_INTERNAL);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::init_failed);
        CHECK(d.status == VISE_ERR_INTERNAL);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == sizeof(vise_plugin_info_v1));
    }

    // none / VISE_OK on success
    CHECK(plugin.start(init_first) == VISE_OK);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::none);
        CHECK(d.status == VISE_OK);
        CHECK(d.has_reported_abi);
        CHECK(d.reported_info_size == sizeof(vise_plugin_info_v1));
        CHECK(d.reported_abi_major == VISE_ABI_MAJOR);
        CHECK(d.reported_abi_minor == VISE_ABI_MINOR);
        CHECK(d.host_abi_major == VISE_ABI_MAJOR && d.host_abi_minor == VISE_ABI_MINOR);
    }

    // already_started
    CHECK(plugin.start(init_second) == VISE_ERR_ALREADY_REGISTERED);
    {
        const auto& d = plugin.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::already_started);
        CHECK(d.status == VISE_ERR_ALREADY_REGISTERED);
        CHECK(!d.has_reported_abi);
    }

    // host_busy (calling start from a tick callback)
    Core::Plugin peer(core);
    BusyStartTrace busy{peer};
    vise_handle_t tick{};
    CHECK(vise::Host(first_api).register_tick(start_from_tick, &busy, &tick) == VISE_OK);
    CHECK(core.dispatch(0.125) == VISE_OK);
    CHECK(busy.called);
    CHECK(busy.status == VISE_ERR_UNAVAILABLE);
    {
        const auto& d = peer.start_diagnostic();
        CHECK(d.failure == Core::StartFailure::host_busy);
        CHECK(d.status == VISE_ERR_UNAVAILABLE);
        CHECK(!d.has_reported_abi);
        CHECK(d.host_abi_major == VISE_ABI_MAJOR && d.host_abi_minor == VISE_ABI_MINOR);
    }

    CHECK(peer.start(init_second) == VISE_OK);
    CHECK(peer.start_diagnostic().failure == Core::StartFailure::none);
    CHECK(peer.start_diagnostic().status == VISE_OK);
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    const std::string_view scenario = argc == 2 ? argv[1] : "";
    if (scenario == "registration")
        return registration() ? 0 : 1;
    if (scenario == "dispatch")
        return dispatch() ? 0 : 1;
    if (scenario == "lifecycle")
        return lifecycle() ? 0 : 1;

    if (scenario == "shutdown")
        return shutdown() ? 0 : 1;

    if (scenario == "deferred_stop")
        return deferred_stop() ? 0 : 1;

    if (scenario == "diagnostics")
        return diagnostics() ? 0 : 1;

    std::fputs(
        "Expected registration, dispatch, lifecycle, shutdown, deferred_stop, or diagnostics\n",
        stderr);
    return 2;
}
