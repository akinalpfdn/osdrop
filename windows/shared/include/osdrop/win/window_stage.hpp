#pragma once

// The virtual monitor ("stage") a window of this PC goes to while another computer shows it: how
// large it is, where it stands, and where the other computer's input lands on it (DEVPLAN Phase
// 26). Physical pixels in virtual screen coordinates. Portable and unit tested; the engine makes
// the monitor and moves the window.

#include <osdrop/win/pointer.hpp>
#include <osdrop/win/screens.hpp>
#include <osdrop/win/window_view.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace osdrop::win {

/// The largest picture hardware H.264 encoders and decoders take on both platforms (level 5.2).
inline constexpr PixelSize kLargestPicture{.width = 4096, .height = 2304};
/// Below this, in points, Windows does not offer a monitor 200% (measured: 1280x960 pixels get at
/// most 150%, 2000x1400 get 225%); smaller windows are made this large.
inline constexpr PixelSize kSmallestStage{.width = 800, .height = 640};
/// Windows may put a taskbar on every monitor, and does so up to a second after one appears. The
/// stage is this much higher, in points, than the picture, which leaves the taskbar out.
inline constexpr std::int32_t kTaskbarHeight = 48;

struct StageSize {
    /// What the window fills and the other computer shows; even sides.
    PixelSize picture;
    std::uint32_t scale_percent = 100;

    [[nodiscard]] PixelSize monitor() const;
    bool operator==(const StageSize&) const = default;
};

/// The stage for a window of this many points: at 200%, so it is sharp on a Retina display, or the
/// largest smaller scale at which the encoder takes the picture.
/// `most_percent`: the largest scale Windows offers for the monitor.
[[nodiscard]] StageSize stage_for_points(PixelSize points, std::uint32_t most_percent = 200);
/// The stage for a window that has this size in pixels on a monitor of `dpi`.
[[nodiscard]] StageSize stage_for_window(PixelSize window, std::uint32_t dpi);

/// Top left corners to try for a monitor of `size`, diagonally off a corner of the desktop that
/// `monitors` make (other stages among them), the best first: there it touches the others in one
/// point only, so the user's cursor does not wander onto a monitor nobody sees, and the desktop's
/// edges stay free for crossing. Windows keeps to the left corners and may move a monitor put at a
/// right one.
[[nodiscard]] std::vector<Pixel> stage_places(PixelSize size, std::span<const PixelRect> monitors);
/// Whether a monitor shares no edge, and no area, with the others.
[[nodiscard]] bool stands_apart(const PixelRect& monitor, std::span<const PixelRect> others);
/// Whether a monitor shares no row and no column of pixels with the others. Windows closes the gap
/// between two that do, and so moves one of them (measured); it leaves this one where it is.
[[nodiscard]] bool stands_clear(const PixelRect& monitor, std::span<const PixelRect> others);

/// Where a position in the picture (1/16 pixel) is on the screen; never outside `picture`, where
/// the cursor would go to the taskbar or to another monitor.
[[nodiscard]] Pixel stage_point(std::int32_t x, std::int32_t y, const PixelRect& picture);

/// Where a window goes back to: `original`, or the middle of the first monitor (the main one), no
/// larger than it, when no monitor shows any of `original` any more.
[[nodiscard]] PixelRect place_back(const PixelRect& original, std::span<const PixelRect> monitors);

} // namespace osdrop::win
