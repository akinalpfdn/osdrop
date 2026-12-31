#pragma once

// Keeps the window of another computer's window as large as that window is there. The user's new
// size goes to the owner in the owner's points; the owner's app may take another one, which the
// window here then follows. Portable and unit tested; the Win32 window passes its sizes in.

#include <osdrop/win/window_view.hpp>

#include <cstdint>
#include <optional>

namespace osdrop::win {

/// How far from a window's left edge, in pixels, its title bar goes under the cursor: at `grab`
/// thousandths of its width, but beside the window's icon and its buttons, where a press does
/// something else.
[[nodiscard]] std::int32_t held_at(std::int32_t width, std::uint16_t grab, std::uint32_t dpi);
/// The other way round, for a window held `offset` pixels from its left edge.
[[nodiscard]] std::uint16_t grab_of(std::int32_t offset, std::int32_t width);

class WindowSizing {
public:
    WindowSizing(PixelSize picture, std::uint32_t scale_percent)
        : picture_(picture), scale_percent_(scale_percent) {}

    /// The window has this client area on purpose of this program: as opened, or as the owner said.
    void settled(PixelSize client, std::uint32_t dpi);
    /// The user gave the window this client area: the size to ask the owner for, in its points, or
    /// nullopt when it means no other one (also for a minimised window, or one on a monitor of
    /// another scale).
    [[nodiscard]] std::optional<PixelSize> resized(PixelSize client, std::uint32_t dpi);
    /// The owner told the window's look: whether the window should take its size, because the
    /// picture has another one or this answers a size asked for.
    [[nodiscard]] bool follows(PixelSize picture, std::uint32_t scale_percent);
    /// The client area that shows the picture as large as on its own computer.
    [[nodiscard]] PixelSize client(std::uint32_t dpi, PixelSize available) const;

private:
    PixelSize picture_;
    std::uint32_t scale_percent_;
    bool asked_ = false;
    PixelSize points_; ///< what the client area means in points, as last settled or asked for
};

} // namespace osdrop::win
