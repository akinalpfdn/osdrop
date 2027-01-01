#include <osdrop/win/driver_settings.hpp>
#include <osdrop/win/monitor_keeper.hpp>

#include <algorithm>

namespace osdrop::win::monitor {

Bytes MonitorKeeper::handle(std::span<const std::uint8_t> message) {
    const auto request = decode_request(message);
    if (!request) {
        return encode(Reply{.result = request.error() == DecodeError::UnsupportedVersion
                                          ? Result::UnsupportedVersion
                                          : Result::Malformed,
                            .monitor = 0,
                            .device = {}});
    }
    return encode(handle(request.value()));
}

Reply MonitorKeeper::handle(const Request& request) {
    if (const auto* wanted = std::get_if<Start>(&request)) {
        return start(*wanted);
    }
    return stop(std::get<Stop>(request));
}

Reply MonitorKeeper::start(const Start& request) {
    tidy(); // a monitor that can go by now makes room
    const auto free = std::ranges::find(slots_, Slot::Free);
    if (free == slots_.end()) {
        return {.result = Result::NoMonitorLeft, .monitor = 0, .device = {}};
    }
    const auto index = static_cast<std::size_t>(free - slots_.begin());
    Result result = devices_.prepare(index);
    if (result == Result::Ok) {
        result = start_with_settings(index, request);
    }
    if (result != Result::Ok) {
        *free = Slot::Leaving; // it may run after all
        tidy();
        return {.result = result, .monitor = 0, .device = {}};
    }
    *free = Slot::InUse;
    return {.result = Result::Ok,
            .monitor = static_cast<std::uint8_t>(index),
            .device = devices_.instance(index)};
}

Result MonitorKeeper::start_with_settings(std::size_t index, const Start& request) {
    const auto before = settings_.read();
    if (!before) {
        return Result::SettingsFailed;
    }
    const std::string ours = settings_for(request.width, request.height, *before);
    if (!settings_.write(ours)) {
        return Result::SettingsFailed;
    }
    const bool started = devices_.start(index);
    // Osplay may have written its own meanwhile; that stays.
    if (settings_.read() == ours) {
        if (before->empty()) {
            settings_.remove();
        } else {
            // The devices that run have read theirs, and Osplay writes the file before it starts
            // one, so a file that cannot be put back harms nothing.
            static_cast<void>(settings_.write(*before));
        }
    }
    return started ? Result::Ok : Result::DeviceFailed;
}

Reply MonitorKeeper::stop(const Stop& request) {
    if (request.monitor >= slots_.size() || slots_.at(request.monitor) != Slot::InUse) {
        return {.result = Result::NotStarted, .monitor = 0, .device = {}};
    }
    slots_.at(request.monitor) = Slot::Leaving;
    tidy();
    const bool gone = slots_.at(request.monitor) == Slot::Free;
    return {.result = gone ? Result::Ok : Result::DeviceFailed, .monitor = 0, .device = {}};
}

void MonitorKeeper::release_all() {
    // Every device counts, not only those started here: a crash may have left one running.
    slots_.fill(Slot::Leaving);
    tidy();
}

bool MonitorKeeper::tidy() {
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        if (slots_.at(index) == Slot::Leaving &&
            (!devices_.is_running(index) || devices_.stop(index))) {
            slots_.at(index) = Slot::Free;
        }
    }
    return std::ranges::find(slots_, Slot::Leaving) == slots_.end();
}

} // namespace osdrop::win::monitor
