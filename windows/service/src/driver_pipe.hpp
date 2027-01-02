#pragma once

// A way around a fault of the Virtual Display Driver. To end, its host process wakes its own pipe
// thread by connecting to \\.\pipe\MTTVirtualDisplayPipe and waits for it without a limit. Every
// host has a pipe of that name, so with more than one the connection can reach another host; the
// device then hangs until Windows ends its process, a minute later.

#include <thread>

namespace osdrop::service {

/// Connects to the driver's pipes again and again, each time to the one that waited longest, while
/// a device is stopped or removed. Nothing is sent; hosts that go on open their pipe again.
class DriverPipeWaker {
public:
    DriverPipeWaker();

private:
    std::jthread thread_; ///< ends and is joined with this object
};

} // namespace osdrop::service
