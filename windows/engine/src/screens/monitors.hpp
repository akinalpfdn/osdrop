#pragma once

// This PC's monitors in physical pixels, as a per-monitor DPI aware thread sees them, without the
// virtual ones shared windows are on: nobody sees those, and no cursor crosses to them.

#include <osdrop/win/screens.hpp>

#include <vector>

namespace osdrop::engine {

[[nodiscard]] std::vector<win::PhysicalMonitor> physical_monitors();

} // namespace osdrop::engine
