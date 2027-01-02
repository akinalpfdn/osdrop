#include "sharing/monitor_staging.hpp"

#include "sharing/backdrop.hpp"
#include "sharing/stage_display.hpp"

#include <osdrop/win/window_stage.hpp>

#include <windows.h>

#include <chrono>
#include <optional>
#include <string>
#include <utility>

namespace osdrop::engine::sharing {
namespace {

namespace protocol = win::monitor;
using Clock = std::chrono::steady_clock;
using Log = MonitorStaging::Log;

constexpr auto kArrivalTimeout = std::chrono::seconds(5);
constexpr auto kScaleTimeout = std::chrono::seconds(1); // measured: 75 to 105 ms
constexpr DWORD kPollMilliseconds = 15;
constexpr std::uint32_t kBaseDpi = 96;

win::PixelSize size_of(const win::PixelRect& rect) {
    return {.width = rect.right - rect.left, .height = rect.bottom - rect.top};
}

std::uint32_t percent_of(std::uint32_t dpi) {
    return dpi * 100 / kBaseDpi;
}

/// The same points at the scale Windows offers.
win::StageSize at_scale(const win::StageSize& size, std::uint32_t percent) {
    const auto points = [&](std::int32_t pixels) {
        return pixels * 100 / static_cast<std::int32_t>(size.scale_percent);
    };
    return win::stage_for_points(
        {.width = points(size.picture.width), .height = points(size.picture.height)}, percent);
}

/// Puts every display where it belongs; done when it is, or when Windows does not follow.
void settle(win::DisplayLayout& layout) {
    constexpr int kTries = 3;
    for (int i = 0; i < kTries; ++i) {
        const auto displays = shown_displays();
        const auto places = layout.moves(displays, Clock::now());
        if (places.empty()) {
            return;
        }
        for (const win::ShownDisplay& display : displays) {
            const auto place = places.find(display.name);
            if (display.stage && place != places.end() &&
                size_of(place->second) != size_of(display.rect)) {
                // Together with the move it would be one Windows may refuse as a whole.
                static_cast<void>(place_display(display.name, size_of(place->second),
                                                {.x = place->second.left, .y = place->second.top}));
            }
        }
        arrange_displays(places);
        layout.tried(shown_displays());
    }
}

/// While it lives, Windows moves displays because a monitor comes or goes.
class Rearranging {
public:
    explicit Rearranging(win::DisplayLayout& layout) : layout_(layout) {
        layout_.changing(shown_displays(), Clock::now());
    }
    ~Rearranging() { layout_.changed(Clock::now()); }
    Rearranging(const Rearranging&) = delete;
    Rearranging& operator=(const Rearranging&) = delete;
    Rearranging(Rearranging&&) = delete;
    Rearranging& operator=(Rearranging&&) = delete;

private:
    win::DisplayLayout& layout_;
};

/// One monitor of the service's; stopped with this object.
class Monitor {
public:
    Monitor(std::shared_ptr<sys::MonitorClient> client, std::shared_ptr<win::DisplayLayout> layout,
            std::uint8_t number, std::string device)
        : client_(std::move(client)), layout_(std::move(layout)), number_(number),
          device_(std::move(device)) {}
    ~Monitor() {
        {
            const Rearranging change(*layout_);
            layout_->remove(name_);
            // A monitor that does not stop goes with the connection.
            static_cast<void>(client_->ask(protocol::Stop{.monitor = number_}));
        }
        settle(*layout_);
    }
    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;
    Monitor(Monitor&&) = delete;
    Monitor& operator=(Monitor&&) = delete;

    [[nodiscard]] std::optional<StageDisplay> display() const {
        return find_stage_display(device_);
    }

    /// Its place among the displays, under the name Windows gives it now.
    [[nodiscard]] win::Pixel place(const std::wstring& name, win::PixelSize size) {
        if (name != name_) {
            layout_->remove(name_);
            name_ = name;
        }
        return layout_->add(name, size);
    }

private:
    std::shared_ptr<sys::MonitorClient> client_;
    std::shared_ptr<win::DisplayLayout> layout_;
    std::uint8_t number_;
    std::string device_;
    std::wstring name_;
};

std::optional<StageDisplay> arrival(const Monitor& monitor) {
    const auto deadline = Clock::now() + kArrivalTimeout;
    while (true) {
        auto display = monitor.display();
        if (display || Clock::now() >= deadline) {
            return display;
        }
        Sleep(kPollMilliseconds);
    }
}

/// Gives the display its mode, a place off a corner of the desktop, and its scale, and puts the
/// others back that Windows moved for it. The scale in effect; nullopt when it does not take the
/// mode.
std::optional<std::uint32_t> set_up(Monitor& monitor, win::DisplayLayout& layout,
                                    StageDisplay& display, const win::StageSize& size,
                                    const Log& log) {
    const win::PixelSize wanted = size.monitor();
    const win::Pixel place = monitor.place(display.gdi_name, wanted);
    const bool placed = place_display(display.gdi_name, wanted, place);
    settle(layout);
    const auto now = monitor.display();
    if (!now) {
        return std::nullopt;
    }
    display = *now;
    if (!placed || size_of(display.rect) != wanted) {
        log("A shared window's monitor did not take its size");
        return std::nullopt;
    }
    if (display.rect.left != place.x || display.rect.top != place.y) {
        log("Windows put a shared window's monitor elsewhere: the cursor may get onto it");
    }
    const auto percent = scale_display(display.gdi_name, size.scale_percent);
    if (!percent) {
        log("Windows did not set the scale of a shared window's monitor");
        return percent_of(display.dpi);
    }
    const auto deadline = Clock::now() + kScaleTimeout;
    while (percent_of(display.dpi) != *percent && Clock::now() < deadline) {
        Sleep(kPollMilliseconds);
        if (const auto scaled = monitor.display()) {
            display = *scaled;
        }
    }
    return percent_of(display.dpi);
}

class MonitorStage final : public win::WindowStage {
public:
    MonitorStage(std::shared_ptr<sys::MonitorClient> client,
                 std::shared_ptr<win::DisplayLayout> layout, Log log)
        : client_(std::move(client)), layout_(std::move(layout)), log_(std::move(log)) {}

    [[nodiscard]] win::StageSize size() const override { return size_; }

    [[nodiscard]] std::wstring display_name() const override { return display_.gdi_name; }

    [[nodiscard]] win::PixelRect picture() const override {
        return {.left = display_.rect.left,
                .top = display_.rect.top,
                .right = display_.rect.left + size_.picture.width,
                .bottom = display_.rect.top + size_.picture.height};
    }

    bool refresh() override {
        settle(*layout_);
        const auto now = monitor_->display();
        if (!now) {
            return false;
        }
        const bool right = now->gdi_name == display_.gdi_name &&
                           size_of(now->rect) == size_.monitor() &&
                           percent_of(now->dpi) == size_.scale_percent;
        display_ = *now;
        if (!right && !set_up(*monitor_, *layout_, display_, size_, log_)) {
            return false;
        }
        backdrop_.cover(display_.rect);
        return true;
    }

    bool resize(const win::StageSize& size) override {
        previous_ = std::move(monitor_);
        if (start(size)) {
            return true;
        }
        monitor_ = std::move(previous_); // the window is still on it
        return false;
    }

    void occupied() override { previous_.reset(); }

private:
    using Arrived = std::pair<std::unique_ptr<Monitor>, std::optional<StageDisplay>>;

    /// A new monitor and its display; without one of them it did not come.
    Arrived bring(win::PixelSize size) {
        const Rearranging change(*layout_);
        const auto reply =
            client_->ask(protocol::Start{.width = static_cast<std::uint16_t>(size.width),
                                         .height = static_cast<std::uint16_t>(size.height)});
        if (!reply || reply->result != protocol::Result::Ok) {
            log_(("OsdropService started no monitor for a window (" +
                  (reply ? std::to_string(static_cast<int>(reply->result)) : "no answer") + ")")
                     .c_str());
            return {};
        }
        auto monitor = std::make_unique<Monitor>(client_, layout_, reply->monitor, reply->device);
        auto display = arrival(*monitor);
        if (!display) {
            log_("Windows did not add a shared window's monitor to the desktop");
        }
        return {std::move(monitor), std::move(display)};
    }

    bool start(win::StageSize size) {
        constexpr int kAttempts = 2; // once more when Windows offers a smaller scale for the size
        for (int attempt = 0; attempt < kAttempts; ++attempt) {
            auto [monitor, display] = bring(size.monitor());
            if (monitor == nullptr || !display) {
                return false;
            }
            const auto percent = set_up(*monitor, *layout_, *display, size, log_);
            if (!percent) {
                return false;
            }
            if (*percent >= size.scale_percent || attempt + 1 == kAttempts) {
                size.scale_percent = *percent;
                monitor_ = std::move(monitor);
                display_ = *display;
                size_ = size;
                backdrop_.cover(display_.rect);
                return true;
            }
            size = at_scale(size, *percent);
        }
        return false;
    }

    std::shared_ptr<sys::MonitorClient> client_;
    std::shared_ptr<win::DisplayLayout> layout_;
    Log log_;
    std::unique_ptr<Monitor> monitor_;
    std::unique_ptr<Monitor> previous_; ///< until the window has left it
    Backdrop backdrop_;                 ///< goes before its monitor
    StageDisplay display_;
    win::StageSize size_;
};

} // namespace

std::unique_ptr<win::WindowStage> MonitorStaging::make(const win::StageSize& size) {
    auto client = client_.lock();
    if (client == nullptr) {
        client = sys::MonitorClient::connect();
        if (client == nullptr) {
            log_("OsdropService does not answer: no monitor for a window");
            return nullptr;
        }
        client_ = client;
    }
    auto stage = std::make_unique<MonitorStage>(std::move(client), layout_, log_);
    return stage->resize(size) ? std::move(stage) : nullptr;
}

} // namespace osdrop::engine::sharing
