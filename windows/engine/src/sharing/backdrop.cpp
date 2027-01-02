#include "sharing/backdrop.hpp"

namespace osdrop::engine::sharing {
namespace {

constexpr const wchar_t* kBackdropClass = L"OsdropWindowBackdrop";

} // namespace

Backdrop::~Backdrop() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
    }
}

void Backdrop::cover(const win::PixelRect& monitor) {
    if (window_ == nullptr) {
        WNDCLASSEXW description{};
        description.cbSize = sizeof(description);
        description.lpfnWndProc = DefWindowProcW;
        description.hInstance = GetModuleHandleW(nullptr);
        description.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        description.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        description.lpszClassName = kBackdropClass;
        RegisterClassExW(&description); // fails when an earlier one did it: the class is there
        window_ =
            CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kBackdropClass, L"", WS_POPUP, 0,
                            0, 0, 0, nullptr, nullptr, description.hInstance, nullptr);
    }
    // A pixel short, in the taskbar's strip: Windows treats one that fills the monitor as a
    // full-screen app.
    SetWindowPos(window_, HWND_BOTTOM, monitor.left, monitor.top, monitor.right - monitor.left,
                 monitor.bottom - monitor.top - 1, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

} // namespace osdrop::engine::sharing
