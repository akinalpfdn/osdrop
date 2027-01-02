#include "sharing/app_windows.hpp"

#include <osdrop/win/screens.hpp>

#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace osdrop::engine::sharing {
namespace {

using win::WindowNotice;

constexpr std::size_t kMaxAppNameBytes = 64; // docs/PROTOCOL.md, "Shared windows"
constexpr const char* kUnnamedApp = "Windows";
constexpr const wchar_t* kStoreAppFrame = L"ApplicationFrameWindow";
/// Windows of the shell that are always there.
constexpr std::array<std::wstring_view, 4> kShellClasses{L"Progman", L"WorkerW", L"Shell_TrayWnd",
                                                         L"Shell_SecondaryTrayWnd"};
/// A window that crosses to a monitor of another scale is resized by its app after the first try.
constexpr int kMoveAttempts = 4;
/// An app acts on a move while it is asked, and on another scale a moment later.
constexpr DWORD kSettlePollMilliseconds = 15;
constexpr int kSettlePolls = 10;

class Handle {
public:
    explicit Handle(HANDLE handle = nullptr) : handle_(handle) {}
    ~Handle() {
        if (handle_ != nullptr) {
            CloseHandle(handle_);
        }
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&&) = delete;
    Handle& operator=(Handle&&) = delete;
    [[nodiscard]] HANDLE get() const { return handle_; }
    [[nodiscard]] HANDLE* put() { return &handle_; }

private:
    HANDLE handle_;
};

std::string utf8(const std::wstring& text) {
    const int length = static_cast<int>(text.size());
    const int bytes =
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), length, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(std::max(bytes, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), length, result.data(), bytes, nullptr, nullptr);
    return result;
}

win::PixelRect rect_of(const RECT& rect) {
    return {.left = rect.left, .top = rect.top, .right = rect.right, .bottom = rect.bottom};
}

std::wstring class_of(HWND window) {
    std::array<wchar_t, 256> name{};
    const int length = GetClassNameW(window, name.data(), static_cast<int>(name.size()));
    return {name.data(), static_cast<std::size_t>(std::max(length, 0))};
}

std::wstring title_of(HWND window) {
    // Read from Windows' copy, so an app that does not answer cannot hold this thread.
    std::array<wchar_t, 1024> text{};
    const int length = InternalGetWindowText(window, text.data(), static_cast<int>(text.size()));
    return {text.data(), static_cast<std::size_t>(std::max(length, 0))};
}

/// What the user sees of a window, without the invisible borders it is resized by.
win::PixelRect frame_of(HWND window) {
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) {
        GetWindowRect(window, &frame);
    }
    return rect_of(frame);
}

bool is_cloaked(HWND window) {
    DWORD cloaked = 0; // on another virtual desktop, or a Store app that is suspended
    return SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
           cloaked != 0;
}

DWORD process_of(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    return process;
}

/// Store apps show their window in a frame of another process.
DWORD app_process_of(HWND window) {
    struct Search {
        DWORD frame;
        DWORD found;
    } search{.frame = process_of(window), .found = 0};
    if (class_of(window) == kStoreAppFrame) {
        EnumChildWindows(
            window,
            [](HWND child, LPARAM context) -> BOOL {
                // NOLINTNEXTLINE(performance-no-int-to-ptr): EnumChildWindows passes it back
                auto& wanted = *reinterpret_cast<Search*>(context);
                const DWORD process = process_of(child);
                if (process != wanted.frame) {
                    wanted.found = process;
                }
                return wanted.found == 0 ? TRUE : FALSE;
            },
            reinterpret_cast<LPARAM>(&search));
    }
    return search.found != 0 ? search.found : search.frame;
}

/// The name in the program's version information; empty without one.
std::wstring described_name(const std::wstring& path) {
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    std::vector<std::byte> data(size);
    if (size == 0 || GetFileVersionInfoW(path.c_str(), 0, size, data.data()) == FALSE) {
        return {};
    }
    struct Translation {
        WORD language;
        WORD code_page;
    };
    Translation* translation = nullptr;
    UINT length = 0;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                       reinterpret_cast<void**>(&translation), &length) == FALSE ||
        length < sizeof(Translation)) {
        return {};
    }
    const std::wstring key = std::format(L"\\StringFileInfo\\{:04x}{:04x}\\FileDescription",
                                         translation->language, translation->code_page);
    wchar_t* name = nullptr;
    if (VerQueryValueW(data.data(), key.c_str(), reinterpret_cast<void**>(&name), &length) ==
            FALSE ||
        length == 0) {
        return {};
    }
    return name; // ends with a NUL
}

/// How much a process may do; nullopt when Windows does not let this one look, as with programs
/// that run as administrator.
std::optional<DWORD> integrity_of(HANDLE process) {
    Handle token;
    if (OpenProcessToken(process, TOKEN_QUERY, token.put()) == FALSE) {
        return std::nullopt;
    }
    alignas(TOKEN_MANDATORY_LABEL) std::array<std::byte, 128> buffer{};
    DWORD size = 0;
    if (GetTokenInformation(token.get(), TokenIntegrityLevel, buffer.data(),
                            static_cast<DWORD>(buffer.size()), &size) == FALSE) {
        return std::nullopt;
    }
    const auto& label = *reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buffer.data());
    return *GetSidSubAuthority(label.Label.Sid,
                               static_cast<DWORD>(*GetSidSubAuthorityCount(label.Label.Sid)) - 1);
}

/// Windows lets a program move and type into only those that may do no more than it.
bool is_out_of_reach(HWND window) {
    const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_of(window)));
    const auto own = integrity_of(GetCurrentProcess());
    const auto other = process.get() == nullptr ? std::nullopt : integrity_of(process.get());
    return !other || (own && *other > *own);
}

bool fills_its_monitor(HWND window) {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info) == FALSE) {
        return false;
    }
    return frame_of(window) == rect_of(info.rcMonitor);
}

/// Whether the place a maximised window goes back to is still this one once it has arrived on a
/// monitor of this scale and stands still.
bool keeps_normal_place(HWND window, const RECT& normal, UINT dpi) {
    WINDOWPLACEMENT now{};
    now.length = sizeof(now);
    for (int poll = 0, still = 0; poll < kSettlePolls && still < 3; ++poll) {
        Sleep(kSettlePollMilliseconds);
        const RECT last = now.rcNormalPosition;
        GetWindowPlacement(window, &now);
        still = GetDpiForWindow(window) == dpi && EqualRect(&last, &now.rcNormalPosition) != FALSE
                    ? still + 1
                    : 0;
    }
    return EqualRect(&normal, &now.rcNormalPosition) != FALSE;
}

/// A window the user would call one: with a title, in the Alt+Tab list.
bool is_app_window(HWND window) {
    if (IsWindowVisible(window) == FALSE || IsIconic(window) != FALSE || is_cloaked(window) ||
        process_of(window) == GetCurrentProcessId()) {
        return false;
    }
    const auto style = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    if ((style & WS_EX_APPWINDOW) == 0 && ((style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) != 0 ||
                                           GetWindow(window, GW_OWNER) != nullptr)) {
        return false;
    }
    return !title_of(window).empty() &&
           std::ranges::find(kShellClasses, class_of(window)) == kShellClasses.end();
}

} // namespace

NativeWindow::NativeWindow(HWND window) : window_(window) {
    original_.length = sizeof(original_);
    GetWindowPlacement(window_, &original_);
}

std::string NativeWindow::title() const {
    return utf8(title_of(window_));
}

std::string NativeWindow::app_name() const {
    std::array<wchar_t, 1024> path{};
    auto length = static_cast<DWORD>(path.size());
    const Handle process(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, app_process_of(window_)));
    std::string name;
    if (process.get() != nullptr &&
        QueryFullProcessImageNameW(process.get(), 0, path.data(), &length) != FALSE) {
        name = win::wire_text(utf8(described_name(path.data())), kMaxAppNameBytes);
        if (name.empty()) {
            name = win::wire_text(utf8(std::filesystem::path(path.data()).stem().wstring()),
                                  kMaxAppNameBytes);
        }
    }
    return name.empty() ? kUnnamedApp : name;
}

win::WindowPlace NativeWindow::place() const {
    return {.frame = frame_of(window_),
            .dpi = std::max(GetDpiForWindow(window_), UINT{1}),
            .maximised = IsZoomed(window_) != FALSE};
}

bool NativeWindow::move(const win::PixelRect& frame) {
    if (IsWindow(window_) == FALSE || IsHungAppWindow(window_) != FALSE) {
        return false; // it would hold this thread until it answers
    }
    if (IsZoomed(window_) != FALSE || IsIconic(window_) != FALSE) {
        ShowWindow(window_, SW_SHOWNOACTIVATE); // also takes maximised windows back to normal
        if (IsZoomed(window_) != FALSE) {
            ShowWindow(window_, SW_RESTORE);
        }
    }
    for (int attempt = 0; attempt < kMoveAttempts; ++attempt) {
        RECT outer{};
        GetWindowRect(window_, &outer);
        const win::PixelRect seen = frame_of(window_);
        const int left = frame.left - (seen.left - outer.left);
        const int top = frame.top - (seen.top - outer.top);
        const int right = frame.right + (outer.right - seen.right);
        const int bottom = frame.bottom + (outer.bottom - seen.bottom);
        if (SetWindowPos(window_, nullptr, left, top, right - left, bottom - top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER) == FALSE) {
            return false;
        }
        // Until it stands still: the app may still resize it for the monitor's scale.
        win::PixelRect last = frame_of(window_);
        for (int poll = 0, still = 0; poll < kSettlePolls && still < 3; ++poll) {
            Sleep(kSettlePollMilliseconds);
            const win::PixelRect now = frame_of(window_);
            still = now == last ? still + 1 : 0;
            last = now;
        }
        if (last == frame) {
            return true;
        }
    }
    // Its app keeps a size of its own; what counts is that it went.
    const win::PixelRect now = frame_of(window_);
    return now.left == frame.left && now.top == frame.top;
}

void NativeWindow::restore(const win::WindowPlace& place) {
    if (IsWindow(window_) == FALSE) {
        return;
    }
    if (place.maximised && IsWindowVisible(window_) != FALSE) {
        WINDOWPLACEMENT placement = original_;
        placement.showCmd = SW_SHOWMAXIMIZED;
        if (IsHungAppWindow(window_) != FALSE) {
            placement.flags |= WPF_ASYNCWINDOWPLACEMENT; // it would hold this thread
            SetWindowPlacement(window_, &placement);
            return;
        }
        // On its way to a monitor of another scale the app may resize its normal place for it.
        for (int attempt = 0; attempt < kMoveAttempts; ++attempt) {
            SetWindowPlacement(window_, &placement);
            if (keeps_normal_place(window_, original_.rcNormalPosition, place.dpi)) {
                return;
            }
        }
        return;
    }
    static_cast<void>(move(place.frame)); // as near as its app lets it
}

void NativeWindow::raise() {
    if (GetForegroundWindow() == window_ || SetForegroundWindow(window_) != FALSE) {
        return;
    }
    // Windows gives the keyboard to another program's window only on behalf of the one that had
    // the last input; an input that does nothing makes that this one.
    INPUT nothing{};
    nothing.type = INPUT_MOUSE;
    SendInput(1, &nothing, sizeof(nothing));
    SetForegroundWindow(window_);
}

win::Expected<std::unique_ptr<win::AppWindow>, WindowNotice> front_window() {
    using Result = win::Expected<std::unique_ptr<win::AppWindow>, WindowNotice>;
    for (HWND window = GetTopWindow(nullptr); window != nullptr;
         window = GetWindow(window, GW_HWNDNEXT)) {
        if (!is_app_window(window)) {
            continue;
        }
        if (is_out_of_reach(window)) {
            return Result::failure(WindowNotice::Elevated);
        }
        if (IsZoomed(window) == FALSE && fills_its_monitor(window)) {
            return Result::failure(WindowNotice::FullScreen);
        }
        if (IsWindowEnabled(window) == FALSE) {
            return Result::failure(WindowNotice::CannotMove); // it waits for a dialog of its own
        }
        return {std::make_unique<NativeWindow>(window)};
    }
    return Result::failure(WindowNotice::NoWindow);
}

std::optional<osdrop_cursor_kind> cursor_kind() {
    CURSORINFO info{};
    info.cbSize = sizeof(info);
    if (GetCursorInfo(&info) == FALSE) {
        return std::nullopt; // the secure desktop
    }
    if ((info.flags & CURSOR_SHOWING) == 0 || info.hCursor == nullptr) {
        return OSDROP_CURSOR_HIDDEN;
    }
    const std::array<std::pair<const wchar_t*, osdrop_cursor_kind>, 13> known{
        {{IDC_ARROW, OSDROP_CURSOR_ARROW},
         {IDC_IBEAM, OSDROP_CURSOR_TEXT},
         {IDC_HAND, OSDROP_CURSOR_LINK},
         {IDC_CROSS, OSDROP_CURSOR_CROSSHAIR},
         {IDC_NO, OSDROP_CURSOR_NOT_ALLOWED},
         {IDC_SIZEWE, OSDROP_CURSOR_RESIZE_HORIZONTAL},
         {IDC_SIZENS, OSDROP_CURSOR_RESIZE_VERTICAL},
         {IDC_SIZENWSE, OSDROP_CURSOR_RESIZE_DIAGONAL_DOWN},
         {IDC_SIZENESW, OSDROP_CURSOR_RESIZE_DIAGONAL_UP},
         {IDC_SIZEALL, OSDROP_CURSOR_MOVE},
         {IDC_WAIT, OSDROP_CURSOR_WAIT},
         {IDC_APPSTARTING, OSDROP_CURSOR_ARROW},
         {IDC_HELP, OSDROP_CURSOR_ARROW}}};
    for (const auto& [name, kind] : known) {
        if (LoadCursorW(nullptr, name) == info.hCursor) { // shared: the same handle every time
            return kind;
        }
    }
    return std::nullopt;
}

} // namespace osdrop::engine::sharing
