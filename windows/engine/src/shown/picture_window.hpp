#pragma once

// One window of another computer as a window of this PC: its picture, and its mouse and keyboard
// messages passed to WindowView. It behaves as other windows here do: the cursor stays this PC's,
// a click gives it the keyboard, and Alt+F4 or the close button gives the window back.

#include "video/picture_thread.hpp"

#include <osdrop/win/shown_windows.hpp>
#include <osdrop/win/window_sizing.hpp>
#include <osdrop/win/window_view.hpp>

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace osdrop::engine::shown {

/// Used on the window host's thread only, which is per-monitor DPI aware.
class PictureWindow {
public:
    struct Listener {
        std::function<void()> closed; ///< the user closed it, from its own window procedure
        std::function<void()> failed; ///< it cannot show the picture; from the picture's thread
        /// The left button moves it by its title bar (true) or no longer does, from its own window
        /// procedure.
        std::function<void(bool)> moving;
    };

    /// Opens on the monitor the cursor is on, in front, without taking the keyboard: in its middle,
    /// or with its title bar under the cursor, held at `grab` (WindowPresenter::opened).
    PictureWindow(const win::ShownWindow& window, const win::ShownLook& look, std::string app_name,
                  std::optional<std::uint16_t> grab, win::WindowOwnerLink& link, Listener listener);
    ~PictureWindow();
    PictureWindow(const PictureWindow&) = delete;
    PictureWindow& operator=(const PictureWindow&) = delete;
    PictureWindow(PictureWindow&&) = delete;
    PictureWindow& operator=(PictureWindow&&) = delete;

    /// Null when Windows refused the window.
    [[nodiscard]] video::PictureThread* picture() const { return picture_.get(); }

    void set_look(const win::ShownLook& look);
    void set_cursor(osdrop_cursor_kind kind);
    /// The point its title bar was put under, for a window opened with a grab.
    [[nodiscard]] std::optional<POINT> held_at() const { return held_at_; }
    /// Where the button that moves the window holds it, in thousandths of its width.
    [[nodiscard]] std::uint16_t grab() const { return grab_; }

private:
    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    static ATOM window_class();
    /// The message's result, or nullopt for Windows' own handling.
    std::optional<LRESULT> handle(UINT message, WPARAM wparam, LPARAM lparam);
    std::optional<LRESULT> handle_mouse(UINT message, WPARAM wparam, LPARAM lparam);
    std::optional<LRESULT> handle_keyboard(UINT message, WPARAM wparam, LPARAM lparam);

    [[nodiscard]] bool create(const win::ShownLook& look, std::optional<std::uint16_t> grab);
    /// The window's place while the user moves it, before it gets there.
    void moving(const RECT& frame);
    void set_title(const std::string& title);
    void resized(win::PixelSize client);
    /// The user is done giving the window a size: its owner hears of it.
    void ask_for_size();
    /// Takes the size of the picture, unless the window fills a place Windows gave it.
    void follow_picture();
    void button(std::uint8_t button, bool down, LPARAM lparam);
    void wheel(win::Wheel wheel, LPARAM lparam);
    void key(WPARAM virtual_key, LPARAM lparam, bool down);

    win::ShownWindow id_;
    win::WindowOwnerLink* link_; ///< never null
    std::string app_name_;
    Listener listener_;
    win::WindowView view_;
    win::WindowSizing sizing_;
    HCURSOR cursor_ = nullptr;
    HWND window_ = nullptr;
    bool tracks_leaving_ = false;
    bool in_size_move_ = false; ///< the user drags the window or its edge
    bool moving_ = false;       ///< by its title bar, as reported
    std::uint16_t grab_ = 0;
    std::optional<POINT> held_at_;
    bool following_ = false;     ///< the size changes because the picture's did
    bool follows_later_ = false; ///< the picture's size changed while the user drags
    std::unique_ptr<video::PictureThread> picture_;
};

} // namespace osdrop::engine::shown
