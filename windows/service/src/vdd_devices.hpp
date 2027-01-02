#pragma once

// Osdrop's devices of the signed Virtual Display Driver, through SetupAPI (DEVPLAN Phase 26). They
// carry the driver's second hardware ID, which Osplay does not look for, and an enumerator name of
// their own (ROOT\OSDROPDISPLAY\nnnn). A device's monitor is there while the device runs; a stopped
// one is disabled, which lasts across reboots. Each runs in a driver host process of its own: the
// driver keeps its modes in a list all devices of one process share and never clears.

#include <osdrop/sys/file_log.hpp>
#include <osdrop/win/monitor_keeper.hpp>

#include <array>
#include <string>
#include <vector>

namespace osdrop::service {

class VddDevices final : public win::monitor::MonitorDevices {
public:
    /// Takes over the devices an earlier run of the service left.
    explicit VddDevices(sys::FileLog& log);

    [[nodiscard]] win::monitor::Result prepare(std::size_t index) override;
    [[nodiscard]] bool start(std::size_t index) override;
    [[nodiscard]] bool stop(std::size_t index) override;
    [[nodiscard]] bool is_running(std::size_t index) override;
    [[nodiscard]] std::string instance(std::size_t index) override;

private:
    [[nodiscard]] win::monitor::Result add_device(std::size_t index);

    sys::FileLog& log_;
    /// Instance IDs; a device keeps its number while the service runs.
    std::array<std::wstring, win::monitor::kMaxMonitors> instances_;
};

/// Removes every device of Osdrop's, for the uninstaller; false when one stayed.
[[nodiscard]] bool remove_vdd_devices();

} // namespace osdrop::service
