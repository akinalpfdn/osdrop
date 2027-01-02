#pragma once

// Stages for shared windows on Osdrop's virtual monitors, which OsdropService starts (DEVPLAN
// Phase 26). A monitor offers the sizes it started with, so a stage of another size is another
// monitor; the old one goes once the window has left it.

#include <osdrop/sys/monitor_client.hpp>
#include <osdrop/win/display_layout.hpp>
#include <osdrop/win/window_sharing.hpp>

#include <functional>
#include <memory>

namespace osdrop::engine::sharing {

class MonitorStaging {
public:
    using Log = std::function<void(const char* message)>;

    explicit MonitorStaging(Log log) : log_(std::move(log)) {}

    /// Starts a monitor, sets it up and waits until the desktop has it; null when it cannot. Takes
    /// about a second, and some seconds the first time.
    [[nodiscard]] std::unique_ptr<win::WindowStage> make(const win::StageSize& size);

private:
    Log log_;
    /// Held by the stages: with the last one the connection goes, and every monitor with it.
    std::weak_ptr<sys::MonitorClient> client_;
    std::shared_ptr<win::DisplayLayout> layout_ = std::make_shared<win::DisplayLayout>();
};

} // namespace osdrop::engine::sharing
