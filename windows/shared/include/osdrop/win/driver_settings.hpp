#pragma once

// The Virtual Display Driver's settings file (vdd_settings.xml). Every device of the driver reads
// it when it starts, Osplay's as well, so Osdrop's file keeps the modes and the GPU it finds there
// and puts its own mode first. What was there is read as untrusted text and written anew: only
// values that pass the checks here go into the file the driver parses.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace osdrop::win::monitor {

/// The driver shows no monitor when its list is too long: 96 modes work, 160 do not (measured
/// with 25.7.23).
inline constexpr std::size_t kMaxModes = 96;

/// The settings for a device that starts with this size at 60 Hz, keeping what `existing` (empty
/// when there is no file) offers.
[[nodiscard]] std::string settings_for(std::uint16_t width, std::uint16_t height,
                                       std::string_view existing);

} // namespace osdrop::win::monitor
