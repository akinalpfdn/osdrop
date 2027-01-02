#pragma once

// Windows of this PC shown on other computers (DEVPLAN Phase 26; docs/PROTOCOL.md, "Shared
// windows"), between core and the code that moves, captures and steers them.

#include <osdrop/osdrop.h>
#include <osdrop/win/expected.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace osdrop::win {

/// UTF-8 bytes of a title that may travel.
inline constexpr std::size_t kMaxTitleBytes = 255;

using ViewerId = std::array<std::uint8_t, OSDROP_DEVICE_ID_SIZE>;

struct SharedLook {
    std::uint16_t pixel_width = 0; ///< the encoded picture: even, 2 to 8192
    std::uint16_t pixel_height = 0;
    std::uint16_t scale_percent = 100; ///< pixels per point, times 100
    std::string title;                 ///< UTF-8; cleaned and cut for the wire as it is sent
    bool operator==(const SharedLook&) const = default;
};

/// Hears what happens to the windows this PC shares, by their ID. Called on core's thread: it must
/// return quickly and not call the link.
class WindowSharer {
public:
    virtual ~WindowSharer() = default;
    /// The window came back: put it on this PC's own screen again. `reason` is an
    /// osdrop_window_return_reason, or 0 when the other computer went away; `grab` is where the
    /// user holds a DRAGGED window, in thousandths of its width from the left.
    virtual void returned(std::uint32_t id, std::uint8_t reason, std::uint16_t grab) = 0;
    /// Encode the current picture as a keyframe, also when it did not change.
    virtual void keyframe_needed(std::uint32_t id) = 0;
    /// Whether the other computer's cursor is over the picture, and its keyboard in the window.
    virtual void presence(std::uint32_t id, bool hovered, bool keyboard) = 0;
    /// Input for the window, at 1/16 pixel of its picture. Core releases whatever went down.
    virtual void input(std::uint32_t id, const osdrop_input& input) = 0;
    /// The other computer's user wants this size for the whole picture, in points.
    virtual void resize(std::uint32_t id, std::uint16_t width, std::uint16_t height) = 0;
};

/// What goes to the computers that show the windows. From any thread except inside a WindowSharer
/// call; a window that ended meanwhile is ignored.
class WindowViewerLink {
public:
    virtual ~WindowViewerLink() = default;
    /// The window's ID. Fails as osdrop_mesh_share_window does: UNSUPPORTED_VERSION when the other
    /// Osdrop is too old, NOT_PERMITTED when it does not take this PC's windows, INVALID_STATE when
    /// it is not connected, PEER_BUSY when this PC shares as many as it can. `grab`: where the user
    /// holds a window dragged there, in thousandths of its width from the left.
    [[nodiscard]] virtual Expected<std::uint32_t, osdrop_result>
    share_window(const ViewerId& viewer, const SharedLook& look, const std::string& app_name,
                 std::optional<std::uint16_t> grab) = 0;
    virtual void update_window(std::uint32_t id, const SharedLook& look) = 0;
    /// The next H.264 access unit (Annex B), a keyframe with its SPS and PPS; copied, never waits.
    virtual void send_window_frame(std::uint32_t id, std::span<const std::uint8_t> annexb,
                                   bool keyframe, std::uint64_t capture_time_us) = 0;
    virtual void close_window(std::uint32_t id, osdrop_window_close_reason reason) = 0;
    /// The cursor the app shows over the window.
    virtual void set_window_cursor(std::uint32_t id, osdrop_cursor_kind kind) = 0;
};

} // namespace osdrop::win
