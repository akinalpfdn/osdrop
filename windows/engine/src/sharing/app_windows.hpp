#pragma once

// Windows of other apps, for sharing (DEVPLAN Phase 26): the one the user worked in last, moved by
// what the user sees of it, and put back as it was. For threads that see physical pixels.

#include <osdrop/win/window_sharing.hpp>

#include <windows.h>

#include <memory>
#include <optional>
#include <string>

namespace osdrop::engine::sharing {

class NativeWindow final : public win::AppWindow {
public:
    explicit NativeWindow(HWND window);

    std::string title() const override;
    std::string app_name() const override;
    win::WindowPlace place() const override;
    bool move(const win::PixelRect& frame) override;
    void restore(const win::WindowPlace& place) override;
    void raise() override;

    [[nodiscard]] HWND handle() const { return window_; }

private:
    HWND window_;
    WINDOWPLACEMENT original_{}; ///< with where a maximised window goes when it is no longer one
};

/// The topmost window that can be sent, or why the topmost one cannot. Osdrop's own windows, the
/// desktop, the taskbar and minimised windows do not count.
[[nodiscard]] win::Expected<std::unique_ptr<win::AppWindow>, win::WindowNotice> front_window();

/// The cursor shown now, by the system cursor it is; nullopt for one of an app's own.
[[nodiscard]] std::optional<osdrop_cursor_kind> cursor_kind();

} // namespace osdrop::engine::sharing
