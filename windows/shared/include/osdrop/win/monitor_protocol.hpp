#pragma once

// The pipe between Osdrop (the engine, or the developer tool) and OsdropService, which starts and
// stops Osdrop's virtual monitors (DEVPLAN Phase 26; docs/ARCHITECTURE.md, "Virtual monitors"). A
// message-mode pipe carries one message per pipe message, little-endian: magic u32, version u16,
// type u16, body length u32, body. Every request gets one reply, in order.

#include <osdrop/win/expected.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace osdrop::win::monitor {

inline constexpr std::uint32_t kMagic = 0x4D50'444F; // "ODPM" as little-endian bytes
inline constexpr std::uint16_t kVersion = 1;
inline constexpr std::size_t kHeaderSize = 12;
inline constexpr std::size_t kMaxMessageSize = 256;
inline constexpr const wchar_t* kPipeName = L"\\\\.\\pipe\\com.akinalpfdn.osdrop.monitors";

/// Monitors of one client at a time: one for each window a computer may share, and one more, so a
/// window can move to a monitor of another size before its old one goes.
inline constexpr std::size_t kMaxMonitors = 5;
inline constexpr std::uint16_t kMinWidth = 640;
inline constexpr std::uint16_t kMinHeight = 480;
inline constexpr std::uint16_t kMaxPixels = 8192;
inline constexpr std::size_t kMaxDeviceLength = 200; // Windows' own limit for instance IDs

/// A monitor that offers this size, in pixels.
struct Start {
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    bool operator==(const Start&) const = default;
};
struct Stop {
    std::uint8_t monitor = 0; ///< as Started named it
    bool operator==(const Stop&) const = default;
};
using Request = std::variant<Start, Stop>;

enum class Result : std::uint8_t {
    Ok = 0,
    Malformed = 1,          ///< the request could not be decoded, or a value is out of range
    UnsupportedVersion = 2, ///< another version of the protocol
    DriverMissing = 3,      ///< Windows has no Virtual Display Driver to install
    NoMonitorLeft = 4,      ///< kMaxMonitors are in use
    SettingsFailed = 5,     ///< the driver's settings file could not be written
    DeviceFailed = 6,       ///< the device did not start, or did not stop yet
    NotStarted = 7,         ///< Stop for a monitor this client does not have
};

/// `monitor` and `device` name the monitor that was started; 0 and empty in every other reply.
struct Reply {
    Result result = Result::Ok;
    std::uint8_t monitor = 0;
    /// The device's instance ID (ROOT\OSDROPDISPLAY\0000), by which its display is found.
    std::string device;
    bool operator==(const Reply&) const = default;
};

enum class DecodeError : std::uint8_t {
    Truncated,
    BadMagic,
    UnsupportedVersion,
    UnknownType,
    LengthMismatch,
    ValueOutOfRange,
};

using Bytes = std::vector<std::uint8_t>;

[[nodiscard]] Bytes encode(const Request& request);
/// A device name that is too long is cut to kMaxDeviceLength.
[[nodiscard]] Bytes encode(const Reply& reply);
[[nodiscard]] Expected<Request, DecodeError> decode_request(std::span<const std::uint8_t> message);
[[nodiscard]] Expected<Reply, DecodeError> decode_reply(std::span<const std::uint8_t> message);

} // namespace osdrop::win::monitor
