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

std::int32_t points_of(std::int32_t pixels, std::uint32_t dpi) {
    const std::int64_t scale = std::max<std::int64_t>(dpi, 1);
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(
        ((std::int64_t{pixels} * kStandardDpi) + (scale / 2)) / scale, 1, kLargestSide));
}

PixelSize points_of(PixelSize client, std::uint32_t dpi) {
    return {.width = points_of(client.width, dpi), .height = points_of(client.height, dpi)};
}

} // namespace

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
