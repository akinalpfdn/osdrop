#pragma once

// A window of another computer in a window of this PC: where its picture goes in the client area,
// and the window's messages as input for the picture (docs/PROTOCOL.md, 0x66-0x69). Positions are
// client pixels in, 1/16 pixel of the picture out. Portable and unit tested; the Win32 window only
// passes its messages in.

#include <osdrop/osdrop.h>
#include <osdrop/win/key_codes.hpp>
#include <osdrop/win/pointer.hpp>
#include <osdrop/win/wheel.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>

namespace osdrop::win {

struct PixelSize {
    std::int32_t width = 0;
    std::int32_t height = 0;
    bool operator==(const PixelSize&) const = default;
};

/// A rectangle in client pixels, right and bottom exclusive.
struct ViewRect {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
    bool operator==(const ViewRect&) const = default;
};

/// The largest rectangle with the picture's aspect ratio centred in the client area; empty for an
/// empty picture or area.
[[nodiscard]] ViewRect fit_picture(PixelSize picture, PixelSize client);

/// The client area that shows a picture as large as on its own computer: as many of this PC's
/// points as it has there, at `dpi`, and made smaller, keeping its shape, to fit in `available`.
[[nodiscard]] PixelSize initial_client(PixelSize picture, std::uint32_t scale_percent,
                                       std::uint32_t dpi, PixelSize available);

class WindowView {
public:
    using Clock = std::chrono::steady_clock;
    struct Sink {
        std::function<void(const osdrop_window_presence&)> presence;
        std::function<void(const osdrop_input&)> input;
    };

    WindowView(PixelSize picture, ClickSettings clicks, Sink sink);

    void set_picture(PixelSize picture) { picture_ = picture; }
    void set_client(PixelSize client) { client_ = client; }

    void mouse_moved(Pixel at);
    /// The cursor left the window; while a button is held the window keeps getting its moves.
    void mouse_left();
    /// `button`: 0 left, 1 right, 2 middle, 3 back, 4 forward.
    void button(std::uint8_t button, bool down, Pixel at, Clock::time_point now);
    /// Something else took the mouse: what is held comes up where the cursor was last seen.
    void release_buttons();
    void wheel(Wheel wheel, Pixel at);
    /// The window got the keyboard, with these modifiers held (bits 0 to 7 for HID usages 0xE0 to
    /// 0xE7) and Caps Lock on or off.
    void focused(std::uint8_t modifiers, bool caps_lock);
    void unfocused();
    void key(ScanCode scan, bool down);
    void caps_lock(bool on);
    /// Whether a button pressed in the picture is held: the window then captures the mouse.
    [[nodiscard]] bool holds_buttons() const { return !buttons_.empty(); }
    /// Whether the cursor is over the picture, and shows as the other computer says.
    [[nodiscard]] bool hovered() const { return over_picture_ || holds_buttons(); }

private:
    struct LastPress {
        std::uint8_t button = 0;
        Pixel at;
        Clock::time_point time;
        std::uint8_t count = 0;
    };

    [[nodiscard]] bool in_picture(Pixel at) const;
    /// `at` in 1/16 pixel of the picture, into the input's position.
    void place(osdrop_input& input, Pixel at) const;
    void move_to(Pixel at, bool send_motion);
    void report(std::uint8_t modifiers = 0);

    PixelSize picture_;
    PixelSize client_;
    ClickSettings clicks_;
    Sink sink_;
    bool over_picture_ = false;
    bool keyboard_ = false;
    bool caps_lock_ = false;
    std::optional<osdrop_window_presence> reported_;
    std::set<std::uint8_t> buttons_; ///< held, pressed in the picture
    std::set<ScanCode> keys_;        ///< held, pressed while the window had the keyboard
    std::optional<LastPress> last_press_;
    Pixel last_at_;
};

} // namespace osdrop::win
