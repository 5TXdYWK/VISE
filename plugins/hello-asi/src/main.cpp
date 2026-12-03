#include <vise.hpp>

static void on_tick(void * /*user*/, double /*dt_seconds*/)
{
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1 *host, vise_plugin_info_v1 *info)
{
    vise::fill_info(info, "hello-asi", "0.1.0", "example");

    vise::Host api(host);
    const vise_status_t st = api.check();
    if (st != VISE_OK)
        return st;

    api.log(VISE_LOG_INFO, "hello-asi loaded");

    vise_handle_t tick{};
    return api.register_tick(&on_tick, nullptr, &tick);
}
