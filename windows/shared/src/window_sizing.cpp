#include <osdrop/win/window_sizing.hpp>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace osdrop::win {
namespace {

constexpr std::int64_t kStandardDpi = 96;
constexpr std::int32_t kLargestSide = 8192; // the protocol's limit
/// Sizes this close are the same: owners round to even points, and scaled pixels to whole ones.
constexpr std::int32_t kTolerance = 1;
constexpr std::int64_t kGrabWhole = 1000;
/// What a title bar holds at its left end, and at its right end, with some room.
constexpr std::int64_t kIconPoints = 48;
constexpr std::int64_t kButtonsPoints = 160;

std::int32_t points_of(std::int32_t pixels, std::uint32_t dpi) {
    const std::int64_t scale = std::max<std::int64_t>(dpi, 1);
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(
        ((std::int64_t{pixels} * kStandardDpi) + (scale / 2)) / scale, 1, kLargestSide));
}

PixelSize points_of(PixelSize client, std::uint32_t dpi) {
    return {.width = points_of(client.width, dpi), .height = points_of(client.height, dpi)};
}

} // namespace

std::int32_t held_at(std::int32_t width, std::uint16_t grab, std::uint32_t dpi) {
    const auto scaled = [dpi](std::int64_t points) {
        return static_cast<std::int32_t>(points * dpi / kStandardDpi);
    };
    const std::int32_t least = scaled(kIconPoints);
    const std::int32_t most = std::max(least, width - scaled(kButtonsPoints));
    const auto wanted = static_cast<std::int32_t>(std::int64_t{width} * grab / kGrabWhole);
    return std::clamp(wanted, least, most);
}

std::uint16_t grab_of(std::int32_t offset, std::int32_t width) {
    if (width <= 0) {
        return 0;
    }
    return static_cast<std::uint16_t>(
        std::clamp<std::int64_t>(std::int64_t{offset} * kGrabWhole / width, 0, kGrabWhole));
}

void WindowSizing::settled(PixelSize client, std::uint32_t dpi) {
    points_ = points_of(client, dpi);
}

std::optional<PixelSize> WindowSizing::resized(PixelSize client, std::uint32_t dpi) {
    if (client.width <= 0 || client.height <= 0) {
        return std::nullopt;
    }
    const PixelSize wanted = points_of(client, dpi);
    if (std::abs(wanted.width - points_.width) <= kTolerance &&
        std::abs(wanted.height - points_.height) <= kTolerance) {
        return std::nullopt;
    }
    points_ = wanted;
    asked_ = true;
    return wanted;
}

bool WindowSizing::follows(PixelSize picture, std::uint32_t scale_percent) {
    const bool changed =
        std::exchange(asked_, false) || picture != picture_ || scale_percent != scale_percent_;
    picture_ = picture;
    scale_percent_ = scale_percent;
    return changed;
}

PixelSize WindowSizing::client(std::uint32_t dpi, PixelSize available) const {
    return initial_client(picture_, scale_percent_, dpi, available);
}

} // namespace osdrop::win
