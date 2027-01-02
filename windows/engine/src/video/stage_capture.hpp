#pragma once

// The picture of one shared window: Desktop Duplication of its virtual monitor, BGRA → NV12 on the
// GPU and the hardware encoder, on one thread that owns the D3D11 device and the COM objects. From
// Osplay's display stream, without its pointer, and of the part of the monitor the window fills.

#include <osdrop/win/window_sharing.hpp>
#include <osdrop/win/window_view.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <thread>

namespace osdrop::engine::video {

class StageCapture final : public win::WindowPicture {
public:
    /// Called on the capture's thread.
    struct Callbacks {
        std::function<void(std::span<const std::uint8_t> annexb, bool keyframe,
                           std::uint64_t capture_time_us)>
            frame;
        std::function<void()> failed; ///< nothing more follows
        std::function<void(const char* message)> log;
    };

    /// Captures the top left `picture` pixels of the display `gdi_name`; null when it cannot be
    /// captured or this PC has no encoder for it. Returns once the capture runs.
    [[nodiscard]] static std::unique_ptr<win::WindowPicture>
    start(const std::wstring& gdi_name, win::PixelSize picture, Callbacks callbacks);

    /// Ends the capture and waits for its thread; not to be called from a callback.
    ~StageCapture() override;
    StageCapture(const StageCapture&) = delete;
    StageCapture& operator=(const StageCapture&) = delete;
    StageCapture(StageCapture&&) = delete;
    StageCapture& operator=(StageCapture&&) = delete;

    void request_keyframe() override { keyframe_requested_ = true; }

private:
    class Worker;

    StageCapture() = default;

    std::atomic<bool> keyframe_requested_{true};
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

} // namespace osdrop::engine::video
