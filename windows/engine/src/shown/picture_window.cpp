#include "shown/picture_window.hpp"

#include <osdrop/win/clipboard_text.hpp>

#include <windows.h>

#include <imm.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <string>
#include <utility>

namespace osdrop::engine::shown {
namespace {

constexpr const wchar_t* kWindowClass = L"OsdropSharedWindow";
constexpr DWORD kStyle = WS_OVERLAPPEDWINDOW;
constexpr std::uint8_t kLeft = 0;
constexpr std::uint8_t kRight = 1;
constexpr std::uint8_t kMiddle = 2;
constexpr std::uint8_t kBack = 3;
constexpr std::uint8_t kForward = 4;
constexpr LPARAM kExtendedKey = LPARAM{1} << 24;
constexpr UINT kExtendedPrefix = 0xE0;
constexpr WPARAM kSystemCommandMask = 0xFFF0; // Windows uses the low four bits itself

/// Virtual keys in the order of HID usages 0xE0 to 0xE7.
constexpr std::array<int, 8> kModifiers{VK_LCONTROL, VK_LSHIFT, VK_LMENU, VK_LWIN,
                                        VK_RCONTROL, VK_RSHIFT, VK_RMENU, VK_RWIN};

/// The module this code is in: the engine's DLL, which owns the window class.
HINSTANCE this_module() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       kWindowClass, &module);
    return module;
}

/// Osdrop's own icon, from the running program; null leaves Windows' default.
HICON program_icon(bool small_size) {
    std::array<wchar_t, MAX_PATH> path{};
    if (GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())) == 0) {
        return nullptr;
    }
    HICON icon = nullptr;
    ExtractIconExW(path.data(), 0, small_size ? nullptr : &icon, small_size ? &icon : nullptr, 1);
    return icon;
}

win::ClickSettings click_settings() {
    return {.interval = std::chrono::milliseconds(GetDoubleClickTime()),
            .width = GetSystemMetrics(SM_CXDOUBLECLK),
            .height = GetSystemMetrics(SM_CYDOUBLECLK)};
}

win::PixelSize size_of(const win::ShownLook& look) {
    return {.width = static_cast<std::int32_t>(look.pixel_width),
            .height = static_cast<std::int32_t>(look.pixel_height)};
}

win::Pixel point_of(LPARAM lparam) {
    return {.x = GET_X_LPARAM(lparam), .y = GET_Y_LPARAM(lparam)};
}

bool is_down(int virtual_key) {
    return GetKeyState(virtual_key) < 0;
}

bool caps_lock_on() {
    return (static_cast<unsigned>(GetKeyState(VK_CAPITAL)) & 1U) != 0;
}

std::uint8_t held_modifiers() {
    unsigned held = 0;
    for (std::size_t i = 0; i < kModifiers.size(); ++i) {
        held |= is_down(kModifiers.at(i)) ? 1U << i : 0U;
    }
    return static_cast<std::uint8_t>(held);
}

/// AltGr sends a left Ctrl that nobody pressed right before the right Alt, at the same time.
bool is_part_of_alt_gr(WPARAM virtual_key, LPARAM lparam) {
    if (virtual_key != VK_CONTROL || (lparam & kExtendedKey) != 0) {
        return false;
    }
    MSG next{};
    return PeekMessageW(&next, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE) != FALSE &&
           next.wParam == VK_MENU && (next.lParam & kExtendedKey) != 0 &&
           next.time == static_cast<DWORD>(GetMessageTime());
}

win::ScanCode scan_of(WPARAM virtual_key, LPARAM lparam) {
    const auto code = static_cast<std::uint16_t>((static_cast<ULONG_PTR>(lparam) >> 16U) & 0xFFU);
    if (code != 0) {
        return {.code = code, .extended = (lparam & kExtendedKey) != 0};
    }
    // Programs that type by virtual key leave the scan code out.
    const UINT mapped = MapVirtualKeyW(static_cast<UINT>(virtual_key), MAPVK_VK_TO_VSC_EX);
    return {.code = static_cast<std::uint16_t>(mapped & 0xFFU),
            .extended = (mapped >> 8U) == kExtendedPrefix};
}

/// Null hides the cursor. Windows has no hands that grab.
HCURSOR cursor_of(osdrop_cursor_kind kind) {
    const auto system = [](const wchar_t* name) { return LoadCursorW(nullptr, name); };
    switch (kind) {
    case OSDROP_CURSOR_HIDDEN:
        return nullptr;
    case OSDROP_CURSOR_TEXT:
        return system(IDC_IBEAM);
    case OSDROP_CURSOR_LINK:
    case OSDROP_CURSOR_GRAB:
    case OSDROP_CURSOR_GRABBING:
        return system(IDC_HAND);
    case OSDROP_CURSOR_CROSSHAIR:
        return system(IDC_CROSS);
    case OSDROP_CURSOR_NOT_ALLOWED:
        return system(IDC_NO);
    case OSDROP_CURSOR_RESIZE_HORIZONTAL:
        return system(IDC_SIZEWE);
    case OSDROP_CURSOR_RESIZE_VERTICAL:
        return system(IDC_SIZENS);
    case OSDROP_CURSOR_RESIZE_DIAGONAL_DOWN:
        return system(IDC_SIZENWSE);
    case OSDROP_CURSOR_RESIZE_DIAGONAL_UP:
        return system(IDC_SIZENESW);
    case OSDROP_CURSOR_MOVE:
        return system(IDC_SIZEALL);
    case OSDROP_CURSOR_WAIT:
        return system(IDC_WAIT);
    case OSDROP_CURSOR_ARROW:
    case OSDROP_CURSOR_KIND_MAX_ENUM:
        break;
    }
    return system(IDC_ARROW);
}

/// Where a new window goes: centred in the work area of the cursor's monitor, or with its title bar
/// under the cursor, held at `grab`.
RECT placement_of(const win::ShownLook& look, POINT cursor, std::optional<std::uint16_t> grab) {
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    UINT dpi = USER_DEFAULT_SCREEN_DPI;
    UINT dpi_y = USER_DEFAULT_SCREEN_DPI;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &dpi_y))) {
        dpi = USER_DEFAULT_SCREEN_DPI;
    }
    RECT border{};
    AdjustWindowRectExForDpi(&border, kStyle, FALSE, 0, dpi);
    const LONG border_width = border.right - border.left;
    const LONG border_height = border.bottom - border.top;
    const RECT& work = info.rcWork;
    const win::PixelSize client = win::initial_client(
        size_of(look), look.scale_percent, dpi,
        {.width = static_cast<std::int32_t>(work.right - work.left - border_width),
         .height = static_cast<std::int32_t>(work.bottom - work.top - border_height)});
    const LONG width = client.width + border_width;
    const LONG height = client.height + border_height;
    if (grab) {
        const LONG held_left = cursor.x - win::held_at(width, *grab, dpi);
        const LONG held_top = cursor.y + border.top / 2; // the middle of the title bar
        return {.left = held_left,
                .top = held_top,
                .right = held_left + width,
                .bottom = held_top + height};
    }
    const LONG left = work.left + (work.right - work.left - width) / 2;
    const LONG top = work.top + (work.bottom - work.top - height) / 2;
    return {.left = left, .top = top, .right = left + width, .bottom = top + height};
}

/// Whether the window fills a half or a quarter of the screen that Windows snapped it to. Windows
/// 10 1903 and later know; no import library has the function.
bool is_arranged(HWND window) {
    using IsWindowArranged = BOOL(WINAPI*)(HWND);
    static const auto ask = [] {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        return user32 == nullptr ? nullptr
                                 : reinterpret_cast<IsWindowArranged>(reinterpret_cast<void*>(
                                       GetProcAddress(user32, "IsWindowArranged")));
    }();
    return ask != nullptr && ask(window) != FALSE;
}

std::wstring wide(const std::string& text) {
    const auto units = win::utf16_of_utf8(text);
    return units ? std::wstring(units->begin(), units->end()) : std::wstring();
}

} // namespace

PictureWindow::PictureWindow(const win::ShownWindow& window, const win::ShownLook& look,
                             std::string app_name, std::optional<std::uint16_t> grab,
                             win::WindowOwnerLink& link, Listener listener)
    : id_(window), link_(&link), app_name_(std::move(app_name)), listener_(std::move(listener)),
      view_(size_of(look), click_settings(),
            {.presence =
                 [&link, window](const osdrop_window_presence& presence) {
                     link.set_window_presence(window, presence);
                 },
             .input = [&link,
                       window](const osdrop_input& input) { link.window_input(window, input); }}),
      sizing_(size_of(look), look.scale_percent), cursor_(cursor_of(OSDROP_CURSOR_ARROW)) {
    if (!create(look, grab)) {
        return;
    }
    RECT client{};
    GetClientRect(window_, &client);
    const win::PixelSize size{.width = client.right, .height = client.bottom};
    view_.set_client(size);
    sizing_.settled(size, GetDpiForWindow(window_));
    picture_ = std::make_unique<video::PictureThread>(
        window_, size_of(look), size,
        video::PictureThread::Callbacks{
            .keyframe_needed = [&link, window] { link.request_window_keyframe(window); },
            .failed = listener_.failed});
    ShowWindow(window_, SW_SHOWNOACTIVATE);
    // A program in the background may not raise its windows, except through the topmost ones.
    constexpr UINT kKeep = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, kKeep);
    SetWindowPos(window_, HWND_NOTOPMOST, 0, 0, 0, 0, kKeep);
}

PictureWindow::~PictureWindow() {
    picture_.reset(); // it draws into the window
    if (window_ != nullptr) {
        SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
        DestroyWindow(window_);
    }
}

ATOM PictureWindow::window_class() {
    static const ATOM registered = [] {
        WNDCLASSEXW description{};
        description.cbSize = sizeof(description);
        description.lpfnWndProc = window_proc;
        description.hInstance = this_module();
        description.hIcon = program_icon(false);
        description.hIconSm = program_icon(true);
        description.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        description.lpszClassName = kWindowClass;
        return RegisterClassExW(&description);
    }();
    return registered;
}

bool PictureWindow::create(const win::ShownLook& look, std::optional<std::uint16_t> grab) {
    if (window_class() == 0) {
        return false;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    const RECT frame = placement_of(look, cursor, grab);
    if (grab) {
        held_at_ = cursor;
    }
    window_ = CreateWindowExW(0, kWindowClass, L"", kStyle, frame.left, frame.top,
                              frame.right - frame.left, frame.bottom - frame.top, nullptr, nullptr,
                              this_module(), nullptr);
    if (window_ == nullptr) {
        return false;
    }
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    ImmAssociateContext(window_, nullptr); // keys go to the other computer's input method
    set_title(look.title);
    return true;
}

void PictureWindow::set_title(const std::string& title) {
    SetWindowTextW(window_, wide(title.empty() ? app_name_ : title).c_str());
}

void PictureWindow::set_look(const win::ShownLook& look) {
    if (picture_ == nullptr) {
        return;
    }
    set_title(look.title);
    view_.set_picture(size_of(look));
    picture_->set_picture(size_of(look));
    if (sizing_.follows(size_of(look), look.scale_percent)) {
        if (in_size_move_) {
            follows_later_ = true;
        } else {
            follow_picture();
        }
    }
}

void PictureWindow::set_cursor(osdrop_cursor_kind kind) {
    cursor_ = cursor_of(kind);
    if (view_.hovered()) {
        SetCursor(cursor_); // it may rest there, and Windows asks only when it moves
    }
}

LRESULT CALLBACK PictureWindow::window_proc(HWND window, UINT message, WPARAM wparam,
                                            LPARAM lparam) {
    auto* self = reinterpret_cast<PictureWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self != nullptr) {
        if (const auto result = self->handle(message, wparam, lparam)) {
            return *result;
        }
    }
    // Moving and resizing run their own message loop in here, which may destroy `self`.
    return DefWindowProcW(window, message, wparam, lparam);
}

std::optional<LRESULT> PictureWindow::handle(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_SIZE:
        resized({.width = GET_X_LPARAM(lparam), .height = GET_Y_LPARAM(lparam)});
        return 0;
    case WM_ENTERSIZEMOVE:
        in_size_move_ = true;
        return 0;
    case WM_MOVING:
        moving(*reinterpret_cast<const RECT*>(lparam));
        return std::nullopt;
    case WM_EXITSIZEMOVE:
        in_size_move_ = false;
        if (std::exchange(moving_, false)) {
            listener_.moving(false);
        }
        ask_for_size();
        return 0;
    case WM_DPICHANGED: {
        const RECT& suggested = *reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(window_, nullptr, suggested.left, suggested.top,
                     suggested.right - suggested.left, suggested.bottom - suggested.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SETFOCUS:
        view_.focused(held_modifiers(), caps_lock_on());
        return 0;
    case WM_KILLFOCUS:
        view_.unfocused();
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lparam) != HTCLIENT) {
            return std::nullopt;
        }
        SetCursor(view_.hovered() ? cursor_ : cursor_of(OSDROP_CURSOR_ARROW));
        return TRUE;
    case WM_SYSCOMMAND:
        // Alt and F10 belong to the picture, not to a menu.
        return (wparam & kSystemCommandMask) == SC_KEYMENU ? std::optional<LRESULT>(0)
                                                           : std::nullopt;
    case WM_CLOSE:
        ShowWindow(window_, SW_HIDE);
        listener_.closed();
        return 0;
    default:
        break;
    }
    if (message >= WM_KEYFIRST && message <= WM_KEYLAST) {
        return handle_keyboard(message, wparam, lparam);
    }
    return handle_mouse(message, wparam, lparam);
}

void PictureWindow::moving(const RECT& frame) {
    if (moving_) {
        return;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    grab_ = win::grab_of(cursor.x - frame.left, frame.right - frame.left);
    moving_ = true;
    listener_.moving(true);
}

void PictureWindow::resized(win::PixelSize client) {
    view_.set_client(client);
    if (picture_ != nullptr) {
        picture_->set_client(client);
        if (!in_size_move_ && !following_) {
            ask_for_size(); // maximised, restored or snapped
        }
    }
}

void PictureWindow::ask_for_size() {
    RECT client{};
    GetClientRect(window_, &client);
    const auto wanted =
        sizing_.resized({.width = client.right, .height = client.bottom}, GetDpiForWindow(window_));
    if (wanted) {
        follows_later_ = false; // the answer to this one counts
        link_->resize_window(id_, static_cast<std::uint16_t>(wanted->width),
                             static_cast<std::uint16_t>(wanted->height));
    } else if (std::exchange(follows_later_, false)) {
        follow_picture();
    }
}

void PictureWindow::follow_picture() {
    if (IsZoomed(window_) != FALSE || IsIconic(window_) != FALSE || is_arranged(window_)) {
        return; // the picture is centred in it
    }
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &info);
    const UINT dpi = GetDpiForWindow(window_);
    RECT border{};
    AdjustWindowRectExForDpi(&border, kStyle, FALSE, 0, dpi);
    const LONG border_width = border.right - border.left;
    const LONG border_height = border.bottom - border.top;
    const win::PixelSize client = sizing_.client(
        dpi,
        {.width = static_cast<std::int32_t>(info.rcWork.right - info.rcWork.left - border_width),
         .height =
             static_cast<std::int32_t>(info.rcWork.bottom - info.rcWork.top - border_height)});
    following_ = true;
    SetWindowPos(window_, nullptr, 0, 0, client.width + border_width, client.height + border_height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    following_ = false;
    RECT taken{}; // Windows has a smallest size of its own
    GetClientRect(window_, &taken);
    sizing_.settled({.width = taken.right, .height = taken.bottom}, dpi);
}

std::optional<LRESULT> PictureWindow::handle_mouse(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_MOUSEMOVE:
        if (!tracks_leaving_) {
            TRACKMOUSEEVENT track{.cbSize = sizeof(TRACKMOUSEEVENT),
                                  .dwFlags = TME_LEAVE,
                                  .hwndTrack = window_,
                                  .dwHoverTime = 0};
            tracks_leaving_ = TrackMouseEvent(&track) != FALSE;
        }
        view_.mouse_moved(point_of(lparam));
        return 0;
    case WM_MOUSELEAVE:
        tracks_leaving_ = false;
        view_.mouse_left();
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        button(kLeft, message == WM_LBUTTONDOWN, lparam);
        return 0;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
        button(kRight, message == WM_RBUTTONDOWN, lparam);
        return 0;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
        button(kMiddle, message == WM_MBUTTONDOWN, lparam);
        return 0;
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
        button(GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? kBack : kForward, message == WM_XBUTTONDOWN,
               lparam);
        return TRUE;
    case WM_MOUSEWHEEL:
        wheel({.vertical = GET_WHEEL_DELTA_WPARAM(wparam), .horizontal = 0}, lparam);
        return 0;
    case WM_MOUSEHWHEEL:
        wheel({.vertical = 0, .horizontal = GET_WHEEL_DELTA_WPARAM(wparam)}, lparam);
        return 0;
    case WM_CAPTURECHANGED:
        view_.release_buttons(); // nothing is held when the window let go of the mouse itself
        return 0;
    default:
        return std::nullopt;
    }
}

void PictureWindow::button(std::uint8_t button, bool down, LPARAM lparam) {
    const bool held = view_.holds_buttons();
    view_.button(button, down, point_of(lparam), win::WindowView::Clock::now());
    if (!held && view_.holds_buttons()) {
        SetCapture(window_);
    } else if (held && !view_.holds_buttons()) {
        ReleaseCapture();
    }
}

void PictureWindow::wheel(win::Wheel wheel, LPARAM lparam) {
    POINT at{.x = GET_X_LPARAM(lparam), .y = GET_Y_LPARAM(lparam)}; // of the screen, unlike others
    ScreenToClient(window_, &at);
    view_.wheel(wheel, {.x = at.x, .y = at.y});
}

std::optional<LRESULT> PictureWindow::handle_keyboard(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_SYSKEYDOWN:
        if (wparam == VK_F4) {
            return std::nullopt; // Alt+F4 closes the window
        }
        [[fallthrough]];
    case WM_KEYDOWN:
        key(wparam, lparam, true);
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        key(wparam, lparam, false);
        return 0;
    default:
        return 0; // characters: the other computer makes its own from the keys
    }
}

void PictureWindow::key(WPARAM virtual_key, LPARAM lparam, bool down) {
    if (virtual_key == VK_PACKET || is_part_of_alt_gr(virtual_key, lparam)) {
        return;
    }
    if (virtual_key == VK_CAPITAL) {
        view_.caps_lock(caps_lock_on());
        return;
    }
    view_.key(scan_of(virtual_key, lparam), down);
}

} // namespace osdrop::engine::shown
