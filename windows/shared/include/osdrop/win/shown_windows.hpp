#pragma once

// Windows of other computers shown on this PC (DEVPLAN Phase 24; docs/PROTOCOL.md, "Shared
// windows"), between core and the Win32 windows of windows/engine.

#include <osdrop/osdrop.h>

#include <array>
#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace osdrop::win {

/// A window another computer shares; IDs are the owner's own.
struct ShownWindow {
    std::array<std::uint8_t, OSDROP_DEVICE_ID_SIZE> owner{};
    std::uint32_t id = 0;
    auto operator<=>(const ShownWindow&) const = default;
};

struct ShownLook {
    std::uint32_t pixel_width = 0;
    std::uint32_t pixel_height = 0;
    std::uint32_t scale_percent = 100; ///< pixels per point, times 100
    std::string title;                 ///< UTF-8, may be empty
};

/// Shows the windows. Called on core's thread: it must return quickly and not call the link.
class WindowPresenter {
public:
    virtual ~WindowPresenter() = default;
    /// `grab`: the window was dragged here and goes under the cursor, held there in thousandths of
    /// its width from the left; the presenter answers with WindowOwnerLink::window_placed().
    virtual void opened(const ShownWindow& window, const ShownLook& look,
                        const std::string& app_name, std::optional<std::uint16_t> grab) = 0;
    virtual void updated(const ShownWindow& window, const ShownLook& look) = 0;
    virtual void closed(const ShownWindow& window) = 0;
    /// The cursor carried the window, whose move was reported, back to its owner: end the move,
    /// releasing the left button, and return the window as dragged.
    virtual void taken(const ShownWindow& window) = 0;
    virtual void cursor(const ShownWindow& window, osdrop_cursor_kind kind) = 0;
    /// The next H.264 access unit (Annex B); valid during the call only.
    virtual void frame(const ShownWindow& window, std::span<const std::uint8_t> annexb,
                       bool keyframe) = 0;
};

/// What goes back to the computers the windows belong to. From any thread except inside a
/// WindowPresenter call; a window that is gone meanwhile is ignored.
class WindowOwnerLink {
public:
    virtual ~WindowOwnerLink() = default;
    /// `grab`: for OSDROP_WINDOW_DRAGGED, where the user holds the window, in thousandths of its
    /// width from the left; otherwise 0.
    virtual void return_window(const ShownWindow& window, osdrop_window_return_reason reason,
                               std::uint16_t grab) = 0;
    /// The user moves the window by its title bar, and no longer does.
    virtual void window_drag_started(const ShownWindow& window) = 0;
    virtual void window_drag_stopped() = 0;
    /// A window that was dragged here is in place, its title bar under this point (1/16 pixel).
    /// True when the caller presses the left button there for this PC's own hand, which still
    /// holds it; another computer's press is injected by itself.
    [[nodiscard]] virtual bool window_placed(std::int32_t x, std::int32_t y) = 0;
    virtual void request_window_keyframe(const ShownWindow& window) = 0;
    virtual void set_window_presence(const ShownWindow& window,
                                     const osdrop_window_presence& presence) = 0;
    /// The user gave the window this size, in points of its owner; core's answer is updated().
    virtual void resize_window(const ShownWindow& window, std::uint16_t width,
                               std::uint16_t height) = 0;
    virtual void window_input(const ShownWindow& window, const osdrop_input& input) = 0;
};

} // namespace osdrop::win
