#include "menu_app.hpp"

#include "ipc.hpp"
#include "game_features.hpp"
#include "i18n.hpp"
#include "logger.hpp"
#include "lua_scripts.hpp"
#include "native_invoker.hpp"
#include "world_features.hpp"
#include "trainer_features.hpp"
#include "player_progress.hpp"
#include "vehicle_spawn.hpp"

#include <d3d11.h>
#include <dwmapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

using Microsoft::WRL::ComPtr;
using i18n::Text;

struct WeaponPreset {
    std::uint32_t key;
    const char* name;
    int category;
};

constexpr WeaponPreset weapon_presets[]{
#include "weapon_catalog.inc"
};

constexpr const char* weapon_categories[][2]{
    {"Pistols", "手枪"}, {"Revolvers", "左轮手枪"}, {"Submachine Guns", "冲锋枪"},
    {"Shotguns", "霰弹枪"}, {"Assault Rifles", "突击步枪"}, {"Tactical Rifles", "战术步枪"},
    {"Sniper Rifles", "狙击步枪"}, {"Machine Guns", "机枪"}, {"Launchers", "发射器"},
    {"Explosives", "爆炸物"}, {"Special", "特殊武器"}, {"Melee", "近战武器"},
    {"Sports", "运动装备"}, {"Equipment", "装备"},
};
constexpr int weapon_explosive_category = 9;
constexpr UINT menu_hotkey_options[]{VK_INSERT, VK_F5, VK_HOME, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_END, VK_DELETE};
constexpr const char* menu_hotkey_names[]{"Insert", "F5", "Home", "F6", "F7", "F8", "F9", "F10", "End", "Delete"};

constexpr float kHeaderBannerHeight = 62.0f;
constexpr float kSubheaderBarHeight = 26.0f;
constexpr float kFooterBarHeight = 32.0f;
constexpr int kDragAreaBaseHeight = 88;

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size, nullptr, nullptr);
    result.resize(static_cast<std::size_t>(size - 1));
    return result;
}

bool file_exists(const std::wstring& path) noexcept {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

struct WindowCandidate {
    DWORD pid{};
    HWND best{};
    LONG64 best_area{};
};

BOOL CALLBACK find_game_window_proc(HWND window, LPARAM param) {
    if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) != nullptr) return TRUE;
    auto& state = *reinterpret_cast<WindowCandidate*>(param);
    DWORD owner{};
    GetWindowThreadProcessId(window, &owner);
    if (owner != state.pid) return TRUE;

    wchar_t class_name[128]{};
    if (GetClassNameW(window, class_name, static_cast<int>(std::size(class_name))) > 0 &&
        wcscmp(class_name, gta6master_window_class) == 0) {
        return TRUE;
    }

    RECT rect{};
    if (!GetClientRect(window, &rect) || rect.right <= 0 || rect.bottom <= 0) return TRUE;
    const LONG64 area = static_cast<LONG64>(rect.right) * rect.bottom;
    if (area > state.best_area) {
        state.best_area = area;
        state.best = window;
    }
    return TRUE;
}

HWND find_current_process_game_window() {
    WindowCandidate state{};
    state.pid = GetCurrentProcessId();
    EnumWindows(&find_game_window_proc, reinterpret_cast<LPARAM>(&state));
    return state.best;
}

LRESULT CALLBACK menu_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCHITTEST && GetPropW(window, L"gta6master.speedometer.overlay"))
        return HTTRANSPARENT;
    if (message == WM_NCHITTEST) {
        const LRESULT hit = DefWindowProcW(window, message, wparam, lparam);
        if (hit != HTCLIENT) return hit;
        POINT point{
            static_cast<short>(LOWORD(lparam)),
            static_cast<short>(HIWORD(lparam)),
        };
        if (!ScreenToClient(window, &point)) return hit;
        const int drag_height = MulDiv(kDragAreaBaseHeight, static_cast<int>(GetDpiForWindow(window)),
            USER_DEFAULT_SCREEN_DPI);
        if (point.y >= 0 && point.y < drag_height) return HTCAPTION;
        return hit;
    }
    if (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_KEYMENU) return 0;
    if (message == WM_CLOSE) {
        ShowWindow(window, SW_HIDE);
        return 0;
    }
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) {
        return 1;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

void apply_vice_dusk_theme(ImGuiStyle& style, float dpi_scale) {
    ImGui::StyleColorsDark(&style);

    style.WindowPadding = ImVec2(14.0f, 12.0f);
    style.FramePadding = ImVec2(10.0f, 6.0f);
    style.CellPadding = ImVec2(8.0f, 5.0f);
    style.ItemSpacing = ImVec2(10.0f, 9.0f);
    style.ItemInnerSpacing = ImVec2(7.0f, 5.0f);
    style.IndentSpacing = 18.0f;
    style.ScrollbarSize = 11.0f;
    style.GrabMinSize = 10.0f;

    style.WindowRounding = 0.0f;
    style.ChildRounding = 3.0f;
    style.FrameRounding = 3.0f;
    style.PopupRounding = 3.0f;
    style.ScrollbarRounding = 4.0f;
    style.GrabRounding = 2.0f;
    style.TabRounding = 2.0f;

    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.TabBorderSize = 0.0f;
    style.TabBarBorderSize = 1.0f;
    style.SeparatorTextBorderSize = 1.0f;
    style.SeparatorTextAlign = ImVec2(0.0f, 0.5f);
    style.SeparatorTextPadding = ImVec2(10.0f, 4.0f);

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                   = ImVec4(0.95f, 0.97f, 1.00f, 1.00f);
    c[ImGuiCol_TextDisabled]           = ImVec4(0.55f, 0.62f, 0.74f, 1.00f);
    c[ImGuiCol_WindowBg]               = ImVec4(0.055f, 0.067f, 0.094f, 1.00f);
    c[ImGuiCol_ChildBg]                = ImVec4(0.043f, 0.052f, 0.076f, 1.00f);
    c[ImGuiCol_PopupBg]                = ImVec4(0.067f, 0.082f, 0.118f, 0.98f);
    c[ImGuiCol_Border]                 = ImVec4(0.20f, 0.28f, 0.44f, 0.72f);
    c[ImGuiCol_BorderShadow]           = ImVec4(0.00f, 0.00f, 0.00f, 0.35f);

    c[ImGuiCol_FrameBg]                = ImVec4(0.086f, 0.106f, 0.153f, 1.00f);
    c[ImGuiCol_FrameBgHovered]         = ImVec4(0.17f, 0.25f, 0.40f, 1.00f);
    c[ImGuiCol_FrameBgActive]          = ImVec4(0.22f, 0.38f, 0.68f, 1.00f);

    c[ImGuiCol_TitleBg]                = ImVec4(0.04f, 0.05f, 0.08f, 1.00f);
    c[ImGuiCol_TitleBgActive]          = ImVec4(0.09f, 0.16f, 0.32f, 1.00f);
    c[ImGuiCol_TitleBgCollapsed]       = ImVec4(0.04f, 0.05f, 0.08f, 0.85f);
    c[ImGuiCol_MenuBarBg]              = ImVec4(0.03f, 0.04f, 0.06f, 1.00f);

    c[ImGuiCol_ScrollbarBg]            = ImVec4(0.04f, 0.05f, 0.07f, 0.90f);
    c[ImGuiCol_ScrollbarGrab]          = ImVec4(0.22f, 0.30f, 0.46f, 1.00f);
    c[ImGuiCol_ScrollbarGrabHovered]   = ImVec4(0.36f, 0.50f, 0.74f, 1.00f);
    c[ImGuiCol_ScrollbarGrabActive]    = ImVec4(0.45f, 0.72f, 0.98f, 1.00f);

    c[ImGuiCol_CheckMark]              = ImVec4(0.45f, 0.86f, 1.00f, 1.00f);
    c[ImGuiCol_SliderGrab]             = ImVec4(0.38f, 0.70f, 0.96f, 1.00f);
    c[ImGuiCol_SliderGrabActive]       = ImVec4(0.76f, 0.92f, 1.00f, 1.00f);

    // Classic GTA high-contrast button & selection rows: crisp Vice Dusk slate
    // with luminous silver-blue hovered/active states.
    c[ImGuiCol_Button]                 = ImVec4(0.114f, 0.149f, 0.224f, 1.00f);
    c[ImGuiCol_ButtonHovered]          = ImVec4(0.235f, 0.392f, 0.690f, 1.00f);
    c[ImGuiCol_ButtonActive]           = ImVec4(0.310f, 0.545f, 0.890f, 1.00f);

    c[ImGuiCol_Header]                 = ImVec4(0.165f, 0.285f, 0.520f, 0.95f);
    c[ImGuiCol_HeaderHovered]          = ImVec4(0.285f, 0.455f, 0.760f, 1.00f);
    c[ImGuiCol_HeaderActive]           = ImVec4(0.350f, 0.580f, 0.920f, 1.00f);

    c[ImGuiCol_Separator]              = ImVec4(0.19f, 0.26f, 0.40f, 0.85f);
    c[ImGuiCol_SeparatorHovered]       = ImVec4(0.35f, 0.62f, 0.95f, 1.00f);
    c[ImGuiCol_SeparatorActive]        = ImVec4(0.45f, 0.80f, 1.00f, 1.00f);

    c[ImGuiCol_ResizeGrip]             = ImVec4(0.25f, 0.40f, 0.68f, 0.40f);
    c[ImGuiCol_ResizeGripHovered]      = ImVec4(0.38f, 0.62f, 0.95f, 0.80f);
    c[ImGuiCol_ResizeGripActive]       = ImVec4(0.50f, 0.82f, 1.00f, 1.00f);

    c[ImGuiCol_Tab]                    = ImVec4(0.082f, 0.102f, 0.148f, 1.00f);
    c[ImGuiCol_TabHovered]             = ImVec4(0.220f, 0.370f, 0.660f, 1.00f);
    c[ImGuiCol_TabSelected]            = ImVec4(0.175f, 0.335f, 0.640f, 1.00f);
    c[ImGuiCol_TabSelectedOverline]    = ImVec4(0.360f, 0.800f, 1.000f, 1.00f);
    c[ImGuiCol_TabDimmed]              = ImVec4(0.065f, 0.080f, 0.115f, 1.00f);
    c[ImGuiCol_TabDimmedSelected]      = ImVec4(0.130f, 0.230f, 0.440f, 1.00f);
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.240f, 0.520f, 0.820f, 1.00f);

    c[ImGuiCol_TextSelectedBg]         = ImVec4(0.28f, 0.54f, 0.90f, 0.45f);
    c[ImGuiCol_NavHighlight]           = ImVec4(0.86f, 0.93f, 1.00f, 0.95f);

    style.ScaleAllSizes(dpi_scale);
}

class Menu {
public:
    explicit Menu(HINSTANCE instance) : instance_(instance) {}
    ~Menu() {
        trainer_features::set_menu_window(nullptr);
        if (dx11_ready_) ImGui_ImplDX11_Shutdown();
        if (win32_ready_) ImGui_ImplWin32_Shutdown();
        if (context_) ImGui::DestroyContext(context_);
        if (device_context_) device_context_->ClearState();
        if (window_) DestroyWindow(window_);
        if (class_registered_) UnregisterClassW(gta6master_window_class, instance_);
    }

    bool initialize(HWND game) {
        WNDCLASSW cls{};
        cls.lpfnWndProc = menu_proc;
        cls.hInstance = instance_;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = gta6master_window_class;
        class_registered_ = RegisterClassW(&cls) != 0;
        if (!class_registered_) return false;

        dpi_scale_ = static_cast<float>(GetDpiForWindow(game)) / USER_DEFAULT_SCREEN_DPI;
        if (dpi_scale_ <= 0.0f) dpi_scale_ = 1.0f;
        width_ = static_cast<int>(650 * dpi_scale_);
        height_ = static_cast<int>(560 * dpi_scale_);
        load_preferences();
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW, gta6master_window_class,
            i18n::wide(language_, Text::AppTitle),
            WS_POPUP, 0, 0, width_, height_, game, nullptr, instance_, nullptr);
        if (!window_) return false;

        // Crisp rounded corners on Windows 11 DWM when supported (ignored gracefully on older builds).
        constexpr DWORD kDwmwaWindowCornerPreference = 33;
        const DWORD corner_pref = 2; // DWMWCP_ROUND
        (void)DwmSetWindowAttribute(window_, kDwmwaWindowCornerPreference, &corner_pref, sizeof(corner_pref));

        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.OutputWindow = window_;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        HRESULT result = create_device(D3D_DRIVER_TYPE_HARDWARE, desc);
        if (FAILED(result)) result = create_device(D3D_DRIVER_TYPE_WARP, desc);
        if (FAILED(result)) return false;

        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width_;
        buffer_height_ = height_;
        ComPtr<IDXGIFactory> factory;
        if (SUCCEEDED(swap_chain_->GetParent(IID_PPV_ARGS(&factory)))) {
            factory->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        }

        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

        load_fonts(io);
        refresh_language();

        auto& style = ImGui::GetStyle();
        apply_vice_dusk_theme(style, dpi_scale_);

        win32_ready_ = ImGui_ImplWin32_Init(window_);
        dx11_ready_ = win32_ready_ && ImGui_ImplDX11_Init(device_.Get(), device_context_.Get());
        return dx11_ready_;
    }

    void run(HWND game, HANDLE stop) {
        bool previous_menu_primary = (GetAsyncKeyState(static_cast<int>(menu_hotkey_primary_)) & 0x8000) != 0;
        bool previous_menu_secondary = (GetAsyncKeyState(static_cast<int>(menu_hotkey_secondary_)) & 0x8000) != 0;
        bool previous_escape = false;
        bool previous_waypoint_hotkey = (GetAsyncKeyState(static_cast<int>(waypoint_hotkey_)) & 0x8000) != 0;
        while (true) {
            const bool visible = IsWindowVisible(window_) != FALSE;
            const auto timeout = visible ? 12u : 30u;
            const DWORD wait = MsgWaitForMultipleObjects(1, &stop, FALSE, timeout, QS_ALLINPUT);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED || !IsWindow(game)) break;
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) return;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            const auto foreground = GetForegroundWindow();
            const bool menu_primary = (GetAsyncKeyState(static_cast<int>(menu_hotkey_primary_)) & 0x8000) != 0;
            const bool menu_secondary = (GetAsyncKeyState(static_cast<int>(menu_hotkey_secondary_)) & 0x8000) != 0;
            const bool escape = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
            const bool waypoint_hotkey = (GetAsyncKeyState(static_cast<int>(waypoint_hotkey_)) & 0x8000) != 0;
            const bool menu_pressed = (menu_primary && !previous_menu_primary) ||
                (menu_secondary && !previous_menu_secondary);
            const bool escape_pressed = escape && !previous_escape;
            const bool waypoint_pressed = waypoint_hotkey && !previous_waypoint_hotkey;
            previous_menu_primary = menu_primary;
            previous_menu_secondary = menu_secondary;
            previous_escape = escape;
            previous_waypoint_hotkey = waypoint_hotkey;

            if (IsWindowVisible(window_) && overlay_active_) {
                if (menu_pressed && foreground == game) {
                    open(game);
                } else if (IsIconic(game) || foreground != game) {
                    ShowWindow(window_, SW_HIDE);
                } else if (FAILED(draw())) {
                    break;
                }
            } else if (IsWindowVisible(window_)) {
                if ((menu_pressed && (foreground == window_ || foreground == game)) ||
                    (escape_pressed && foreground == window_)) {
                    close(game);
                } else if (IsIconic(game) || (foreground != window_ && foreground != game)) {
                    ShowWindow(window_, SW_HIDE);
                } else if (FAILED(draw())) {
                    break;
                }
            } else if (foreground == game && !IsIconic(game)) {
                if (overlay_enabled_ && overlay_active_) {
                    show_speedometer_overlay(game);
                    if (FAILED(draw())) break;
                } else if (menu_pressed) {
                    open(game);
                } else if (waypoint_pressed) {
                    game_features::teleport_to_waypoint();
                }
            }
        }
        close(game, false);
    }

private:
    void load_fonts(ImGuiIO& io) {
        std::wstring windows_directory(MAX_PATH, L'\0');
        const UINT windows_directory_length = GetWindowsDirectoryW(
            windows_directory.data(), static_cast<UINT>(windows_directory.size()));
        const float font_pixels = 16.0f * dpi_scale_;
        bool loaded_scaled_font = false;

        if (windows_directory_length > 0 && windows_directory_length < windows_directory.size()) {
            windows_directory.resize(windows_directory_length);
            for (const auto* file : {L"msyh.ttc", L"simsun.ttc"}) {
                const auto wide_path = windows_directory + L"\\Fonts\\" + file;
                if (!file_exists(wide_path)) continue;
                const auto font_path = utf8(wide_path);
                if (io.Fonts->AddFontFromFileTTF(font_path.c_str(), font_pixels, nullptr,
                        io.Fonts->GetGlyphRangesChineseSimplifiedCommon())) {
                    chinese_font_available_ = true;
                    loaded_scaled_font = true;
                    gta6master_log::write("Loaded menu font: " + utf8(file));
                    break;
                }
            }
            if (!loaded_scaled_font) {
                const auto segoe_path = windows_directory + L"\\Fonts\\segoeui.ttf";
                if (file_exists(segoe_path)) {
                    if (io.Fonts->AddFontFromFileTTF(utf8(segoe_path).c_str(), font_pixels)) {
                        loaded_scaled_font = true;
                        gta6master_log::write("Loaded menu font: segoeui.ttf");
                    }
                }
            }
        }

        if (!chinese_font_available_) {
            gta6master_log::write("No Chinese menu font was found. ImGui will use English labels.");
        }
        if (!loaded_scaled_font) {
            io.Fonts->AddFontDefault();
            io.FontGlobalScale = dpi_scale_;
        }
    }

    void refresh_language() {
        if (chinese_font_available_) language_ = i18n::resolve(i18n::load_preference());
    }

    void load_preferences() {
        DWORD value{};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedUnit",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value <= 1)
            speed_unit_ = static_cast<int>(value);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedometerOverlay",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            overlay_enabled_ = value != 0;

        const auto load_hotkey = [](const wchar_t* name, UINT fallback) {
            DWORD stored{};
            DWORD stored_size = sizeof(stored);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name,
                    RRF_RT_REG_DWORD, nullptr, &stored, &stored_size) != ERROR_SUCCESS)
                return fallback;
            const auto found = std::find(std::begin(menu_hotkey_options), std::end(menu_hotkey_options), stored);
            return found == std::end(menu_hotkey_options) ? fallback : static_cast<UINT>(stored);
        };
        menu_hotkey_primary_ = load_hotkey(L"MenuHotkeyPrimary", VK_INSERT);
        menu_hotkey_secondary_ = load_hotkey(L"MenuHotkeySecondary", VK_F5);
        waypoint_hotkey_ = load_hotkey(L"WaypointHotkey", VK_F6);
        if (menu_hotkey_primary_ == menu_hotkey_secondary_) {
            const auto replacement = std::find_if(std::begin(menu_hotkey_options), std::end(menu_hotkey_options),
                [this](UINT key) { return key != menu_hotkey_primary_; });
            if (replacement != std::end(menu_hotkey_options)) menu_hotkey_secondary_ = *replacement;
        }
        if (waypoint_hotkey_ == menu_hotkey_primary_ || waypoint_hotkey_ == menu_hotkey_secondary_) {
            const auto replacement = std::find_if(std::begin(menu_hotkey_options), std::end(menu_hotkey_options),
                [this](UINT key) { return key != menu_hotkey_primary_ && key != menu_hotkey_secondary_; });
            if (replacement != std::end(menu_hotkey_options)) waypoint_hotkey_ = *replacement;
        }
    }

    void save_preference(const wchar_t* name, DWORD value) {
        HKEY key{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\gta6master", 0, nullptr, 0,
                KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
            return;
        }
        const auto result = RegSetValueExW(key, name, 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&value), sizeof(value));
        RegCloseKey(key);
        if (result != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
    }

    HRESULT create_device(D3D_DRIVER_TYPE driver, const DXGI_SWAP_CHAIN_DESC& desc) {
        return D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0,
            D3D11_SDK_VERSION, &desc, swap_chain_.ReleaseAndGetAddressOf(),
            device_.ReleaseAndGetAddressOf(), nullptr, device_context_.ReleaseAndGetAddressOf());
    }

    void open(HWND game) {
        trainer_features::set_menu_window(window_);
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        overlay_active_ = false;
        RemovePropW(window_, L"gta6master.speedometer.overlay");
        set_window_interactive(true);
        if (!resize_window(width_, height_)) return;
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetMonitorInfoW(MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const auto& work = monitor.rcWork;
        const auto x = std::clamp((bounds.left + bounds.right - width_) / 2,
            work.left, std::max(work.left, work.right - width_));
        const auto y = std::clamp((bounds.top + bounds.bottom - height_) / 2,
            work.top, std::max(work.top, work.bottom - height_));
        SetWindowPos(window_, HWND_NOTOPMOST, x, y, width_, height_, SWP_SHOWWINDOW);
        SetForegroundWindow(window_);
        refresh_language();
        if (!was_open) lua_scripts::emit_event("menu.open");
        draw();
    }

    void close(HWND game, bool allow_overlay = true) {
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        if (was_open) lua_scripts::emit_event("menu.close");
        if (allow_overlay && overlay_enabled_ && IsWindow(game) && !IsIconic(game)) {
            show_speedometer_overlay(game);
            return;
        }
        overlay_active_ = false;
        if (GetForegroundWindow() == window_ && IsWindow(game)) SetForegroundWindow(game);
        ShowWindow(window_, SW_HIDE);
    }

    void set_window_interactive(bool interactive) {
        auto extended_style = static_cast<LONG_PTR>(GetWindowLongPtrW(window_, GWL_EXSTYLE));
        if (interactive) extended_style &= ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
        else extended_style |= WS_EX_NOACTIVATE;
        SetWindowLongPtrW(window_, GWL_EXSTYLE, extended_style);
    }

    bool resize_window(int width, int height) {
        if (width == buffer_width_ && height == buffer_height_) return true;
        target_.Reset();
        device_context_->OMSetRenderTargets(0, nullptr, nullptr);
        if (FAILED(swap_chain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                DXGI_FORMAT_UNKNOWN, 0))) return false;
        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width;
        buffer_height_ = height;
        return true;
    }

    void show_speedometer_overlay(HWND game) {
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        const int overlay_width = static_cast<int>(330 * dpi_scale_);
        const int overlay_height = static_cast<int>(84 * dpi_scale_);
        if (!resize_window(overlay_width, overlay_height)) return;
        overlay_active_ = true;
        SetPropW(window_, L"gta6master.speedometer.overlay", reinterpret_cast<HANDLE>(1));
        set_window_interactive(false);
        const int x = bounds.left + (bounds.right - bounds.left - overlay_width) / 2;
        const int y = bounds.bottom - overlay_height - static_cast<int>(36 * dpi_scale_);
        SetWindowPos(window_, HWND_TOPMOST, x, y, overlay_width, overlay_height,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    void draw_vice_header(const char* active_section, const char* hotkey_label) {
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 win_pos = ImGui::GetWindowPos();
        const ImVec2 win_size = ImGui::GetWindowSize();
        const float banner_h = kHeaderBannerHeight * dpi_scale_;
        const float subbar_h = kSubheaderBarHeight * dpi_scale_;
        const float accent_h = std::max(2.0f, 2.0f * dpi_scale_);

        const ImVec2 b_min = win_pos;
        const ImVec2 b_max(win_pos.x + win_size.x, win_pos.y + banner_h);

        // Vice Blue / Dusk gradient header banner.
        dl->AddRectFilledMultiColor(
            b_min, b_max,
            IM_COL32(18, 46, 118, 255),   // top-left: Vice royal dusk blue
            IM_COL32(62, 34, 128, 255),   // top-right: twilight indigo
            IM_COL32(114, 42, 138, 255),  // bottom-right: Vice dusk violet-magenta
            IM_COL32(14, 76, 156, 255));  // bottom-left: ocean twilight blue

        // Subtle luminous top hairline.
        dl->AddRectFilled(
            b_min, ImVec2(b_max.x, b_min.y + 1.0f),
            IM_COL32(140, 210, 255, 90));

        // Signature Vice cyan-to-violet gradient accent bar along banner base.
        dl->AddRectFilledMultiColor(
            ImVec2(b_min.x, b_max.y - accent_h), b_max,
            IM_COL32(64, 204, 255, 255),
            IM_COL32(196, 108, 255, 255),
            IM_COL32(196, 108, 255, 255),
            IM_COL32(64, 204, 255, 255));

        // Banner title: GTAVI MASTER  |  VISE
        ImFont* font = ImGui::GetFont();
        const float title_size = 24.0f * dpi_scale_;
        const char* title_text = "GTAVI MASTER  |  VISE";
        const ImVec2 title_pos(b_min.x + 18.0f * dpi_scale_,
            b_min.y + (banner_h - title_size) * 0.48f);
        dl->AddText(font, title_size, ImVec2(title_pos.x + 1.5f, title_pos.y + 1.5f),
            IM_COL32(6, 10, 22, 190), title_text);
        dl->AddText(font, title_size, title_pos,
            IM_COL32(248, 251, 255, 255), title_text);

        // Sleek ABI 1.1 status pill on the right of the banner.
        const bool bridge_ready = native_invoker::ready();
        const char* badge = bridge_ready ? "ABI 1.1  LIVE" : "ABI 1.1  IDLE";
        const float badge_font_size = 12.5f * dpi_scale_;
        const ImVec2 badge_text_sz = font->CalcTextSizeA(badge_font_size, FLT_MAX, 0.0f, badge);
        const float pad_x = 10.0f * dpi_scale_;
        const float pad_y = 4.0f * dpi_scale_;
        const ImVec2 pill_max(b_max.x - 16.0f * dpi_scale_,
            b_min.y + (banner_h + badge_text_sz.y) * 0.5f + pad_y);
        const ImVec2 pill_min(pill_max.x - badge_text_sz.x - pad_x * 2.0f,
            pill_max.y - badge_text_sz.y - pad_y * 2.0f);
        dl->AddRectFilled(pill_min, pill_max, IM_COL32(8, 12, 22, 185), 3.0f * dpi_scale_);
        dl->AddRect(pill_min, pill_max,
            bridge_ready ? IM_COL32(82, 220, 255, 210) : IM_COL32(160, 175, 200, 140),
            3.0f * dpi_scale_, 0, 1.0f);
        dl->AddText(font, badge_font_size, ImVec2(pill_min.x + pad_x, pill_min.y + pad_y),
            bridge_ready ? IM_COL32(150, 236, 255, 255) : IM_COL32(195, 205, 225, 255), badge);

        // Classic GTAVMenuBase sharp black subheader bar.
        const ImVec2 s_min(b_min.x, b_max.y);
        const ImVec2 s_max(b_max.x, b_max.y + subbar_h);
        dl->AddRectFilled(s_min, s_max, IM_COL32(7, 9, 14, 255));
        dl->AddLine(ImVec2(s_min.x, s_max.y - 1.0f), ImVec2(s_max.x, s_max.y - 1.0f),
            IM_COL32(38, 52, 82, 255), 1.0f);

        const float sub_font_size = 13.0f * dpi_scale_;
        const float sub_y = s_min.y + (subbar_h - sub_font_size) * 0.46f;
        dl->AddText(font, sub_font_size, ImVec2(s_min.x + 18.0f * dpi_scale_, sub_y),
            IM_COL32(142, 204, 255, 255), active_section);

        const ImVec2 hk_size = font->CalcTextSizeA(sub_font_size, FLT_MAX, 0.0f, hotkey_label);
        dl->AddText(font, sub_font_size,
            ImVec2(s_max.x - hk_size.x - 16.0f * dpi_scale_, sub_y),
            IM_COL32(168, 178, 198, 255), hotkey_label);

        ImGui::SetCursorPos(ImVec2(0.0f, banner_h + subbar_h));
    }

    void draw_vice_footer(const char* status_text) {
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 win_pos = ImGui::GetWindowPos();
        const ImVec2 win_size = ImGui::GetWindowSize();
        const float footer_h = kFooterBarHeight * dpi_scale_;
        const ImVec2 f_min(win_pos.x, win_pos.y + win_size.y - footer_h);
        const ImVec2 f_max(win_pos.x + win_size.x, win_pos.y + win_size.y);

        dl->AddRectFilled(f_min, f_max, IM_COL32(7, 9, 14, 255));
        dl->AddLine(f_min, ImVec2(f_max.x, f_min.y), IM_COL32(42, 62, 102, 255), 1.0f);

        // Status indicator dot + status text.
        const float dot_r = 3.5f * dpi_scale_;
        const ImVec2 dot_center(f_min.x + 16.0f * dpi_scale_, f_min.y + footer_h * 0.5f);
        dl->AddCircleFilled(dot_center, dot_r,
            native_invoker::ready() ? IM_COL32(72, 212, 255, 255) : IM_COL32(160, 172, 194, 255));

        ImFont* font = ImGui::GetFont();
        const float status_size = 13.5f * dpi_scale_;
        const float text_y = f_min.y + (footer_h - status_size) * 0.46f;
        dl->AddText(font, status_size, ImVec2(f_min.x + 28.0f * dpi_scale_, text_y),
            IM_COL32(224, 232, 246, 255), status_text ? status_text : "");
    }

    void draw_weapon_acquisition() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto language_column = language_ == i18n::Language::English ? 0 : 1;
        const char* all_categories = text(Text::SpawnAllCategories);
        if (ImGui::BeginCombo(text(Text::WeaponCategory),
                weapon_category_ < 0 ? all_categories : weapon_categories[weapon_category_][language_column])) {
            if (ImGui::Selectable(all_categories, weapon_category_ < 0)) weapon_category_ = -1;
            for (int i = 0; i < static_cast<int>(std::size(weapon_categories)); ++i) {
                if (ImGui::Selectable(weapon_categories[i][language_column], weapon_category_ == i))
                    weapon_category_ = i;
            }
            ImGui::EndCombo();
        }
        weapon_filter_.Draw(text(Text::WeaponSearch));
        const auto matches = [this](const WeaponPreset& weapon) {
            return (weapon_category_ < 0 || weapon.category == weapon_category_) &&
                weapon_filter_.PassFilter(weapon.name);
        };
        if (selected_weapon_ && !matches(*selected_weapon_)) selected_weapon_ = nullptr;
        if (ImGui::BeginCombo(text(Text::WeaponSelection),
                selected_weapon_ ? selected_weapon_->name : text(Text::WeaponSelectPrompt),
                ImGuiComboFlags_HeightLarge)) {
            bool found = false;
            for (const auto& weapon : weapon_presets) {
                if (!matches(weapon)) continue;
                found = true;
                ImGui::PushID(&weapon);
                if (ImGui::Selectable(weapon.name, selected_weapon_ == &weapon)) selected_weapon_ = &weapon;
                if (selected_weapon_ == &weapon) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            if (!found) ImGui::TextDisabled("%s", text(Text::WeaponNoMatches));
            ImGui::EndCombo();
        }
        const int maximum_ammo = selected_weapon_ && selected_weapon_->category == weapon_explosive_category ? 99 : 999;
        weapon_ammo_amount_ = std::clamp(weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::SliderInt(text(Text::WeaponAmmoAmount), &weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_acquisition_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::AcquireWeapon)) && selected_weapon_)
            game_features::acquire_weapon(selected_weapon_->key,
                static_cast<std::uint32_t>(weapon_ammo_amount_));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_equip_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::EquipWeapon)) && selected_weapon_)
            game_features::equip_weapon(selected_weapon_->key);
        ImGui::EndDisabled();
    }

    void draw_map() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto now = GetTickCount64();
        if (now >= next_location_load_) {
            location_file_error_ = !saved_locations::load(locations_);
            next_location_load_ = now + 1000;
        }
        ImGui::BeginDisabled(!game_features::waypoint_teleport_available());
        if (ImGui::Button(text(Text::TeleportToWaypoint))) game_features::teleport_to_waypoint();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::teleport_undo_available() || trainer_features::teleport_busy());
        if (ImGui::Button(text(Text::UndoTeleport))) game_features::undo_last_teleport();
        ImGui::EndDisabled();
        if (trainer_features::teleport_busy() && ImGui::Button(text(Text::CancelTeleport)))
            trainer_features::cancel_teleport();
        ImGui::SeparatorText(text(Text::SavedLocations));
        ImGui::InputText(text(Text::LocationName), location_name_, sizeof(location_name_));
        ImGui::BeginDisabled(!game_features::location_controls_available());
        if (ImGui::Button(text(Text::SaveCurrentLocation))) game_features::save_current_location(location_name_);
        ImGui::EndDisabled();
        if (location_file_error_) ImGui::TextWrapped("%s", text(Text::LocationFileFailed));
        if (ImGui::BeginListBox("##locations", ImVec2(-1, 160 * dpi_scale_))) {
            for (const auto& location : locations_) {
                if (ImGui::Selectable(location.name.c_str(), selected_location_ == location.name)) {
                    selected_location_ = location.name;
                }
            }
            ImGui::EndListBox();
        }
        const auto selected = std::find_if(locations_.begin(), locations_.end(), [this](const auto& location) {
            return location.name == selected_location_;
        });
        ImGui::BeginDisabled(selected == locations_.end() || !game_features::location_controls_available());
        if (ImGui::Button(text(Text::TeleportSavedLocation)) && selected != locations_.end()) {
            game_features::teleport_to_location(*selected);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(selected == locations_.end());
        if (ImGui::Button(text(Text::DeleteSavedLocation))) game_features::remove_saved_location(selected_location_);
        ImGui::EndDisabled();
    }

    void draw_world() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto now = GetTickCount64();
        if (now >= next_world_refresh_) {
            world_features::refresh();
            next_world_refresh_ = now + 500;
        }
        const auto state = world_features::state();
        if (state && state->hour >= 0 && state->hour < 24 && state->minute >= 0 && state->minute < 60) {
            ImGui::Text(text(Text::GameClock), state->hour, state->minute);
        }
        ImGui::SliderInt(text(Text::ClockHour), &clock_hour_, 0, 23);
        ImGui::SliderInt(text(Text::ClockMinute), &clock_minute_, 0, 59);
        ImGui::BeginDisabled(!world_features::clock_available());
        if (ImGui::Button(text(Text::ApplyClock))) world_features::set_clock(clock_hour_, clock_minute_);
        bool hold_clock = world_features::clock_hold_enabled();
        if (ImGui::Checkbox(text(Text::ClockHold), &hold_clock))
            world_features::set_clock_hold(hold_clock, clock_hour_, clock_minute_);
        ImGui::EndDisabled();
        bool pause_clock = world_features::clock_pause_enabled();
        ImGui::BeginDisabled(!world_features::clock_pause_available());
        if (ImGui::Checkbox(text(Text::ClockPause), &pause_clock))
            world_features::set_clock_paused(pause_clock);
        ImGui::EndDisabled();
        ImGui::Separator();
        if (state && state->milliseconds_per_game_minute > 0)
            ImGui::Text(text(Text::ClockInterval), state->milliseconds_per_game_minute);
        ImGui::SliderFloat(text(Text::ClockSpeed), &clock_speed_, 0.1f, 30.0f, "%.1fx");
        ImGui::BeginDisabled(!world_features::clock_speed_available());
        if (ImGui::Button(text(Text::ApplyClockSpeed))) world_features::set_clock_speed(clock_speed_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::RestoreClockSpeed))) world_features::restore_clock_speed();
        ImGui::EndDisabled();
        ImGui::Separator();
        ImGui::SliderFloat(text(Text::TimeScale), &time_scale_, 0.1f, 1.0f, "%.2fx");
        ImGui::BeginDisabled(!world_features::time_scale_available());
        if (ImGui::Button(text(Text::ApplyTimeScale))) world_features::set_time_scale(time_scale_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::RestoreTimeScale))) world_features::restore_time_scale();
        ImGui::EndDisabled();
        ImGui::Separator();
        if (state && !state->weather_types.empty()) {
            if (std::find(state->weather_types.begin(), state->weather_types.end(), selected_weather_) == state->weather_types.end()) {
                selected_weather_ = state->weather_types.front();
            }
            const auto label = [&](std::uint32_t hash) {
                char buffer[96]{};
                sprintf_s(buffer, "%s (0x%08X)", text(world_features::weather_name(hash)), hash);
                return std::string(buffer);
            };
            if (ImGui::BeginCombo(text(Text::WeatherType), label(selected_weather_).c_str())) {
                for (const auto hash : state->weather_types) {
                    if (ImGui::Selectable(label(hash).c_str(), selected_weather_ == hash)) selected_weather_ = hash;
                }
                ImGui::EndCombo();
            }
            ImGui::BeginDisabled(!world_features::weather_available());
            if (ImGui::Button(text(Text::ApplyWeather))) world_features::set_weather(selected_weather_);
            ImGui::EndDisabled();
            ImGui::SameLine();
        } else {
            ImGui::TextWrapped("%s", text(Text::WeatherUnavailable));
        }
        ImGui::BeginDisabled(!world_features::weather_available());
        if (ImGui::Button(text(Text::RestoreWeather))) world_features::restore_weather();
        ImGui::EndDisabled();
    }

    void draw_player_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        const auto now = GetTickCount64();
        if (now >= next_health_refresh_) {
            game_features::refresh_player_health();
            game_features::refresh_player_wanted_level();
            next_health_refresh_ = now + 500;
        }
        if (const auto health = game_features::player_health()) {
            ImGui::Text(text(Text::PlayerHealth), health->current, health->maximum);
            if (health->stamina && health->maximum_stamina) {
                ImGui::Text(text(Text::PlayerStamina), *health->stamina, *health->maximum_stamina);
            }
        }
        ImGui::BeginDisabled(!game_features::health_available());
        if (ImGui::Button(text(Text::RestoreHealth))) game_features::restore_health();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::player_clean_available());
        if (ImGui::Button(text(Text::CleanPlayer))) game_features::clean_player();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::launch_upward_available());
        if (ImGui::Button(text(Text::LaunchUpward))) game_features::launch_upward();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::MoveRate), &move_rate_, 0.2f, 5.0f, "%.1fx"))
            game_features::set_move_rate_multiplier(move_rate_);
        bool fast_run = game_features::fast_run_enabled();
        ImGui::BeginDisabled(!game_features::move_rate_available() || game_features::fast_run_pending());
        if (ImGui::Checkbox(text(Text::FastRun), &fast_run)) game_features::set_fast_run_enabled(fast_run);
        ImGui::EndDisabled();
        bool no_gravity = game_features::no_gravity_enabled();
        ImGui::BeginDisabled(!game_features::no_gravity_available() || game_features::no_gravity_pending());
        if (ImGui::Checkbox(text(Text::NoGravity), &no_gravity))
            game_features::set_no_gravity_enabled(no_gravity);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!trainer_features::armour_available());
        if (ImGui::Button(text(Text::RefillArmour))) trainer_features::refill_armour();
        ImGui::EndDisabled();
        for (const auto feature : {trainer_features::Toggle::NoRagdoll, trainer_features::Toggle::Invisible,
                trainer_features::Toggle::InfiniteBreath, trainer_features::Toggle::NoGrab,
                trainer_features::Toggle::Noclip}) {
            const auto label = feature == trainer_features::Toggle::NoRagdoll ? Text::NoRagdoll :
                feature == trainer_features::Toggle::Invisible ? Text::Invisible :
                feature == trainer_features::Toggle::InfiniteBreath ? Text::InfiniteBreath :
                feature == trainer_features::Toggle::NoGrab ? Text::NoGrab : Text::Noclip;
            bool enabled = trainer_features::enabled(feature);
            const bool feature_available = trainer_features::available(feature);
            ImGui::BeginDisabled(!feature_available);
            if (ImGui::Checkbox(text(label), &enabled)) trainer_features::set_enabled(feature, enabled);
            if (!feature_available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                const auto unavailable_message = feature == trainer_features::Toggle::NoGrab ?
                    Text::NoGrabUnavailable : Text::NoRagdollUnavailable;
                ImGui::SetTooltip("%s", text(unavailable_message));
            }
            ImGui::EndDisabled();
        }
        for (const auto feature : {trainer_features::Toggle::BulletProof, trainer_features::Toggle::FireProof,
                trainer_features::Toggle::ExplosionProof, trainer_features::Toggle::MeleeProof}) {
            const auto label = feature == trainer_features::Toggle::BulletProof ? Text::BulletProof :
                feature == trainer_features::Toggle::FireProof ? Text::FireProof :
                feature == trainer_features::Toggle::ExplosionProof ? Text::ExplosionProof : Text::MeleeProof;
            bool enabled = trainer_features::enabled(feature);
            ImGui::BeginDisabled(!trainer_features::available(feature));
            if (ImGui::Checkbox(text(label), &enabled)) trainer_features::set_enabled(feature, enabled);
            ImGui::EndDisabled();
        }
        if (trainer_features::enabled(trainer_features::Toggle::Noclip)) {
            if (ImGui::SliderFloat(text(Text::NoclipSpeed), &noclip_speed_, 1.0f, 100.0f, "%.1f"))
                trainer_features::set_noclip_speed(noclip_speed_);
            ImGui::TextWrapped("%s", text(Text::NoclipHelp));
        }
        const bool invincible = game_features::invincibility_enabled();
        ImGui::TextUnformatted(text(Text::Invincibility));
        ImGui::SameLine();
        ImGui::TextColored(invincible ? ImVec4(0.38f, 0.90f, 0.62f, 1.0f)
                                      : ImVec4(0.68f, 0.72f, 0.80f, 1.0f),
            "%s", text(invincible ? Text::On : Text::Off));
        ImGui::BeginDisabled(!game_features::invincibility_available());
        if (ImGui::Button(text(invincible ? Text::DisableInvincibility : Text::EnableInvincibility))) {
            game_features::toggle_invincibility();
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::InvincibilityHelp));
        ImGui::SeparatorText(text(Text::PedSpawnSection));
        ImGui::InputText(text(Text::PedModelName), ped_model_name_, sizeof(ped_model_name_));
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            trainer_features::ped_spawn_pending() || ped_model_name_[0] == '\0');
        if (ImGui::Button(text(Text::PedSpawnButton)))
            trainer_features::spawn_ped(ped_model_name_);
        ImGui::EndDisabled();
        ImGui::Text(text(Text::PedSpawnCount),
            static_cast<unsigned>(trainer_features::spawned_ped_count()));
        ImGui::SameLine();
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            (!trainer_features::ped_spawn_pending() && trainer_features::spawned_ped_count() == 0));
        if (ImGui::Button(text(Text::PedSpawnCleanup)))
            trainer_features::delete_spawned_peds();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::PedSpawnHelp));
        ImGui::Spacing();
        ImGui::BeginDisabled(!game_features::stamina_available());
        if (ImGui::Button(text(Text::RestoreStamina))) game_features::restore_stamina();
        ImGui::SameLine();
        bool infinite_stamina = game_features::infinite_stamina_enabled();
        if (ImGui::Checkbox(text(Text::InfiniteStamina), &infinite_stamina))
            game_features::set_infinite_stamina(infinite_stamina);
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::InfiniteStaminaHelp));
        ImGui::BeginDisabled(!game_features::get_unstuck_available());
        if (ImGui::Button(text(Text::GetUnstuck))) game_features::get_unstuck();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::GetUnstuckHelp));
        if (ImGui::CollapsingHeader(text(Text::StaminaModifiers))) {
            ImGui::SliderFloat(text(Text::StaminaDepletion), &stamina_depletion_, 0.0f, 5.0f, "%.2fx");
            ImGui::SliderFloat(text(Text::StaminaRecharge), &stamina_recharge_, 0.0f, 5.0f, "%.2fx");
            ImGui::BeginDisabled(!game_features::stamina_modifiers_available());
            if (ImGui::Button(text(Text::ApplyStaminaModifiers))) {
                game_features::set_stamina_modifiers(stamina_depletion_, stamina_recharge_);
            }
            ImGui::SameLine();
            if (ImGui::Button(text(Text::RestoreStaminaModifiers))) game_features::reset_stamina_modifiers();
            ImGui::EndDisabled();
        }
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ClearWantedLevel))) game_features::clear_wanted_level();
        ImGui::EndDisabled();
        if (const auto wanted_level = game_features::player_wanted_level())
            ImGui::Text(text(Text::CurrentWantedLevel), *wanted_level);
        ImGui::BeginDisabled(!game_features::never_wanted_available() || game_features::never_wanted_pending());
        if (ImGui::Button(text(game_features::never_wanted_enabled() ?
                Text::DisableNeverWanted : Text::EnableNeverWanted)))
            game_features::toggle_never_wanted();
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::WantedLevel), &wanted_level_, 0, 6);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::SetWantedLevel))) {
            game_features::set_wanted_level(wanted_level_);
        }
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::MaxWantedLevel), &max_wanted_level_, 0, 6);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ApplyWantedLevel))) {
            game_features::set_max_wanted_level(max_wanted_level_);
        }
        ImGui::EndDisabled();
        ImGui::Spacing();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::InputScalar(text(Text::CashAmount), ImGuiDataType_S64, &cash_amount_);
        ImGui::BeginDisabled(!game_features::cash_available());
        if (ImGui::Button(text(Text::SetCash))) game_features::set_cash(cash_amount_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!player_progress::cash_transactions_available() ||
            player_progress::cash_busy() || cash_amount_ <= 0 || cash_amount_ > 10000000);
        if (ImGui::Button(text(Text::AddCash))) player_progress::add_cash(cash_amount_);
        ImGui::EndDisabled();
        const auto runtime_status = utf8(native_invoker::status());
        ImGui::TextWrapped(text(Text::NativeRuntime), runtime_status.c_str());
    }

    void draw_attributes_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::TextWrapped("%s", text(Text::ProgressHelp));
        ImGui::RadioButton(text(Text::CharacterLucia), &progress_character_, 0);
        ImGui::SameLine();
        ImGui::RadioButton(text(Text::CharacterJason), &progress_character_, 1);
        const Text labels[]{Text::AttributeHealth, Text::AttributeStamina, Text::AttributeMelee, Text::AttributeFocus};
        for (int i = 0; i < 4; ++i)
            ImGui::SliderInt(text(labels[i]), &attribute_ranks_[progress_character_][i], 0, 100);
        ImGui::BeginDisabled(!player_progress::attributes_available());
        if (ImGui::Button(text(Text::ApplyAttributes)))
            player_progress::set_attributes(progress_character_, attribute_ranks_[progress_character_]);
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::CriminalRecord), &criminal_record_[progress_character_], 0, 3);
        ImGui::BeginDisabled(!player_progress::criminal_record_available());
        if (ImGui::Button(text(Text::ApplyCriminalRecord)))
            player_progress::set_criminal_record(progress_character_, criminal_record_[progress_character_]);
        ImGui::EndDisabled();
        ImGui::Separator();
        ImGui::SliderInt(text(Text::RelationshipPoints), &relationship_points_, 0, 100);
        ImGui::BeginDisabled(!player_progress::relationship_available());
        if (ImGui::Button(text(Text::ApplyRelationship))) player_progress::set_relationship(relationship_points_);
        ImGui::EndDisabled();
    }

    void draw_vehicle_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        if (ImGui::Checkbox(text(Text::VehicleSpeedometerOverlay), &overlay_enabled_))
            save_preference(L"VehicleSpeedometerOverlay", overlay_enabled_ ? 1u : 0u);
        if (ImGui::BeginCombo(text(Text::VehicleSpeedUnit),
                text(speed_unit_ == 0 ? Text::Mph : Text::Kmh))) {
            if (ImGui::Selectable(text(Text::Mph), speed_unit_ == 0)) {
                speed_unit_ = 0;
                save_preference(L"VehicleSpeedUnit", 0);
            }
            if (ImGui::Selectable(text(Text::Kmh), speed_unit_ == 1)) {
                speed_unit_ = 1;
                save_preference(L"VehicleSpeedUnit", 1);
            }
            ImGui::EndCombo();
        }
        if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
            const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
            ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
        }
        if (const auto condition = trainer_features::current_vehicle_engine_condition())
            ImGui::Text(text(Text::VehicleEngineCondition), condition->current, condition->maximum,
                100.0f * condition->current / condition->maximum);
        ImGui::SeparatorText(text(Text::SpawnVehicleSection));
        if (ImGui::BeginCombo(text(Text::SpawnCategory), spawn_category_ < 0 ? text(Text::SpawnAllCategories) :
                text(vehicle_spawn::category_name(static_cast<std::size_t>(spawn_category_))))) {
            if (ImGui::Selectable(text(Text::SpawnAllCategories), spawn_category_ < 0)) spawn_category_ = -1;
            for (std::size_t i = 0; i < vehicle_spawn::category_count(); ++i)
                if (ImGui::Selectable(text(vehicle_spawn::category_name(i)), spawn_category_ == static_cast<int>(i)))
                    spawn_category_ = static_cast<int>(i);
            ImGui::EndCombo();
        }
        ImGui::InputText(text(Text::SpawnSearch), spawn_search_, sizeof(spawn_search_));
        const auto matches = [this](std::size_t index) {
            return (spawn_category_ < 0 || vehicle_spawn::preset_category(index) == static_cast<std::size_t>(spawn_category_)) &&
                vehicle_spawn::preset_matches(index, spawn_search_);
        };
        const auto model_count = vehicle_spawn::preset_count();
        unsigned matching_models{};
        for (std::size_t i = 1; i < model_count; ++i)
            if (matches(i)) ++matching_models;
        ImGui::TextDisabled(text(Text::SpawnModelCount), matching_models,
            static_cast<unsigned>(model_count - 1));
        ImGui::BeginDisabled(!vehicle_spawn::runtime_catalog_available() ||
            vehicle_spawn::runtime_catalog_refresh_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::RefreshRuntimeVehicleCatalog))) vehicle_spawn::refresh_runtime_catalog();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (vehicle_spawn::runtime_catalog_refresh_pending()) {
            ImGui::TextDisabled("%s", text(Text::RuntimeVehicleCatalogPending));
        } else {
            ImGui::TextDisabled(text(Text::RuntimeVehicleCatalogCount),
                static_cast<unsigned>(vehicle_spawn::runtime_catalog_count()));
        }
        if (ImGui::BeginCombo(text(Text::SpawnModel), vehicle_spawn::preset_name(spawn_preset_, language_),
                ImGuiComboFlags_HeightLarge)) {
            if (ImGui::Selectable(text(Text::SpawnCurrentModel), spawn_preset_ == 0)) spawn_preset_ = 0;
            ImGui::Separator();
            for (std::size_t i = 1; i < model_count; ++i) {
                if (!matches(i)) continue;
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(vehicle_spawn::preset_name(i, language_), spawn_preset_ == i)) spawn_preset_ = i;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", vehicle_spawn::preset_internal_name(i));
                if (spawn_preset_ == i) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            if (!matching_models) ImGui::TextDisabled("%s", text(Text::SpawnNoMatches));
            ImGui::EndCombo();
        }
        ImGui::TextWrapped(text(Text::SpawnSelected), vehicle_spawn::preset_name(spawn_preset_, language_));
        ImGui::BeginDisabled(!vehicle_spawn::available() || vehicle_spawn::busy() || vehicle_spawn::unlock_pending());
        ImGui::BeginDisabled(!vehicle_spawn::seat_available());
        ImGui::Checkbox(text(Text::EnterSpawnedVehicle), &spawn_enter_vehicle_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available());
        ImGui::Checkbox(text(Text::SpawnUnlocked), &spawn_unlocked_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::SpawnDistance), &spawn_distance_, 5.0f, 30.0f, "%.0f");
        if (ImGui::Button(text(Text::SpawnVehicle)))
            vehicle_spawn::spawn(spawn_preset_, spawn_distance_, spawn_enter_vehicle_, spawn_unlocked_);
        ImGui::EndDisabled();
        if (vehicle_spawn::busy() && ImGui::Button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
        ImGui::TextWrapped("%s", text(Text::SpawnHelp));
        ImGui::TextWrapped("%s", text(Text::SpawnSpecialHelp));
        ImGui::Separator();
        ImGui::BeginDisabled(!game_features::vehicle_repair_available());
        if (ImGui::Button(text(Text::RepairVehicle))) game_features::repair_current_vehicle();
        ImGui::EndDisabled();
        bool auto_repair = trainer_features::enabled(trainer_features::Toggle::AutoRepair);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::AutoRepair));
        if (ImGui::Checkbox(text(Text::AutoRepair), &auto_repair))
            trainer_features::set_enabled(trainer_features::Toggle::AutoRepair, auto_repair);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!trainer_features::tracker_available() || trainer_features::tracker_pending());
        if (ImGui::Button(text(Text::RemoveTracker))) trainer_features::remove_vehicle_tracker();
        ImGui::EndDisabled();
        if (trainer_features::tracker_pending()) ImGui::TextDisabled("%s", text(Text::TrackerPending));
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available() || vehicle_spawn::unlock_pending() ||
            vehicle_spawn::busy());
        if (ImGui::Button(text(Text::UnlockCurrentVehicle))) vehicle_spawn::unlock_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::warp_nearest_available() ||
            vehicle_spawn::warp_nearest_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::WarpNearestVehicle))) vehicle_spawn::warp_into_nearest_vehicle();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::WarpNearestVehicleHelp));
        ImGui::BeginDisabled(!game_features::vehicle_boost_available());
        if (ImGui::Button(text(Text::VehicleBoost))) game_features::boost_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_controls_available());
        if (ImGui::Button(text(Text::EngineOn))) game_features::set_vehicle_engine(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::EngineOff))) game_features::set_vehicle_engine(false);
        if (ImGui::Button(text(Text::CleanVehicle))) game_features::clean_current_vehicle();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::UprightVehicle))) game_features::upright_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_handbrake_available());
        if (ImGui::Button(text(Text::HandbrakeOn))) game_features::set_vehicle_handbrake(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HandbrakeOff))) game_features::set_vehicle_handbrake(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_burnout_available());
        if (ImGui::Button(text(Text::BurnoutOn))) game_features::set_vehicle_burnout(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::BurnoutOff))) game_features::set_vehicle_burnout(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_alarm_available());
        if (ImGui::Button(text(Text::AlarmOn))) game_features::set_vehicle_alarm(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::AlarmOff))) game_features::set_vehicle_alarm(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_seatbelt_available());
        if (ImGui::Button(text(Text::SeatbeltOn))) game_features::set_vehicle_seatbelt(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::SeatbeltOff))) game_features::set_vehicle_seatbelt(false);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::VehicleLightingDoorsSection));
        if (ImGui::BeginCombo(text(Text::VehicleLights), text(vehicle_light_mode_keys_[vehicle_light_mode_]))) {
            for (int mode = 0; mode < static_cast<int>(std::size(vehicle_light_mode_keys_)); ++mode) {
                if (ImGui::Selectable(text(vehicle_light_mode_keys_[mode]), vehicle_light_mode_ == mode))
                    vehicle_light_mode_ = mode;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::vehicle_lights_available());
        if (ImGui::Button(text(Text::ApplyVehicleLights)))
            game_features::set_vehicle_lights(vehicle_light_mode_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_doors_available());
        if (ImGui::Button(text(Text::OpenVehicleDoors))) game_features::open_vehicle_doors();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::CloseVehicleDoors))) game_features::close_vehicle_doors();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_hazards_available());
        if (ImGui::Button(text(Text::HazardsOn))) game_features::set_vehicle_hazards(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HazardsOff))) game_features::set_vehicle_hazards(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_interior_light_available());
        if (ImGui::Button(text(Text::InteriorLightOn))) game_features::set_vehicle_interior_light(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::InteriorLightOff))) game_features::set_vehicle_interior_light(false);
        ImGui::EndDisabled();
        bool vehicle_no_gravity = game_features::vehicle_no_gravity_enabled();
        ImGui::BeginDisabled(!game_features::vehicle_no_gravity_available() ||
            game_features::vehicle_no_gravity_pending());
        if (ImGui::Checkbox(text(Text::VehicleNoGravity), &vehicle_no_gravity))
            game_features::set_vehicle_no_gravity_enabled(vehicle_no_gravity);
        ImGui::EndDisabled();
        ImGui::SeparatorText(text(Text::VehicleExtrasSection));
        ImGui::SliderInt(text(Text::VehicleExtraId), &vehicle_extra_id_, 0, 14);
        ImGui::BeginDisabled(!game_features::vehicle_extra_available());
        if (ImGui::Button(text(Text::ToggleVehicleExtra)))
            game_features::toggle_vehicle_extra(vehicle_extra_id_);
        ImGui::EndDisabled();
        bool protected_tyres = trainer_features::enabled(trainer_features::Toggle::BulletproofTyres);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::BulletproofTyres));
        if (ImGui::Checkbox(text(Text::BulletproofTyres), &protected_tyres))
            trainer_features::set_enabled(trainer_features::Toggle::BulletproofTyres, protected_tyres);
        ImGui::EndDisabled();
        bool invincible_vehicle = trainer_features::enabled(trainer_features::Toggle::VehicleInvincible);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::VehicleInvincible));
        if (ImGui::Checkbox(text(Text::VehicleInvincibility), &invincible_vehicle))
            trainer_features::set_enabled(trainer_features::Toggle::VehicleInvincible, invincible_vehicle);
        ImGui::EndDisabled();
        bool nitro = trainer_features::enabled(trainer_features::Toggle::Nitro);
        ImGui::BeginDisabled(!trainer_features::available(trainer_features::Toggle::Nitro));
        if (ImGui::Checkbox(text(Text::Nitro), &nitro))
            trainer_features::set_enabled(trainer_features::Toggle::Nitro, nitro);
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::NitroHelp));
    }

    void draw_weapons_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        draw_weapon_acquisition();
        ImGui::Separator();
        ImGui::BeginDisabled(!game_features::ammo_refill_available());
        if (ImGui::Button(text(Text::RefillCurrentWeapon))) game_features::refill_current_weapon();
        ImGui::EndDisabled();
        bool infinite_ammo = game_features::infinite_ammo_enabled();
        ImGui::BeginDisabled(!game_features::infinite_ammo_available());
        if (ImGui::Checkbox(text(Text::InfiniteAmmoClip), &infinite_ammo)) game_features::set_infinite_ammo(infinite_ammo);
        ImGui::EndDisabled();
    }

    void draw_session_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.55f, 0.82f, 1.0f, 1.0f), "GTAVI MASTER  |  VISE ABI 1.1 Port");
        ImGui::TextDisabled("Upstream: oakboat/gta6master (MIT License)");
        ImGui::Separator();
        ImGui::TextUnformatted(text(Text::QqGroup));
        ImGui::Text("Process PID:  %lu", GetCurrentProcessId());
        const auto base = native_invoker::game_image_base();
        if (base != 0) {
            ImGui::Text("Image Base:   0x%016llX", static_cast<unsigned long long>(base));
        }
        const auto path = gta6master_log::file_path();
        if (!path.empty()) {
            ImGui::Spacing();
            ImGui::TextUnformatted(text(Text::LogFile));
            const auto log_path = utf8(path);
            ImGui::TextWrapped("%s", log_path.c_str());
        }
    }

    void draw_logs_tab() {
        const auto lines = gta6master_log::recent();
        ImGui::BeginChild("Log output", ImVec2(0, 0), ImGuiChildFlags_Borders);
        for (const auto& line : lines) {
            ImGui::TextWrapped("%s", line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

    void draw_scripts_tab() {
        lua_scripts::draw_manager_tab(language_);
    }

    void draw_settings_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto option_index = [](UINT key) {
            const auto found = std::find(std::begin(menu_hotkey_options), std::end(menu_hotkey_options), key);
            return found == std::end(menu_hotkey_options) ? 0 :
                static_cast<int>(found - std::begin(menu_hotkey_options));
        };
        int primary_index = option_index(menu_hotkey_primary_);
        int secondary_index = option_index(menu_hotkey_secondary_);
        int waypoint_index = option_index(waypoint_hotkey_);
        bool hotkey_conflict = false;
        if (ImGui::Combo(text(Text::MenuHotkeyPrimary), &primary_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[primary_index];
            if (selected != menu_hotkey_secondary_ && selected != waypoint_hotkey_) {
                menu_hotkey_primary_ = selected;
                save_preference(L"MenuHotkeyPrimary", selected);
            } else hotkey_conflict = true;
        }
        if (ImGui::Combo(text(Text::MenuHotkeySecondary), &secondary_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[secondary_index];
            if (selected != menu_hotkey_primary_ && selected != waypoint_hotkey_) {
                menu_hotkey_secondary_ = selected;
                save_preference(L"MenuHotkeySecondary", selected);
            } else hotkey_conflict = true;
        }
        if (ImGui::Combo(text(Text::WaypointHotkey), &waypoint_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[waypoint_index];
            if (selected != menu_hotkey_primary_ && selected != menu_hotkey_secondary_) {
                waypoint_hotkey_ = selected;
                save_preference(L"WaypointHotkey", selected);
            } else hotkey_conflict = true;
        }
        if (hotkey_conflict) ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f),
            "%s", text(Text::HotkeyConflict));
        ImGui::TextWrapped("%s", text(Text::HotkeyHelp));

        if (chinese_font_available_) {
            ImGui::Separator();
            const char* lang_items[]{"System", "English", "简体中文"};
            const auto pref = i18n::load_preference();
            int lang_index = pref == i18n::Preference::English ? 1
                : (pref == i18n::Preference::SimplifiedChinese ? 2 : 0);
            if (ImGui::Combo("Language", &lang_index, lang_items, 3)) {
                const auto next_pref = lang_index == 1 ? i18n::Preference::English
                    : (lang_index == 2 ? i18n::Preference::SimplifiedChinese : i18n::Preference::System);
                (void)i18n::save_preference(next_pref);
                refresh_language();
            }
        }
    }

    HRESULT draw() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (overlay_active_) {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            constexpr auto overlay_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
            ImGui::Begin("gta6master-speedometer", nullptr, overlay_flags);
            auto* dl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetWindowPos();
            const ImVec2 sz = ImGui::GetWindowSize();
            dl->AddRectFilledMultiColor(
                p, ImVec2(p.x + sz.x, p.y + std::max(2.0f, 2.5f * dpi_scale_)),
                IM_COL32(64, 204, 255, 255),
                IM_COL32(196, 108, 255, 255),
                IM_COL32(196, 108, 255, 255),
                IM_COL32(64, 204, 255, 255));
            ImGui::Dummy(ImVec2(0.0f, 3.0f * dpi_scale_));
            if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
                const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
                ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
            } else {
                ImGui::TextDisabled("%s", text(Text::SpeedometerNoVehicle));
            }
            if (const auto condition = trainer_features::current_vehicle_engine_condition()) {
                const auto percent = std::min(100, static_cast<int>(
                    condition->current * 100.0f / condition->maximum + 0.5f));
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.45f, 0.86f, 1.00f, 1.0f),
                    text(Text::VehicleEnginePercent), percent);
            }
            ImGui::End();
            ImGui::Render();
            constexpr float overlay_background[] = {0.055f, 0.067f, 0.094f, 1.0f};
            device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
            device_context_->ClearRenderTargetView(target_.Get(), overlay_background);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            return swap_chain_->Present(0, 0);
        }

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse;
        ImGui::Begin("gta6master", nullptr, flags);

        draw_vice_header(active_section_name_, text(Text::MenuHotkeys));

        const float body_height = std::max(
            64.0f,
            ImGui::GetIO().DisplaySize.y -
                (kHeaderBannerHeight + kSubheaderBarHeight + kFooterBarHeight) * dpi_scale_);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * dpi_scale_, 10.0f * dpi_scale_));
        ImGui::BeginChild("##gta6master_body", ImVec2(0.0f, body_height), ImGuiChildFlags_None,
            ImGuiWindowFlags_AlwaysUseWindowPadding);
        if (ImGui::BeginTabBar("Sections", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem(text(Text::PlayerTab))) {
                active_section_name_ = "INTERACTION MENU  /  PLAYER";
                draw_player_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::AttributesTab))) {
                active_section_name_ = "INTERACTION MENU  /  ATTRIBUTES";
                draw_attributes_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::VehicleTab))) {
                active_section_name_ = "INTERACTION MENU  /  VEHICLES";
                draw_vehicle_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::WeaponsTab))) {
                active_section_name_ = "INTERACTION MENU  /  WEAPONS";
                draw_weapons_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::MapTab))) {
                active_section_name_ = "INTERACTION MENU  /  MAP & TELEPORT";
                draw_map();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::WorldTab))) {
                active_section_name_ = "INTERACTION MENU  /  WORLD";
                draw_world();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::SessionTab))) {
                active_section_name_ = "INTERACTION MENU  /  SESSION";
                draw_session_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::LogsTab))) {
                active_section_name_ = "INTERACTION MENU  /  LOGS";
                draw_logs_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::ScriptsTab))) {
                active_section_name_ = "INTERACTION MENU  /  SCRIPTS";
                draw_scripts_tab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(text(Text::SettingsTab))) {
                active_section_name_ = "INTERACTION MENU  /  SETTINGS";
                draw_settings_tab();
                ImGui::EndTabItem();
            }
            lua_scripts::draw_registered_tabs();
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();

        draw_vice_footer(text(game_features::status()));

        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::Render();

        constexpr float background[] = {0.055f, 0.067f, 0.094f, 1.0f};
        device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
        device_context_->ClearRenderTargetView(target_.Get(), background);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        return swap_chain_->Present(0, 0);
    }

    HINSTANCE instance_;
    HWND window_{};
    const char* active_section_name_{"INTERACTION MENU  /  PLAYER"};
    bool overlay_enabled_{};
    bool overlay_active_{};
    int wanted_level_{};
    int max_wanted_level_{5};
    std::int64_t cash_amount_{999999};
    ULONGLONG next_health_refresh_{};
    ULONGLONG next_world_refresh_{};
    ULONGLONG next_location_load_{};
    std::vector<saved_locations::Location> locations_;
    std::string selected_location_;
    char location_name_[128]{};
    bool location_file_error_{};
    int clock_hour_{12};
    int clock_minute_{};
    float clock_speed_{1.0f};
    float time_scale_{1.0f};
    float stamina_depletion_{1.0f};
    float noclip_speed_{10.0f};
    int progress_character_{};
    int attribute_ranks_[2][4]{{100, 100, 100, 100}, {100, 100, 100, 100}};
    int criminal_record_[2]{};
    int relationship_points_{50};
    std::size_t spawn_preset_{};
    int spawn_category_{-1};
    char spawn_search_[128]{};
    char ped_model_name_[64]{};
    float spawn_distance_{10.0f};
    bool spawn_enter_vehicle_{};
    bool spawn_unlocked_{};
    int speed_unit_{1};
    UINT menu_hotkey_primary_{VK_INSERT};
    UINT menu_hotkey_secondary_{VK_F5};
    UINT waypoint_hotkey_{VK_F6};
    const WeaponPreset* selected_weapon_{};
    int weapon_category_{-1};
    int weapon_ammo_amount_{30};
    ImGuiTextFilter weapon_filter_;
    float stamina_recharge_{1.0f};
    float move_rate_{1.5f};
    int vehicle_extra_id_{};
    int vehicle_light_mode_{};
    static constexpr Text vehicle_light_mode_keys_[]{Text::VehicleLightsNormal, Text::VehicleLightsOff,
        Text::VehicleLightsOn, Text::VehicleLightsOnThree};
    std::uint32_t selected_weather_{};
    bool class_registered_{};
    bool win32_ready_{};
    bool dx11_ready_{};
    bool chinese_font_available_{};
    i18n::Language language_{i18n::Language::English};
    int width_{};
    int height_{};
    int buffer_width_{};
    int buffer_height_{};
    float dpi_scale_{};
    ImGuiContext* context_{};
    ComPtr<IDXGISwapChain> swap_chain_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> device_context_;
    ComPtr<ID3D11RenderTargetView> target_;
};

std::mutex g_app_mutex;
std::thread g_ui_thread;
HANDLE g_stop_event = nullptr;

void ui_thread_main(HINSTANCE instance, HANDLE stop_event) {
    gta6master_log::write("gta6master UI thread waiting for game window.");
    HWND game = nullptr;
    while (!game) {
        game = find_current_process_game_window();
        if (game) break;
        if (WaitForSingleObject(stop_event, 250) == WAIT_OBJECT_0) {
            gta6master_log::write("gta6master UI thread stopped before game window appeared.");
            return;
        }
    }

    Menu menu(instance);
    if (!menu.initialize(game)) {
        gta6master_log::write("gta6master UI renderer initialization failed.");
        return;
    }
    gta6master_log::write("gta6master Vice Dusk menu initialized.");
    lua_scripts::initialize();
    menu.run(game, stop_event);
    lua_scripts::shutdown();
    gta6master_log::write("gta6master UI thread exited cleanly.");
}

} // namespace

namespace gta6master_app {

bool start(HINSTANCE instance) {
    std::lock_guard lock(g_app_mutex);
    if (g_ui_thread.joinable()) return true;

    g_stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_stop_event) return false;

    try {
        g_ui_thread = std::thread(ui_thread_main, instance, g_stop_event);
    } catch (...) {
        CloseHandle(g_stop_event);
        g_stop_event = nullptr;
        return false;
    }
    return true;
}

void stop() {
    std::thread worker;
    HANDLE stop_event = nullptr;
    {
        std::lock_guard lock(g_app_mutex);
        stop_event = g_stop_event;
        if (stop_event) SetEvent(stop_event);
        worker = std::move(g_ui_thread);
        g_stop_event = nullptr;
    }
    if (worker.joinable()) worker.join();
    if (stop_event) CloseHandle(stop_event);
}

} // namespace gta6master_app
