#pragma once

// The client end of OsdropService's monitor pipe (DEVPLAN Phase 26). The monitors it starts live
// as long as the client: closing it takes them away.

#include <osdrop/sys/handles.hpp>
#include <osdrop/win/monitor_protocol.hpp>

#include <memory>
#include <mutex>
#include <optional>

namespace osdrop::sys {

class MonitorClient {
public:
    /// Null when the service is not running, serves another client, or something else holds the
    /// pipe's name.
    [[nodiscard]] static std::unique_ptr<MonitorClient> connect();

    /// Sends a request and waits for its reply, up to 15 seconds: the first start installs a
    /// device, and Windows can take seconds to let a monitor go. Nullopt when the pipe broke, the
    /// service refused this process or did not answer; every later call then fails at once.
    [[nodiscard]] std::optional<win::monitor::Reply> ask(const win::monitor::Request& request);

private:
    explicit MonitorClient(UniqueHandle pipe);

    UniqueHandle pipe_;
    UniqueHandle done_;
    std::mutex mutex_;
    bool broken_ = false; ///< under mutex_; a late reply would be taken for the next one
};

} // namespace osdrop::sys
