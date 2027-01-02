#pragma once

// The other computer's input in a shared window (DEVPLAN Phase 26). This PC has one cursor and one
// keyboard focus, so they are borrowed: the cursor goes to the window's stage while the other
// computer uses the window, and back to where it was afterwards. Someone who uses this PC's own
// mouse or keyboard meanwhile gets them back at once, and the other computer waits until they
// stop. Portable and unit tested; used from one thread.

#include <osdrop/osdrop.h>
#include <osdrop/win/pointer.hpp>
#include <osdrop/win/screens.hpp>

#include <chrono>
#include <functional>
#include <optional>

namespace osdrop::win {

/// This PC's cursor, and injection through OsdropInput.
class BorrowableInput {
public:
    virtual ~BorrowableInput() = default;
    [[nodiscard]] virtual Pixel cursor() = 0;
    /// Injection starts; false while it cannot: OsdropInput is not there, or another computer
    /// controls this PC.
    [[nodiscard]] virtual bool take() = 0;
    /// At a position on the screen, in 1/16 pixel.
    virtual void inject(const osdrop_input& input) = 0;
    /// Injection ends, and what it holds down is released; then the cursor goes to `cursor`.
    virtual void give_back(std::optional<Pixel> cursor) = 0;
};

class WindowBorrow {
public:
    using Clock = std::chrono::steady_clock;
    /// After someone used this PC's own mouse or keyboard, the other computer waits this long.
    static constexpr std::chrono::milliseconds kLocalInputPause{1000};

    WindowBorrow(BorrowableInput& device, std::function<Clock::time_point()> now);

    /// The other computer's cursor or keyboard is in the window whose picture is at `picture`;
    /// again when the picture moved.
    void begin(const PixelRect& picture);
    /// Input at a position in the picture; nothing while this PC's own user is active.
    void apply(const osdrop_input& input);
    /// Releases everything and gives the cursor back. `keep_cursor` after the cursor came to this
    /// PC by itself, with the window it dragged back.
    void end(bool keep_cursor = false);
    /// Someone used this PC's own mouse or keyboard.
    void used_locally();
    /// Whether this PC's own user is active, and the other computer waits.
    [[nodiscard]] bool paused() const;

private:
    BorrowableInput& device_;
    std::function<Clock::time_point()> now_;
    std::optional<Pixel> home_; ///< where the cursor goes back to, while it is borrowed
    bool taken_ = false;        ///< injection is on
    PixelRect picture_;
    std::optional<Clock::time_point> local_until_;
};

} // namespace osdrop::win
