#pragma once

// The Virtual Display Driver's package in Windows' driver store (DEVPLAN Phase 26). Osplay brings
// the same package, and its uninstaller can take it away from every program; Osdrop then adds the
// copy it was installed with again.

#include <osdrop/sys/file_log.hpp>

#include <string>
#include <vector>

namespace osdrop::service {

/// The store's names (oemNN.inf) of the packages with a driver for Osdrop's devices.
[[nodiscard]] std::vector<std::wstring> driver_packages();

/// Adds the package from the `driver` folder next to the service. Windows checks its signature,
/// and refuses it here if nobody has accepted its publisher on this PC: a service cannot ask.
[[nodiscard]] bool add_driver_package(sys::FileLog& log);

/// Removes the package, for the uninstaller, unless a device of another program uses it.
/// False when it should have gone and did not.
[[nodiscard]] bool remove_unused_driver_package();

} // namespace osdrop::service
