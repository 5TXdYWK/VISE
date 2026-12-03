#pragma once

/* Thin C++20 wrapper over vise.h. Types that cross the DLL boundary
 * are still the C ones; this header just makes them less awkward to call. */

#include "vise.h"

#include <string_view>

namespace vise {

inline vise_str_view_t view(std::string_view s) noexcept
{
    return {s.data(), s.size()};
}

inline std::string_view view(vise_str_view_t s) noexcept
{
    return {s.data, s.len};
}

inline vise_status_t fill_info(vise_plugin_info_v1 *info,
                               std::string_view name,
                               std::string_view version,
                               std::string_view author) noexcept
{
    if (!info)
        return VISE_ERR_INVALID_ARG;

    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = VISE_ABI_MINOR;
    info->name = view(name);
    info->version = view(version);
    info->author = view(author);
    return VISE_OK;
}

class Host {
public:
    explicit Host(const vise_host_api_v1 *api) noexcept : api_(api) {}

    explicit operator bool() const noexcept { return api_ != nullptr; }

    const vise_host_api_v1 *get() const noexcept { return api_; }

    /* Major must match, host minor must be >= this header, size must cover
     * the vtable this plugin was compiled against. */
    vise_status_t check() const noexcept
    {
        if (!api_)
            return VISE_ERR_INVALID_ARG;
        return vise_host_compatible(api_) ? VISE_OK : VISE_ERR_ABI_MISMATCH;
    }

    void log(vise_log_level_t level, std::string_view message) const noexcept
    {
        if (!api_ || !api_->log)
            return;
        api_->log(api_->ctx, level, view(message));
    }

    vise_status_t register_tick(vise_tick_fn fn, void *user,
                                vise_handle_t *out_handle) const noexcept
    {
        if (!api_ || !api_->register_tick)
            return VISE_ERR_NOT_SUPPORTED;
        return api_->register_tick(api_->ctx, fn, user, out_handle);
    }

    vise_status_t unregister_tick(vise_handle_t handle) const noexcept
    {
        if (!api_ || !api_->unregister_tick)
            return VISE_ERR_NOT_SUPPORTED;
        return api_->unregister_tick(api_->ctx, handle);
    }

    vise_status_t query_capability(std::string_view name, int32_t *out_present) const noexcept
    {
        if (!api_ || !api_->query_capability)
            return VISE_ERR_NOT_SUPPORTED;
        return api_->query_capability(api_->ctx, view(name), out_present);
    }

    bool has_capability(std::string_view name) const noexcept
    {
        int32_t present = 0;
        return query_capability(name, &present) == VISE_OK && present != 0;
    }

    vise_status_t register_ui(std::string_view tab_name, vise_ui_fn fn, void *user,
                              vise_handle_t *out_handle) const noexcept
    {
        if (!api_ || !api_->register_ui)
            return VISE_ERR_NOT_SUPPORTED;
        return api_->register_ui(api_->ctx, view(tab_name), fn, user, out_handle);
    }

    vise_status_t unregister_ui(vise_handle_t handle) const noexcept
    {
        if (!api_ || !api_->unregister_ui)
            return VISE_ERR_NOT_SUPPORTED;
        return api_->unregister_ui(api_->ctx, handle);
    }

private:
    const vise_host_api_v1 *api_;
};

} /* namespace vise */
