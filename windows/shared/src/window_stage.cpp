#include <osdrop/win/window_stage.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace osdrop::win {
namespace {

constexpr std::int32_t kUnit = 16; // positions are 1/16 pixel
constexpr std::int64_t kBaseDpi = 96;
/// The scales Windows offers up to the one a Retina display has.
constexpr std::array<std::int32_t, 5> kScales{200, 175, 150, 125, 100};

constexpr std::int32_t scaled(std::int32_t points, std::uint32_t percent) {
    return static_cast<std::int32_t>(((std::int64_t{points} * percent) + 99) / 100);
}

/// Encoders need even sides.
constexpr std::int32_t even(std::int32_t length) {
    return length + (length & 1);
}

constexpr bool overlaps(std::int32_t from, std::int32_t to, std::int32_t other_from,
                        std::int32_t other_to) {
    return from < other_to && to > other_from;
}

constexpr bool touches(std::int32_t from, std::int32_t to, std::int32_t other_from,
                       std::int32_t other_to) {
    return from <= other_to && to >= other_from;
}

/// The outermost monitor on that side: nothing lies beyond its edge. Of several with the same
/// edge, the one furthest towards the corner.
PixelRect outermost_monitor(std::span<const PixelRect> monitors, bool right, bool bottom) {
    return *std::ranges::max_element(monitors, {}, [&](const PixelRect& monitor) {
        return std::pair(right ? monitor.right : -monitor.left,
                         bottom ? monitor.bottom : -monitor.top);
    });
}

} // namespace

PixelSize StageSize::monitor() const {
    return {.width = picture.width,
            .height = picture.height + even(scaled(kTaskbarHeight, scale_percent))};
}

StageSize stage_for_points(PixelSize points, std::uint32_t most_percent) {
    const std::int32_t width =
        std::clamp(points.width, kSmallestStage.width, kLargestPicture.width);
    const std::int32_t height =
        std::clamp(points.height, kSmallestStage.height, kLargestPicture.height);
    StageSize size;
    for (const std::int32_t scale : kScales) { // the last always fits
        const auto percent = static_cast<std::uint32_t>(scale);
        if (percent > most_percent && scale != kScales.back()) {
            continue;
        }
        size = {.picture = {.width = even(scaled(width, percent)),
                            .height = even(scaled(height, percent))},
                .scale_percent = percent};
        if (size.picture.width <= kLargestPicture.width &&
            size.picture.height <= kLargestPicture.height) {
            break;
        }
    }
    return size;
}

StageSize stage_for_window(PixelSize window, std::uint32_t dpi) {
    const auto points = [dpi](std::int32_t pixels) {
        const std::int64_t per_inch = dpi == 0 ? kBaseDpi : std::int64_t{dpi};
        return static_cast<std::int32_t>(((pixels * kBaseDpi) + per_inch - 1) / per_inch);
    };
    return stage_for_points({.width = points(window.width), .height = points(window.height)});
}

std::vector<Pixel> stage_places(PixelSize size, std::span<const PixelRect> monitors) {
    std::vector<Pixel> places;
    if (monitors.empty()) {
        return places;
    }
    for (const bool right : {false, true}) {
        for (const bool bottom : {true, false}) {
            const PixelRect outermost = outermost_monitor(monitors, right, bottom);
            places.push_back({.x = right ? outermost.right : outermost.left - size.width,
                              .y = bottom ? outermost.bottom : outermost.top - size.height});
        }
    }
    return places;
}

bool stands_apart(const PixelRect& monitor, std::span<const PixelRect> others) {
    return std::ranges::none_of(others, [&](const PixelRect& other) {
        const bool beside = overlaps(monitor.top, monitor.bottom, other.top, other.bottom) &&
                            touches(monitor.left, monitor.right, other.left, other.right);
        const bool above = overlaps(monitor.left, monitor.right, other.left, other.right) &&
                           touches(monitor.top, monitor.bottom, other.top, other.bottom);
        return beside || above;
    });
}

bool stands_clear(const PixelRect& monitor, std::span<const PixelRect> others) {
    return std::ranges::none_of(others, [&](const PixelRect& other) {
        return overlaps(monitor.left, monitor.right, other.left, other.right) ||
               overlaps(monitor.top, monitor.bottom, other.top, other.bottom);
    });
}

Pixel stage_point(std::int32_t x, std::int32_t y, const PixelRect& picture) {
    const auto place = [](std::int32_t sixteenths, std::int32_t from, std::int32_t to) {
        const std::int64_t at = std::int64_t{from} + (sixteenths / kUnit);
        return static_cast<std::int32_t>(
            std::clamp(at, std::int64_t{from}, std::max(std::int64_t{from}, std::int64_t{to} - 1)));
    };
    return {.x = place(x, picture.left, picture.right), .y = place(y, picture.top, picture.bottom)};
}

PixelRect place_back(const PixelRect& original, std::span<const PixelRect> monitors) {
    const auto shows = [&](const PixelRect& monitor) {
        return overlaps(original.left, original.right, monitor.left, monitor.right) &&
               overlaps(original.top, original.bottom, monitor.top, monitor.bottom);
    };
    if (monitors.empty() || std::ranges::any_of(monitors, shows)) {
        return original;
    }
    const PixelRect& main = monitors.front();
    const std::int32_t width = std::min(original.right - original.left, main.right - main.left);
    const std::int32_t height = std::min(original.bottom - original.top, main.bottom - main.top);
    const std::int32_t left = main.left + ((main.right - main.left - width) / 2);
    const std::int32_t top = main.top + ((main.bottom - main.top - height) / 2);
    return {.left = left, .top = top, .right = left + width, .bottom = top + height};
}

} // namespace osdrop::win
