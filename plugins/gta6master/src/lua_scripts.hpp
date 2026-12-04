#pragma once

#include "i18n.hpp"

#include <imgui.h>

#include <string_view>

namespace lua_scripts {

inline bool initialize() noexcept { return true; }
inline void shutdown() noexcept {}
inline void draw_registered_tabs() noexcept {}
inline void emit_event(std::string_view) noexcept {}

inline void draw_manager_tab(i18n::Language language) {
    ImGui::Spacing();
    if (language == i18n::Language::SimplifiedChinese) {
        ImGui::TextColored(ImVec4(0.55f, 0.78f, 1.0f, 1.0f), "VISE Luau 脚本运行时");
        ImGui::Spacing();
        ImGui::TextWrapped(
            "在此 VISE 插件版本中，脚本运行由 VISE 内置的 vise-luau.asi 插件负责。"
            "请将您的 .luau / .lua 脚本放入游戏目录下的 scripts/ 文件夹，VISE 将自动加载并支持热重载。");
    } else {
        ImGui::TextColored(ImVec4(0.55f, 0.78f, 1.0f, 1.0f), "VISE Luau Scripting Runtime");
        ImGui::Spacing();
        ImGui::TextWrapped(
            "In this VISE .asi port, scripting is handled by VISE's first-party vise-luau.asi plugin. "
            "Drop your .luau / .lua scripts into the scripts/ directory next to the game executable "
            "for automatic loading and hot-reload.");
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("Plugin: vise-luau.asi  |  Directory: scripts/");
}

} // namespace lua_scripts
