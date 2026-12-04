#include "overlay_d3d11.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>

namespace vise_menu {

namespace {

constexpr wchar_t kOverlayClassName[] = L"ViseMenuTransparentOverlayClass";
constexpr std::chrono::milliseconds kInitialRepeatDelay{350};
constexpr std::chrono::milliseconds kHeldRepeatInterval{75};

using Clock = std::chrono::steady_clock;

struct KeyState {
    bool was_down = false;
    Clock::time_point next_repeat{};

    void reset() noexcept {
        was_down = false;
    }

    bool poll(bool is_down, Clock::time_point now, bool allow_repeat) noexcept {
        if (!is_down) {
            was_down = false;
            return false;
        }
        if (!was_down) {
            was_down = true;
            next_repeat = now + kInitialRepeatDelay;
            return true;
        }
        if (allow_repeat && now >= next_repeat) {
            next_repeat = now + kHeldRepeatInterval;
            return true;
        }
        return false;
    }
};

struct InputPoller {
    KeyState toggle{};
    KeyState waypoint{};
    KeyState up{};
    KeyState down{};
    KeyState left{};
    KeyState right{};
    KeyState select{};
    KeyState back{};

    void reset_all() noexcept {
        toggle.reset();
        waypoint.reset();
        up.reset();
        down.reset();
        left.reset();
        right.reset();
        select.reset();
        back.reset();
    }

    static bool vk_down(int vk) noexcept {
        if (vk <= 0 || vk > 255) {
            return false;
        }
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    void tick(MenuUi* ui, const std::function<void()>& on_quick_waypoint) {
        if (!ui) {
            return;
        }

        const HWND fg = GetForegroundWindow();
        if (!fg) {
            reset_all();
            return;
        }

        DWORD fg_pid = 0;
        GetWindowThreadProcessId(fg, &fg_pid);
        if (fg_pid != GetCurrentProcessId()) {
            reset_all();
            return;
        }

        const auto now = Clock::now();
        const int toggle_vk = ui->settings().toggle_vk > 0 ? ui->settings().toggle_vk : VK_F4;
        const bool toggle_pressed = vk_down(toggle_vk) || vk_down(VK_INSERT);
        if (toggle.poll(toggle_pressed, now, false)) {
            ui->toggle_open();
        }

        if (waypoint.poll(vk_down(VK_F6), now, false)) {
            if (on_quick_waypoint) {
                on_quick_waypoint();
            }
        }

        if (!ui->is_open()) {
            up.reset();
            down.reset();
            left.reset();
            right.reset();
            select.reset();
            back.reset();
            return;
        }

        if (up.poll(vk_down(VK_UP) || vk_down(VK_NUMPAD8), now, true)) {
            ui->nav_up();
        }
        if (down.poll(vk_down(VK_DOWN) || vk_down(VK_NUMPAD2), now, true)) {
            ui->nav_down();
        }
        if (left.poll(vk_down(VK_LEFT) || vk_down(VK_NUMPAD4), now, true)) {
            ui->nav_left();
        }
        if (right.poll(vk_down(VK_RIGHT) || vk_down(VK_NUMPAD6), now, true)) {
            ui->nav_right();
        }
        if (select.poll(vk_down(VK_RETURN) || vk_down(VK_NUMPAD5), now, false)) {
            ui->nav_select();
        }
        if (back.poll(vk_down(VK_BACK) || vk_down(VK_NUMPAD0), now, false)) {
            ui->nav_back();
        }
    }
};

struct EnumGameWindowCtx {
    DWORD pid = 0;
    HWND overlay_hwnd = nullptr;
    HWND best_unowned = nullptr;
    std::int64_t best_unowned_area = 0;
    HWND best_any = nullptr;
    std::int64_t best_any_area = 0;
};

BOOL CALLBACK enum_game_windows_proc(HWND hwnd, LPARAM lparam) {
    auto* ctx = reinterpret_cast<EnumGameWindowCtx*>(lparam);
    if (!ctx || hwnd == ctx->overlay_hwnd) {
        return TRUE;
    }
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) {
        return TRUE;
    }

    const LONG_PTR ex_style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex_style & WS_EX_TOOLWINDOW) != 0) {
        return TRUE;
    }

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) {
        return TRUE;
    }
    const std::int64_t w = static_cast<std::int64_t>(rc.right - rc.left);
    const std::int64_t h = static_cast<std::int64_t>(rc.bottom - rc.top);
    if (w < 64 || h < 64) {
        return TRUE;
    }
    const std::int64_t area = w * h;

    if (area > ctx->best_any_area) {
        ctx->best_any = hwnd;
        ctx->best_any_area = area;
    }
    if (GetWindow(hwnd, GW_OWNER) == nullptr && area > ctx->best_unowned_area) {
        ctx->best_unowned = hwnd;
        ctx->best_unowned_area = area;
    }
    return TRUE;
}

HWND find_game_window(HWND overlay_hwnd) noexcept {
    EnumGameWindowCtx ctx{};
    ctx.pid = GetCurrentProcessId();
    ctx.overlay_hwnd = overlay_hwnd;
    EnumWindows(enum_game_windows_proc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best_unowned ? ctx.best_unowned : ctx.best_any;
}

bool get_client_screen_rect(HWND hwnd, RECT& out_rect) noexcept {
    RECT client{};
    if (!GetClientRect(hwnd, &client)) {
        return false;
    }
    POINT tl{client.left, client.top};
    POINT br{client.right, client.bottom};
    if (!ClientToScreen(hwnd, &tl) || !ClientToScreen(hwnd, &br)) {
        return false;
    }
    out_rect.left = tl.x;
    out_rect.top = tl.y;
    out_rect.right = br.x;
    out_rect.bottom = br.y;
    return (out_rect.right > out_rect.left) && (out_rect.bottom > out_rect.top);
}

bool file_exists_ansi(const char* path) noexcept {
    if (!path || path[0] == '\0') {
        return false;
    }
    const DWORD attrs = GetFileAttributesA(path);
    return (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

ImFont* load_first_font(ImGuiIO& io, const char* const* candidates, std::size_t count, float size_px) {
    ImFontConfig cfg{};
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    for (std::size_t i = 0; i < count; ++i) {
        if (file_exists_ansi(candidates[i])) {
            if (ImFont* f = io.Fonts->AddFontFromFileTTF(candidates[i], size_px, &cfg)) {
                return f;
            }
        }
    }
    return nullptr;
}

LRESULT CALLBACK overlay_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

struct D3D11State {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swap_chain = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    UINT width = 0;
    UINT height = 0;

    bool create(HWND hwnd, UINT init_w, UINT init_h) {
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 2;
        sd.BufferDesc.Width = init_w;
        sd.BufferDesc.Height = init_h;
        sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.BufferDesc.RefreshRate.Numerator = 60;
        sd.BufferDesc.RefreshRate.Denominator = 1;
        sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.SampleDesc.Quality = 0;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        const D3D_FEATURE_LEVEL feature_levels[] = {
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_0,
        };
        D3D_FEATURE_LEVEL created_level{};

        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            0,
            feature_levels,
            static_cast<UINT>(sizeof(feature_levels) / sizeof(feature_levels[0])),
            D3D11_SDK_VERSION,
            &sd,
            &swap_chain,
            &device,
            &created_level,
            &context);

        if (FAILED(hr)) {
            hr = D3D11CreateDeviceAndSwapChain(
                nullptr,
                D3D_DRIVER_TYPE_WARP,
                nullptr,
                0,
                feature_levels,
                static_cast<UINT>(sizeof(feature_levels) / sizeof(feature_levels[0])),
                D3D11_SDK_VERSION,
                &sd,
                &swap_chain,
                &device,
                &created_level,
                &context);
        }

        if (FAILED(hr) || !device || !context || !swap_chain) {
            release();
            return false;
        }

        width = init_w;
        height = init_h;
        return create_rtv();
    }

    bool create_rtv() {
        release_rtv();
        if (!swap_chain || !device) {
            return false;
        }
        ID3D11Texture2D* back_buffer = nullptr;
        const HRESULT hr = swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer));
        if (FAILED(hr) || !back_buffer) {
            return false;
        }
        const HRESULT rtv_hr = device->CreateRenderTargetView(back_buffer, nullptr, &rtv);
        back_buffer->Release();
        return SUCCEEDED(rtv_hr) && rtv != nullptr;
    }

    void release_rtv() noexcept {
        if (rtv) {
            rtv->Release();
            rtv = nullptr;
        }
    }

    bool resize(UINT new_w, UINT new_h) {
        if (!swap_chain || new_w == 0 || new_h == 0) {
            return false;
        }
        if (new_w == width && new_h == height && rtv != nullptr) {
            return true;
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
        release_rtv();
        const HRESULT hr = swap_chain->ResizeBuffers(0, new_w, new_h, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
        if (FAILED(hr)) {
            return false;
        }
        width = new_w;
        height = new_h;
        return create_rtv();
    }

    void release() noexcept {
        release_rtv();
        if (swap_chain) {
            swap_chain->Release();
            swap_chain = nullptr;
        }
        if (context) {
            context->Release();
            context = nullptr;
        }
        if (device) {
            device->Release();
            device = nullptr;
        }
        width = 0;
        height = 0;
    }
};

} // namespace

OverlayD3D11::OverlayD3D11() = default;

OverlayD3D11::~OverlayD3D11() {
    stop();
}

bool OverlayD3D11::start(MenuUi* ui,
                         std::function<HudState()> hud_provider,
                         std::function<void()> on_quick_waypoint) {
    if (!ui) {
        return false;
    }

    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return false;
    }

    ui_ = ui;
    hud_provider_ = std::move(hud_provider);
    on_quick_waypoint_ = std::move(on_quick_waypoint);
    stop_requested_.store(false, std::memory_order_release);
    overlay_hwnd_.store(0, std::memory_order_release);

    worker_ = std::thread([this]() {
        thread_main();
    });
    return true;
}

void OverlayD3D11::stop() {
    stop_requested_.store(true, std::memory_order_release);

    const HWND hwnd = reinterpret_cast<HWND>(overlay_hwnd_.load(std::memory_order_acquire));
    if (hwnd && IsWindow(hwnd)) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    overlay_hwnd_.store(0, std::memory_order_release);
    running_.store(false, std::memory_order_release);
}

void OverlayD3D11::thread_main() {
    HINSTANCE hinst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = overlay_wnd_proc;
    wc.hInstance = hinst;
    wc.lpszClassName = kOverlayClassName;

    const bool registered_class = (RegisterClassExW(&wc) != 0);
    if (!registered_class && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        running_.store(false, std::memory_order_release);
        return;
    }

    const DWORD ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                           WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    HWND hwnd = CreateWindowExW(
        ex_style,
        kOverlayClassName,
        L"VISE Menu Overlay",
        WS_POPUP,
        0, 0, 1280, 720,
        nullptr,
        nullptr,
        hinst,
        nullptr);

    if (!hwnd) {
        if (registered_class) {
            UnregisterClassW(kOverlayClassName, hinst);
        }
        running_.store(false, std::memory_order_release);
        return;
    }

    overlay_hwnd_.store(reinterpret_cast<std::uintptr_t>(hwnd), std::memory_order_release);

    // Enable per-pixel alpha composition via DWM.
    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
    const MARGINS margins{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    D3D11State d3d{};
    if (!d3d.create(hwnd, 1280, 720)) {
        overlay_hwnd_.store(0, std::memory_order_release);
        DestroyWindow(hwnd);
        if (registered_class) {
            UnregisterClassW(kOverlayClassName, hinst);
        }
        running_.store(false, std::memory_order_release);
        return;
    }

    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    // Load crisp Windows system fonts (never CJK fallback fonts).
    static constexpr const char* kBodyFonts[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    };
    static constexpr const char* kBoldFonts[] = {
        "C:\\Windows\\Fonts\\segoeuib.ttf",
        "C:\\Windows\\Fonts\\arialbd.ttf",
    };
    static constexpr const char* kTitleFonts[] = {
        "C:\\Windows\\Fonts\\georgiaz.ttf",
        "C:\\Windows\\Fonts\\georgiab.ttf",
        "C:\\Windows\\Fonts\\timesbi.ttf",
    };

    ImFont* body_font = load_first_font(io, kBodyFonts, 2, 17.0f);
    ImFont* bold_font = load_first_font(io, kBoldFonts, 2, 17.0f);
    ImFont* title_font = load_first_font(io, kTitleFonts, 3, 30.0f);
    if (!body_font) {
        body_font = io.Fonts->AddFontDefault();
    }
    if (!bold_font) {
        bold_font = body_font;
    }
    if (!title_font) {
        title_font = bold_font;
    }

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(d3d.device, d3d.context);

    InputPoller input{};
    HWND target_hwnd = nullptr;
    RECT last_rect{0, 0, 0, 0};
    bool overlay_visible = false;
    auto last_frame_time = Clock::now();
    auto last_window_scan = Clock::time_point{};

    bool quit = false;
    while (!quit && !stop_requested_.load(std::memory_order_acquire)) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit = true;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit || stop_requested_.load(std::memory_order_acquire)) {
            break;
        }

        const auto now = Clock::now();
        const float dt_sec = std::chrono::duration<float>(now - last_frame_time).count();
        last_frame_time = now;

        // Track the game process's primary visible non-overlay window.
        if (!target_hwnd || !IsWindow(target_hwnd) || !IsWindowVisible(target_hwnd) ||
            (now - last_window_scan) > std::chrono::milliseconds(500)) {
            target_hwnd = find_game_window(hwnd);
            last_window_scan = now;
        }

        RECT target_rect{};
        const bool target_ready = target_hwnd && IsWindow(target_hwnd) &&
                                  IsWindowVisible(target_hwnd) && !IsIconic(target_hwnd) &&
                                  get_client_screen_rect(target_hwnd, target_rect);

        if (!target_ready) {
            if (overlay_visible) {
                ShowWindow(hwnd, SW_HIDE);
                overlay_visible = false;
            }
            input.reset_all();
            Sleep(16);
            continue;
        }

        const int target_x = target_rect.left;
        const int target_y = target_rect.top;
        const UINT target_w = static_cast<UINT>(target_rect.right - target_rect.left);
        const UINT target_h = static_cast<UINT>(target_rect.bottom - target_rect.top);

        const bool rect_changed = (target_rect.left != last_rect.left) ||
                                  (target_rect.top != last_rect.top) ||
                                  (target_rect.right != last_rect.right) ||
                                  (target_rect.bottom != last_rect.bottom);

        if (rect_changed || !overlay_visible) {
            SetWindowPos(
                hwnd,
                HWND_TOPMOST,
                target_x,
                target_y,
                static_cast<int>(target_w),
                static_cast<int>(target_h),
                SWP_NOACTIVATE | SWP_SHOWWINDOW);
            if (!overlay_visible) {
                ShowWindow(hwnd, SW_SHOWNOACTIVATE);
                overlay_visible = true;
            }
            last_rect = target_rect;
        }

        if (target_w != d3d.width || target_h != d3d.height) {
            if (!d3d.resize(target_w, target_h)) {
                Sleep(16);
                continue;
            }
        }

        input.tick(ui_, on_quick_waypoint_);

        const HudState hud = hud_provider_ ? hud_provider_() : HudState{};

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        ui_->render(
            dl,
            static_cast<float>(d3d.width),
            static_cast<float>(d3d.height),
            title_font,
            body_font,
            bold_font,
            hud,
            dt_sec);

        ImGui::Render();

        const float clear_col[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        d3d.context->OMSetRenderTargets(1, &d3d.rtv, nullptr);
        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = static_cast<float>(d3d.width);
        vp.Height = static_cast<float>(d3d.height);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        d3d.context->RSSetViewports(1, &vp);
        d3d.context->ClearRenderTargetView(d3d.rtv, clear_col);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        d3d.swap_chain->Present(1, 0);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(ctx);
    d3d.release();

    overlay_hwnd_.store(0, std::memory_order_release);
    if (IsWindow(hwnd)) {
        DestroyWindow(hwnd);
    }
    if (registered_class) {
        UnregisterClassW(kOverlayClassName, hinst);
    }
    running_.store(false, std::memory_order_release);
}

} // namespace vise_menu
