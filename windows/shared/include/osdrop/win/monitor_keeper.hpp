#pragma once

// What OsdropService does with its client's requests for virtual monitors (DEVPLAN Phase 26). A
// monitor lives only as long as the client that asked for it: whatever ends the client, its
// monitors go, and one that Windows does not let go yet is tried again until it is gone. Portable,
// so the rules are tested on every host; the service supplies the devices and the settings file.

#include <osdrop/win/monitor_protocol.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace osdrop::win::monitor {

/// Osdrop's devices of the Virtual Display Driver, by number below kMaxMonitors. A device's
/// monitor is there while the device runs.
class MonitorDevices {
public:
    virtual ~MonitorDevices() = default;
    /// Makes sure the device exists, stopped; Ok, DriverMissing or DeviceFailed.
    [[nodiscard]] virtual Result prepare(std::size_t index) = 0;
    /// Starts it; it has read the settings file when this returns.
    [[nodiscard]] virtual bool start(std::size_t index) = 0;
    /// False when it still runs: Windows refuses while something holds its monitor.
    [[nodiscard]] virtual bool stop(std::size_t index) = 0;
    [[nodiscard]] virtual bool is_running(std::size_t index) = 0;
    [[nodiscard]] virtual std::string instance(std::size_t index) = 0;
};

/// The settings file every device of the driver reads, Osplay's included.
class DriverSettingsFile {
public:
    virtual ~DriverSettingsFile() = default;
    /// Empty when there is no file; nullopt when what is there cannot be trusted or read.
    [[nodiscard]] virtual std::optional<std::string> read() = 0;
    [[nodiscard]] virtual bool write(const std::string& contents) = 0;
    virtual void remove() = 0;
};

class MonitorKeeper {
public:
    MonitorKeeper(MonitorDevices& devices, DriverSettingsFile& settings)
        : devices_(devices), settings_(settings) {}

    /// Carries out an encoded request and encodes the reply.
    [[nodiscard]] Bytes handle(std::span<const std::uint8_t> message);
    [[nodiscard]] Reply handle(const Request& request);

    /// Every monitor goes: the client went, the service starts after a crash, or it stops.
    void release_all();
    /// Tries again to stop the monitors that did not go; true when none is left.
    bool tidy();

private:
    enum class Slot : std::uint8_t { Free, InUse, Leaving };

    Reply start(const Start& request);
    Reply stop(const Stop& request);
    /// Starts the device with the settings it needs, and puts the file back as it was.
    [[nodiscard]] Result start_with_settings(std::size_t index, const Start& request);

    MonitorDevices& devices_;
    DriverSettingsFile& settings_;
    std::array<Slot, kMaxMonitors> slots_{};
};

} // namespace osdrop::win::monitor
