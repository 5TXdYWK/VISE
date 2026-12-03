#include <vise.hpp>

static void VISE_CALL on_tick(void* user, double /*dt_seconds*/)
{
    const auto* host = static_cast<const vise_host_api_v1*>(user);
    vise::Host(host).log(VISE_LOG_INFO, "hello-asi tick");
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1 *host, vise_plugin_info_v1 *info)
{
    vise::Host api(host);
    const auto checked = api.check();
    if (checked != VISE_OK)
        return checked;

    const auto filled = vise::fill_info(info, "hello-asi", "0.1.0", "example");
    if (filled != VISE_OK)
        return filled;

    api.log(VISE_LOG_INFO, "hello-asi loaded");

    vise_handle_t tick{};
    return api.register_tick(&on_tick, const_cast<vise_host_api_v1*>(host), &tick);
}
