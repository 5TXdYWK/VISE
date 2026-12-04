#include <vise/offline_core.hpp>
#include <vise.hpp>

#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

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

void VISE_CALL count_ui(void* user)
{
    if (user)
        ++*static_cast<int*>(user);
}

struct UiDispatchTrace {
    Core& core;
    vise::Host api;
    vise_handle_t remove{};
    vise_handle_t added{};
    vise_status_t nested_ui = VISE_ERR_INTERNAL;
    vise_status_t nested_tick = VISE_ERR_INTERNAL;
    vise_status_t removal = VISE_ERR_INTERNAL;
    vise_status_t addition = VISE_ERR_INTERNAL;
    std::string events{};
    std::vector<std::string> observed_tabs{};
};

void observe_ui_tab(void* context, vise_str_view_t tab_name) noexcept
{
    auto& trace = *static_cast<UiDispatchTrace*>(context);
    trace.observed_tabs.emplace_back(tab_name.data, tab_name.len);
}

void VISE_CALL ui_b(void* user)
{
    static_cast<UiDispatchTrace*>(user)->events.push_back('B');
}

void VISE_CALL ui_c(void* user)
{
    static_cast<UiDispatchTrace*>(user)->events.push_back('C');
}

void VISE_CALL ui_d(void* user)
{
    static_cast<UiDispatchTrace*>(user)->events.push_back('D');
}

void VISE_CALL ui_a(void* user)
{
    auto& trace = *static_cast<UiDispatchTrace*>(user);
    trace.events.push_back('A');
    if (trace.events.size() == 1) {
        trace.nested_ui = trace.core.dispatch_ui();
        trace.nested_tick = trace.core.dispatch(0.25);
        trace.removal = trace.api.unregister_ui(trace.remove);
        trace.addition = trace.api.register_ui("Delta", ui_d, user, &trace.added);
    }
}

struct CrossDispatchTrace {
    Core& core;
    vise_status_t status = VISE_ERR_INTERNAL;
    bool called = false;
};

void VISE_CALL dispatch_ui_from_tick(void* user, double)
{
    auto& trace = *static_cast<CrossDispatchTrace*>(user);
    trace.called = true;
    trace.status = trace.core.dispatch_ui();
}

void VISE_CALL request_ui_stop(void* userdata)
{
    auto& trace = *static_cast<DeferredStopTrace*>(userdata);
    trace.record('B');
    trace.session.stop();
    trace.session.stop();
    trace.record('E');
}

int rejected_ui_calls;
vise_handle_t rejected_ui_handle;

vise_status_t VISE_CALL init_ui_rejected(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const auto filled = init_first(host, info);
    if (filled != VISE_OK)
        return filled;

    const vise::Host api(host);
    const auto status = api.register_ui("Rollback", count_ui, &rejected_ui_calls,
                                        &rejected_ui_handle);
    return status == VISE_OK ? VISE_ERR_INTERNAL : status;
}

vise_status_t VISE_CALL init_ui_bad_metadata(const vise_host_api_v1* host,
                                             vise_plugin_info_v1* info)
{
    const auto status = init_ui_rejected(host, info);
    if (status != VISE_ERR_INTERNAL)
        return status;

    ++info->abi_major;
    return VISE_OK;
}

bool ui_overlay()
{
    // Default Core keeps overlay disabled.
    {
        Core disabled;
        CHECK(!disabled.overlay_enabled());
        CHECK(disabled.ui_count() == 0);
        CHECK(disabled.dispatch_ui() == VISE_ERR_NOT_SUPPORTED);

        Core::Plugin plugin(disabled);
        CHECK(plugin.start(init_first) == VISE_OK);
        const vise::Host api(first_api);
        CHECK(api.has_capability("script_tick"));
        CHECK(!api.has_capability("overlay"));

        vise_handle_t rejected{1, 1};
        CHECK(api.register_ui("Tab", count_ui, nullptr, &rejected) == VISE_ERR_NOT_SUPPORTED);
        CHECK(rejected.id == 0 && rejected.generation == 0);
        CHECK(api.register_ui("Tab", count_ui, nullptr, nullptr) == VISE_ERR_NOT_SUPPORTED);
        CHECK(api.unregister_ui({static_cast<uint32_t>(Core::tick_capacity + 1), 1}) ==
              VISE_ERR_NOT_SUPPORTED);
        CHECK(disabled.ui_count() == 0);
    }

    // Registration validation, capacity, ownership, handle disjointness, and generation reuse.
    {
        Core core(nullptr, nullptr, true);
        CHECK(core.overlay_enabled());
        CHECK(core.ui_count() == 0);

        Core::Plugin first(core);
        Core::Plugin second(core);
        CHECK(first.start(init_first) == VISE_OK);
        CHECK(second.start(init_second) == VISE_OK);
        const vise::Host api(first_api);
        const vise::Host other(second_api);

        CHECK(api.has_capability("script_tick"));
        CHECK(api.has_capability("overlay"));

        CHECK(api.register_ui("Tab", count_ui, nullptr, nullptr) == VISE_ERR_INVALID_ARG);

        vise_handle_t rejected{1, 1};
        CHECK(api.register_ui("Tab", nullptr, nullptr, &rejected) == VISE_ERR_INVALID_ARG);
        CHECK(rejected.id == 0 && rejected.generation == 0);

        rejected = {1, 1};
        CHECK(api.register_ui("", count_ui, nullptr, &rejected) == VISE_ERR_INVALID_ARG);
        CHECK(rejected.id == 0 && rejected.generation == 0);

        rejected = {1, 1};
        CHECK(first_api->register_ui(first_api->ctx, {nullptr, 3}, count_ui, nullptr, &rejected) ==
              VISE_ERR_INVALID_ARG);
        CHECK(rejected.id == 0 && rejected.generation == 0);

        rejected = {1, 1};
        CHECK(first_api->register_ui(first_api->ctx, {nullptr, 0}, count_ui, nullptr, &rejected) ==
              VISE_ERR_INVALID_ARG);
        CHECK(rejected.id == 0 && rejected.generation == 0);

        const std::string too_long(Core::max_ui_tab_name + 1, 'x');
        rejected = {1, 1};
        CHECK(api.register_ui(too_long, count_ui, nullptr, &rejected) == VISE_ERR_INVALID_ARG);
        CHECK(rejected.id == 0 && rejected.generation == 0);

        CHECK(api.unregister_ui({}) == VISE_ERR_NOT_FOUND);

        std::array<int, Core::ui_capacity> calls{};
        std::array<vise_handle_t, Core::ui_capacity> handles{};
        const std::string max_tab(Core::max_ui_tab_name, 'm');
        for (std::size_t i = 0; i < handles.size(); ++i) {
            const std::string_view name = i == 0 ? std::string_view(max_tab) : "Tab";
            CHECK(api.register_ui(name, count_ui, &calls[i], &handles[i]) == VISE_OK);
        }
        CHECK(core.ui_count() == Core::ui_capacity);

        rejected = handles.front();
        CHECK(api.register_ui("DifferentName", count_ui, &calls.front(), &rejected) ==
              VISE_ERR_ALREADY_REGISTERED);
        CHECK(rejected.id == 0 && rejected.generation == 0);

        rejected = handles.front();
        CHECK(api.register_ui("Overflow", count_ui, nullptr, &rejected) == VISE_ERR_OUT_OF_MEMORY);
        CHECK(rejected.id == 0 && rejected.generation == 0);

        CHECK(other.unregister_ui(handles.front()) == VISE_ERR_NOT_FOUND);

        // Tick and UI handle spaces must be disjoint.
        int tick_calls = 0;
        vise_handle_t tick_handle{};
        CHECK(api.register_tick(count_tick, &tick_calls, &tick_handle) == VISE_OK);
        CHECK(api.unregister_ui(tick_handle) == VISE_ERR_NOT_FOUND);
        CHECK(api.unregister_tick(handles.front()) == VISE_ERR_NOT_FOUND);
        CHECK(core.dispatch(0.25) == VISE_OK && tick_calls == 1);
        CHECK(core.dispatch_ui() == VISE_OK);
        for (int count : calls)
            CHECK(count == 1);
        CHECK(api.unregister_tick(tick_handle) == VISE_OK);

        const auto old = handles.front();
        CHECK(api.unregister_ui(old) == VISE_OK);
        CHECK(core.ui_count() == Core::ui_capacity - 1);
        CHECK(api.unregister_ui(old) == VISE_ERR_NOT_FOUND);

        vise_handle_t reused{};
        CHECK(other.register_ui("Reused", count_ui, &calls[1], &reused) == VISE_OK);
        CHECK(reused.id == old.id && reused.generation != old.generation);
        CHECK(other.unregister_ui(old) == VISE_ERR_NOT_FOUND);
        CHECK(api.unregister_ui(reused) == VISE_ERR_NOT_FOUND);

        first.stop();
        CHECK(core.ui_count() == 1);
        CHECK(core.dispatch_ui() == VISE_OK);
        CHECK(calls.front() == 1 && calls[1] == 2);
        CHECK(other.unregister_ui(reused) == VISE_OK);
        CHECK(core.ui_count() == 0);
    }

    // Dispatch order, copied tab names, mutation during dispatch, and re-entrancy guards.
    {
        Core core(nullptr, nullptr, true);
        Core::Plugin first(core);
        Core::Plugin second(core);
        CHECK(first.start(init_first) == VISE_OK);
        CHECK(second.start(init_second) == VISE_OK);
        const vise::Host api(first_api);
        const vise::Host other(second_api);

        UiDispatchTrace trace{core, api};
        char tab_a[] = "Alpha";
        char tab_b[] = "Beta";
        char tab_c[] = "Gamma";
        vise_handle_t a{}, c{};
        CHECK(api.register_ui(tab_a, ui_a, &trace, &a) == VISE_OK);
        CHECK(api.register_ui(tab_b, ui_b, &trace, &trace.remove) == VISE_OK);
        CHECK(other.register_ui(tab_c, ui_c, &trace, &c) == VISE_OK);

        // Overwrite caller stack strings to verify tab names were copied into slot storage.
        std::memset(tab_a, '#', sizeof(tab_a) - 1);
        std::memset(tab_b, '#', sizeof(tab_b) - 1);
        std::memset(tab_c, '#', sizeof(tab_c) - 1);

        CHECK(core.dispatch_ui(observe_ui_tab, &trace) == VISE_OK);
        CHECK(trace.nested_ui == VISE_ERR_UNAVAILABLE);
        CHECK(trace.nested_tick == VISE_ERR_UNAVAILABLE);
        CHECK(trace.removal == VISE_OK && trace.addition == VISE_OK);
        CHECK(trace.added.id == trace.remove.id &&
              trace.added.generation != trace.remove.generation);
        CHECK(trace.events == "AC");
        CHECK(trace.observed_tabs.size() == 2);
        CHECK(trace.observed_tabs[0] == "Alpha" && trace.observed_tabs[1] == "Gamma");

        CHECK(core.dispatch_ui(observe_ui_tab, &trace) == VISE_OK);
        CHECK(trace.events == "ACACD");
        CHECK(trace.observed_tabs.size() == 5);
        CHECK(trace.observed_tabs[2] == "Alpha");
        CHECK(trace.observed_tabs[3] == "Gamma");
        CHECK(trace.observed_tabs[4] == "Delta");

        // dispatch_ui from inside tick dispatch is also rejected.
        CrossDispatchTrace cross{core};
        vise_handle_t tick{};
        CHECK(api.register_tick(dispatch_ui_from_tick, &cross, &tick) == VISE_OK);
        CHECK(core.dispatch(0.1) == VISE_OK);
        CHECK(cross.called && cross.status == VISE_ERR_UNAVAILABLE);
    }

    // Deferred stop from a UI callback.
    {
        Core core(nullptr, nullptr, true);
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
        CHECK(first.register_ui("Stopper", request_ui_stop, &trace, &request) == VISE_OK);
        CHECK(first.register_ui("Skipped", count_ui, &skipped_count, &skipped) == VISE_OK);
        CHECK(second.register_ui("Peer", count_ui, &peer_count, &peer) == VISE_OK);
        CHECK(core.ui_count() == 3);

        CHECK(core.dispatch_ui() == VISE_OK);
        CHECK(trace.count == 3 && std::string_view(trace.events.data(), 3) == "BES");
        CHECK(stopping.info() == nullptr && skipped_count == 0 && peer_count == 1);
        CHECK(core.ui_count() == 1);
        CHECK(!first.has_capability("overlay"));
        CHECK(first.unregister_ui(request) == VISE_ERR_NOT_FOUND);
        CHECK(first.unregister_ui(skipped) == VISE_ERR_NOT_FOUND);

        vise_handle_t denied = peer;
        CHECK(first.register_ui("Denied", count_ui, nullptr, &denied) == VISE_ERR_UNAVAILABLE);
        CHECK(denied.id == 0 && denied.generation == 0);

        stopping.stop();
        CHECK(core.dispatch_ui() == VISE_OK);
        CHECK(trace.count == 3 && skipped_count == 0 && peer_count == 2);
    }

    // Failed init, rejected metadata, and explicit stop clean up registered UI callbacks.
    {
        Core core(nullptr, nullptr, true);
        Core::Plugin survivor(core);
        CHECK(survivor.start(init_second) == VISE_OK);
        const vise::Host other(second_api);
        int survivor_calls = 0;
        vise_handle_t survivor_handle{};
        CHECK(other.register_ui("Survivor", count_ui, &survivor_calls, &survivor_handle) ==
              VISE_OK);
        CHECK(core.ui_count() == 1);

        rejected_ui_calls = 0;
        rejected_ui_handle = {};
        Core::Plugin plugin(core);
        CHECK(plugin.start(init_ui_rejected) == VISE_ERR_INTERNAL);
        const vise::Host api(first_api);
        CHECK(core.ui_count() == 1);
        CHECK(api.unregister_ui(rejected_ui_handle) == VISE_ERR_NOT_FOUND);
        CHECK(core.dispatch_ui() == VISE_OK && rejected_ui_calls == 0 && survivor_calls == 1);

        CHECK(plugin.start(init_ui_bad_metadata) == VISE_ERR_ABI_MISMATCH);
        CHECK(core.ui_count() == 1);
        CHECK(api.unregister_ui(rejected_ui_handle) == VISE_ERR_NOT_FOUND);
        CHECK(core.dispatch_ui() == VISE_OK && rejected_ui_calls == 0 && survivor_calls == 2);

        CHECK(plugin.start(init_first) == VISE_OK);
        int active_calls = 0;
        vise_handle_t h1{}, h2{};
        CHECK(api.register_ui("One", count_ui, &active_calls, &h1) == VISE_OK);
        CHECK(api.register_ui("Two", count_ui, &rejected_ui_calls, &h2) == VISE_OK);
        CHECK(core.ui_count() == 3);
        CHECK(core.dispatch_ui() == VISE_OK && active_calls == 1 && rejected_ui_calls == 1 &&
              survivor_calls == 3);

        plugin.stop();
        CHECK(core.ui_count() == 1);
        CHECK(api.unregister_ui(h1) == VISE_ERR_NOT_FOUND);
        CHECK(api.unregister_ui(h2) == VISE_ERR_NOT_FOUND);
        CHECK(core.dispatch_ui() == VISE_OK && active_calls == 1 && rejected_ui_calls == 1 &&
              survivor_calls == 4);
    }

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

    if (scenario == "ui_overlay")
        return ui_overlay() ? 0 : 1;

    std::fputs(
        "Expected registration, dispatch, lifecycle, shutdown, deferred_stop, diagnostics, or "
        "ui_overlay\n",
        stderr);
    return 2;
}
