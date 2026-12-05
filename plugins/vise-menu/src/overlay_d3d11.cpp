#include "overlay_d3d11.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dxgi1_2.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <string>

namespace vise_menu {

namespace {

constexpr wchar_t kOverlayClassName[] = L"ViseMenuTransparentOverlayClass";
constexpr std::chrono::milliseconds kInitialRepeatDelay{350};
constexpr std::chrono::milliseconds kHeldRepeatInterval{75};
constexpr std::int64_t kMinGameWindowWidth = 160;
constexpr std::int64_t kMinGameWindowHeight = 120;

std::mutex g_overlay_lifecycle_mutex;

using Clock = std::chrono::steady_clock;

bool is_process_foreground() noexcept {
    const HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) {
        return false;
    }
    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg, &fg_pid);
    return fg_pid != 0u && fg_pid == GetCurrentProcessId();
}

bool is_device_lost_hr(HRESULT hr) noexcept {
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET;
}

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

        if (!is_process_foreground()) {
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
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0u || pid != ctx->pid) {
        return TRUE;
    }

    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((style & WS_CHILD) != 0) {
        return TRUE;
    }

    // Reject tool, layered, transparent, or non-activating helper/overlay windows
    // (e.g. ReVIctory/Vesper helper windows or other in-process overlays).
    const LONG_PTR ex_style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    constexpr LONG_PTR kExcludedExStyles =
        WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT |
        WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
    if ((ex_style & kExcludedExStyles) != 0) {
        return TRUE;
    }

    // Ignore DWM-cloaked windows that still report IsWindowVisible() == TRUE.
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
        cloaked != 0u) {
        return TRUE;
    }

    wchar_t class_name[128]{};
    if (GetClassNameW(hwnd, class_name, static_cast<int>(sizeof(class_name) / sizeof(class_name[0]))) > 0) {
        if (std::wcscmp(class_name, kOverlayClassName) == 0) {
            return TRUE;
        }
    }

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) {
        return TRUE;
    }
    const std::int64_t w = static_cast<std::int64_t>(rc.right - rc.left);
    const std::int64_t h = static_cast<std::int64_t>(rc.bottom - rc.top);
    if (w < kMinGameWindowWidth || h < kMinGameWindowHeight ||
        w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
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
            // Defer DestroyWindow until after D3D11/ImGui shutdown in thread_main().
            PostQuitMessage(0);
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
    IDXGISwapChain1* swap_chain = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    IDCompositionDevice* dcomp_device = nullptr;
    IDCompositionTarget* dcomp_target = nullptr;
    IDCompositionVisual* dcomp_visual = nullptr;
    UINT width = 0;
    UINT height = 0;

    bool create(HWND hwnd, UINT init_w, UINT init_h) {
        if (!hwnd || init_w == 0 || init_h == 0 ||
            init_w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            init_h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
            return false;
        }

        const D3D_FEATURE_LEVEL feature_levels[] = {
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_0,
        };
        D3D_FEATURE_LEVEL created_level{};

        constexpr UINT create_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        HRESULT hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            create_flags,
            feature_levels,
            static_cast<UINT>(sizeof(feature_levels) / sizeof(feature_levels[0])),
            D3D11_SDK_VERSION,
            &device,
            &created_level,
            &context);

        if (FAILED(hr)) {
            hr = D3D11CreateDevice(
                nullptr,
                D3D_DRIVER_TYPE_WARP,
                nullptr,
                create_flags,
                feature_levels,
                static_cast<UINT>(sizeof(feature_levels) / sizeof(feature_levels[0])),
                D3D11_SDK_VERSION,
                &device,
                &created_level,
                &context);
        }

        if (FAILED(hr) || !device || !context) {
            release();
            return false;
        }

        IDXGIDevice* dxgi_device = nullptr;
        IDXGIAdapter* dxgi_adapter = nullptr;
        IDXGIFactory2* dxgi_factory = nullptr;

        hr = device->QueryInterface(IID_PPV_ARGS(&dxgi_device));
        if (SUCCEEDED(hr) && dxgi_device) {
            hr = dxgi_device->GetAdapter(&dxgi_adapter);
        }
        if (SUCCEEDED(hr) && dxgi_adapter) {
            hr = dxgi_adapter->GetParent(IID_PPV_ARGS(&dxgi_factory));
        }

        if (SUCCEEDED(hr) && dxgi_factory) {
            DXGI_SWAP_CHAIN_DESC1 sd{};
            sd.Width = init_w;
            sd.Height = init_h;
            sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sd.Stereo = FALSE;
            sd.SampleDesc.Count = 1;
            sd.SampleDesc.Quality = 0;
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.BufferCount = 2;
            sd.Scaling = DXGI_SCALING_STRETCH;
            sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            sd.Flags = 0;

            hr = dxgi_factory->CreateSwapChainForComposition(
                device, &sd, nullptr, &swap_chain);
        }

        if (SUCCEEDED(hr) && swap_chain && dxgi_device) {
            hr = DCompositionCreateDevice(dxgi_device, IID_PPV_ARGS(&dcomp_device));
        }
        if (SUCCEEDED(hr) && dcomp_device) {
            hr = dcomp_device->CreateTargetForHwnd(hwnd, TRUE, &dcomp_target);
        }
        if (SUCCEEDED(hr) && dcomp_device) {
            hr = dcomp_device->CreateVisual(&dcomp_visual);
        }
        if (SUCCEEDED(hr) && dcomp_visual && dcomp_target) {
            hr = dcomp_visual->SetContent(swap_chain);
            if (SUCCEEDED(hr)) {
                hr = dcomp_target->SetRoot(dcomp_visual);
            }
            if (SUCCEEDED(hr)) {
                hr = dcomp_device->Commit();
            }
        }

        if (dxgi_factory) {
            dxgi_factory->Release();
        }
        if (dxgi_adapter) {
            dxgi_adapter->Release();
        }
        if (dxgi_device) {
            dxgi_device->Release();
        }

        if (FAILED(hr) || !swap_chain || !dcomp_device || !dcomp_target || !dcomp_visual) {
            release();
            return false;
        }

        width = init_w;
        height = init_h;
        if (!create_rtv()) {
            release();
            return false;
        }
        return true;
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

    bool resize(UINT new_w, UINT new_h, bool& out_device_lost) {
        out_device_lost = false;
        if (!swap_chain || !context || !device || new_w == 0 || new_h == 0 ||
            new_w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            new_h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
            return false;
        }
        if (new_w == width && new_h == height && rtv != nullptr) {
            return true;
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
        release_rtv();
        const HRESULT hr = swap_chain->ResizeBuffers(0, new_w, new_h, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
        if (FAILED(hr)) {
            out_device_lost = is_device_lost_hr(hr) ||
                              is_device_lost_hr(device->GetDeviceRemovedReason());
            return false;
        }
        width = new_w;
        height = new_h;
        if (!create_rtv()) {
            out_device_lost = is_device_lost_hr(device->GetDeviceRemovedReason());
            return false;
        }
        if (dcomp_device) {
            (void)dcomp_device->Commit();
        }
        return true;
    }

    void release() noexcept {
        if (context) {
            context->OMSetRenderTargets(0, nullptr, nullptr);
        }
        release_rtv();
        if (dcomp_visual) {
            dcomp_visual->Release();
            dcomp_visual = nullptr;
        }
        if (dcomp_target) {
            dcomp_target->Release();
            dcomp_target = nullptr;
        }
        if (dcomp_device) {
            dcomp_device->Release();
            dcomp_device = nullptr;
        }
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

    std::lock_guard<std::mutex> lk(g_overlay_lifecycle_mutex);
    if (running_.load(std::memory_order_acquire)) {
        return false;
    }

    // Reap any previously finished worker thread before spawning a new one.
    if (worker_.joinable()) {
        worker_.join();
    }

    ui_ = ui;
    hud_provider_ = std::move(hud_provider);
    on_quick_waypoint_ = std::move(on_quick_waypoint);
    stop_requested_.store(false, std::memory_order_release);
    overlay_hwnd_.store(0, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    try {
        worker_ = std::thread([this]() {
            thread_main();
        });
    } catch (...) {
        running_.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

void OverlayD3D11::stop() {
    std::lock_guard<std::mutex> lk(g_overlay_lifecycle_mutex);
    stop_requested_.store(true, std::memory_order_release);

    const HWND hwnd = reinterpret_cast<HWND>(overlay_hwnd_.load(std::memory_order_acquire));
    if (hwnd && IsWindow(hwnd)) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }

    if (worker_.joinable()) {
        if (worker_.get_id() == std::this_thread::get_id()) {
            worker_.detach();
        } else {
            worker_.join();
        }
    }

    overlay_hwnd_.store(0, std::memory_order_release);
    running_.store(false, std::memory_order_release);
}

void OverlayD3D11::thread_main() {
    if (stop_requested_.load(std::memory_order_acquire)) {
        running_.store(false, std::memory_order_release);
        return;
    }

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

    // Use WS_EX_NOREDIRECTIONBITMAP for native DirectComposition per-pixel alpha
    // (DXGI_ALPHA_MODE_PREMULTIPLIED) with zero opaque GDI backing bitmap.
    const DWORD ex_style = WS_EX_NOREDIRECTIONBITMAP | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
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

    if (stop_requested_.load(std::memory_order_acquire)) {
        overlay_hwnd_.store(0, std::memory_order_release);
        DestroyWindow(hwnd);
        if (registered_class) {
            UnregisterClassW(kOverlayClassName, hinst);
        }
        running_.store(false, std::memory_order_release);
        return;
    }

    D3D11State d3d{};
    if (!d3d.create(hwnd, 1280, 720) || stop_requested_.load(std::memory_order_acquire)) {
        d3d.release();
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

    bool imgui_win32_inited = false;
    bool imgui_dx11_inited = false;
    if (!stop_requested_.load(std::memory_order_acquire)) {
        imgui_win32_inited = ImGui_ImplWin32_Init(hwnd);
        if (imgui_win32_inited) {
            imgui_dx11_inited = ImGui_ImplDX11_Init(d3d.device, d3d.context);
        }
    }

    InputPoller input{};
    HWND target_hwnd = nullptr;
    RECT last_rect{0, 0, 0, 0};
    bool overlay_visible = false;
    bool device_lost = false;
    auto last_frame_time = Clock::now();
    auto last_window_scan = Clock::time_point{};
    auto next_device_retry = Clock::time_point{};

    bool quit = !(imgui_win32_inited && imgui_dx11_inited);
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
            IsIconic(target_hwnd) || (now - last_window_scan) > std::chrono::milliseconds(500)) {
            target_hwnd = find_game_window(hwnd);
            last_window_scan = now;
        }

        RECT target_rect{};
        const bool target_ready = target_hwnd && IsWindow(target_hwnd) &&
                                  IsWindowVisible(target_hwnd) && !IsIconic(target_hwnd) &&
                                  is_process_foreground() &&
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
        const std::int64_t raw_w = static_cast<std::int64_t>(target_rect.right) - target_rect.left;
        const std::int64_t raw_h = static_cast<std::int64_t>(target_rect.bottom) - target_rect.top;
        if (raw_w <= 0 || raw_h <= 0 ||
            raw_w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
            raw_h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
            if (overlay_visible) {
                ShowWindow(hwnd, SW_HIDE);
                overlay_visible = false;
            }
            input.reset_all();
            Sleep(16);
            continue;
        }

        const UINT target_w = static_cast<UINT>(raw_w);
        const UINT target_h = static_cast<UINT>(raw_h);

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

        // Recover cleanly after DXGI_ERROR_DEVICE_REMOVED / DXGI_ERROR_DEVICE_RESET
        // (e.g. fullscreen Alt+Tab, display mode switch, or GPU TDR).
        if (device_lost) {
            if (now < next_device_retry) {
                Sleep(16);
                continue;
            }
            if (d3d.create(hwnd, target_w, target_h)) {
                imgui_dx11_inited = ImGui_ImplDX11_Init(d3d.device, d3d.context);
                if (imgui_dx11_inited) {
                    device_lost = false;
                } else {
                    d3d.release();
                    next_device_retry = now + std::chrono::milliseconds(250);
                    Sleep(16);
                    continue;
                }
            } else {
                next_device_retry = now + std::chrono::milliseconds(250);
                Sleep(16);
                continue;
            }
        }

        if (target_w != d3d.width || target_h != d3d.height || d3d.rtv == nullptr) {
            bool resize_device_lost = false;
            if (!d3d.resize(target_w, target_h, resize_device_lost)) {
                if (resize_device_lost) {
                    if (imgui_dx11_inited) {
                        ImGui_ImplDX11_Shutdown();
                        imgui_dx11_inited = false;
                    }
                    d3d.release();
                    device_lost = true;
                    next_device_retry = now + std::chrono::milliseconds(100);
                }
                Sleep(16);
                continue;
            }
        }

        RECT ov_client{};
        if (!GetClientRect(hwnd, &ov_client) ||
            ov_client.right <= ov_client.left || ov_client.bottom <= ov_client.top ||
            d3d.rtv == nullptr || d3d.context == nullptr || d3d.swap_chain == nullptr) {
            Sleep(16);
            continue;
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

        const HRESULT present_hr = d3d.swap_chain->Present(1, 0);
        if (is_device_lost_hr(present_hr)) {
            if (imgui_dx11_inited) {
                ImGui_ImplDX11_Shutdown();
                imgui_dx11_inited = false;
            }
            d3d.release();
            device_lost = true;
            next_device_retry = Clock::now() + std::chrono::milliseconds(100);
        } else if (present_hr == DXGI_STATUS_OCCLUDED) {
            Sleep(16);
        }
    }

    if (imgui_dx11_inited) {
        ImGui_ImplDX11_Shutdown();
    }
    if (imgui_win32_inited) {
        ImGui_ImplWin32_Shutdown();
    }
    if (ctx) {
        ImGui::DestroyContext(ctx);
    }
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
