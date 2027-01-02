#pragma once

// Osdrop's virtual monitors as Windows' displays: which one a device shows, and its mode, place and
// scale (DEVPLAN Phase 26). The scale requests are those of Settings › Display, which the Windows
// SDK does not document; from Osplay. For threads that see physical pixels.

#include <osdrop/win/display_layout.hpp>
#include <osdrop/win/screens.hpp>
#include <osdrop/win/window_view.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace osdrop::engine::sharing {

struct StageDisplay {
    std::wstring gdi_name; ///< \\.\DISPLAY5
    win::PixelRect rect;
    std::uint32_t dpi = 96;
};

/// The display of the virtual monitor with this device instance ID (ROOT\OSDROPDISPLAY\0000);
/// nullopt until Windows has added it to the desktop, and once it is gone.
[[nodiscard]] std::optional<StageDisplay> find_stage_display(const std::string& device);

/// The GDI names of every virtual monitor of Osdrop's.
[[nodiscard]] std::vector<std::wstring> stage_display_names();

/// Every display of the desktop, sorted by name.
[[nodiscard]] std::vector<win::ShownDisplay> shown_displays();

/// Moves the displays with these names there in one change, as large as they are, until the next
/// start of Windows or change of the displays at the latest; Windows may put them elsewhere.
void arrange_displays(const std::map<std::wstring, win::PixelRect>& places);

/// Sets its mode and place in one change, until the monitor goes. Windows may move it elsewhere.
[[nodiscard]] bool place_display(const std::wstring& gdi_name, win::PixelSize size,
                                 win::Pixel origin);

/// Sets the largest scale offered that is not above `percent`: that scale, or nullopt when Windows
/// does not take the requests. In effect a moment later.
[[nodiscard]] std::optional<std::uint32_t> scale_display(const std::wstring& gdi_name,
                                                         std::uint32_t percent);

} // namespace osdrop::engine::sharing
