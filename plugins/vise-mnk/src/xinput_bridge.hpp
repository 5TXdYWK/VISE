#pragma once

#include "mnk_mapper.hpp"

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <Windows.h>
#endif

#include <cstdint>

namespace vise_mnk {

// Dynamic bridge to VISE's xinput1_4.dll proxy exports.
class XInputVirtualBridge {
public:
    using SetVirtualPadFn = void(__cdecl*)(const VirtualGamepad* pad, std::int32_t enabled);
    using HasPhysicalPadFn = std::int32_t(__cdecl*)(std::uint32_t user_index);
    using GetSuppressMaskFn = std::uint32_t(__cdecl*)(void);

    bool attach() noexcept {
#ifdef _WIN32
        if (set_virtual_pad_ != nullptr) {
            return true;
        }
        // Only bind to an already-loaded xinput1_4.dll so we never trigger unexpected DLL loads
        // in offline test harnesses.
        HMODULE mod = GetModuleHandleW(L"xinput1_4.dll");
        if (mod == nullptr) {
            return false;
        }
        auto set_fn = reinterpret_cast<SetVirtualPadFn>(
            GetProcAddress(mod, "vise_xinput_set_virtual_pad"));
        if (set_fn == nullptr) {
            return false;
        }
        set_virtual_pad_ = set_fn;
        has_physical_pad_ = reinterpret_cast<HasPhysicalPadFn>(
            GetProcAddress(mod, "vise_xinput_has_physical_pad"));
        get_suppress_mask_ = reinterpret_cast<GetSuppressMaskFn>(
            GetProcAddress(mod, "vise_xinput_get_suppress_mask"));
        return true;
#else
        return false;
#endif
    }

    [[nodiscard]] bool available() const noexcept {
        return set_virtual_pad_ != nullptr;
    }

    void set_virtual_pad(const VirtualGamepad* pad, bool enabled) const noexcept {
        if (set_virtual_pad_ != nullptr) {
            set_virtual_pad_(pad, enabled ? 1 : 0);
        }
    }

    [[nodiscard]] bool has_physical_pad(std::uint32_t user_index = 0u) const noexcept {
        if (has_physical_pad_ == nullptr) {
            return false;
        }
        return has_physical_pad_(user_index) != 0;
    }

    [[nodiscard]] std::uint32_t suppress_mask() const noexcept {
        if (get_suppress_mask_ == nullptr) {
            return 0u;
        }
        return get_suppress_mask_();
    }

    void detach() noexcept {
        if (set_virtual_pad_ != nullptr) {
            set_virtual_pad_(nullptr, 0);
        }
        set_virtual_pad_ = nullptr;
        has_physical_pad_ = nullptr;
        get_suppress_mask_ = nullptr;
    }

private:
    SetVirtualPadFn set_virtual_pad_ = nullptr;
    HasPhysicalPadFn has_physical_pad_ = nullptr;
    GetSuppressMaskFn get_suppress_mask_ = nullptr;
};

} // namespace vise_mnk
