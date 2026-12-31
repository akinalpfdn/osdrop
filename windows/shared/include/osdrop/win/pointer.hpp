#pragma once

// Positions and click settings of this PC's mouse, for everything that turns its events into input.

#include <chrono>
#include <cstdint>

namespace osdrop::win {

struct Pixel {
    std::int32_t x = 0;
    std::int32_t y = 0;
    bool operator==(const Pixel&) const = default;
};

/// GetDoubleClickTime and SM_CXDOUBLECLK, SM_CYDOUBLECLK: a press continues a double click within
/// the interval and the rectangle centred on the previous press.
struct ClickSettings {
    std::chrono::milliseconds interval{500};
    std::int32_t width = 4;
    std::int32_t height = 4;
};

} // namespace osdrop::win
