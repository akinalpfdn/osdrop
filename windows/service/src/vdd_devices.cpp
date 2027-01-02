#include "vdd_devices.hpp"

#include "driver_pipe.hpp"
#include "setup_api.hpp"
#include "vdd_driver.hpp"

#include <osdrop/sys/session.hpp>

#include <windows.h>

#include <cfgmgr32.h>
#include <newdev.h>

// Before devpkey.h: it defines the keys here instead of only declaring them.
#include <devpkey.h>
#include <initguid.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

namespace osdrop::service {
namespace {

using win::monitor::Result;

constexpr std::wstring_view kInstancePrefix = L"ROOT\\OSDROPDISPLAY\\";
constexpr const wchar_t* kHostKey = L"WUDF"; // under the device's parameters, read at its start
constexpr std::wstring_view kHostGroupPrefix = L"Osdrop.";
constexpr DWORD kStartTimeoutMilliseconds = 5000;
constexpr DWORD kStatePollMilliseconds = 20;
constexpr int kFirstStopTries = 3;
constexpr DWORD kFirstStopPauseMilliseconds = 500;

/// DEVPKEY_Device_DriverInfPath of devpkey.h.
constexpr DEVPROPKEY kDriverInfPath{
    .fmtid = {.Data1 = 0xa8b865dd,
              .Data2 = 0x2e3d,
              .Data3 = 0x4094,
              .Data4 = {0xad, 0x97, 0xe5, 0x93, 0xa7, 0x0c, 0x75, 0xd6}},
    .pid = 5};

struct KeyCloser {
    void operator()(HKEY key) const noexcept { RegCloseKey(key); }
};
using Key = std::unique_ptr<std::remove_pointer_t<HKEY>, KeyCloser>;

std::wstring instance_of(HDEVINFO set, SP_DEVINFO_DATA& data) {
    std::array<wchar_t, MAX_DEVICE_ID_LEN> text{};
    if (!SetupDiGetDeviceInstanceIdW(set, &data, text.data(), static_cast<DWORD>(text.size()),
                                     nullptr)) {
        return {};
    }
    return {text.data()};
}

std::optional<Device> open_device(const std::wstring& instance) {
    Device device{.set = owned(SetupDiCreateDeviceInfoList(nullptr, nullptr)),
                  .data = empty_data()};
    if (instance.empty() || !device.set ||
        !SetupDiOpenDeviceInfoW(device.set.get(), instance.c_str(), nullptr, 0, &device.data)) {
        return std::nullopt;
    }
    return device;
}

/// Osdrop's devices that are there, running or not, by number.
std::vector<std::wstring> present_devices() {
    std::vector<std::wstring> found;
    const DeviceSet set =
        owned(SetupDiGetClassDevsW(&kDisplayClass, L"ROOT", nullptr, DIGCF_PRESENT));
    if (!set) {
        return found;
    }
    SP_DEVINFO_DATA data = empty_data();
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set.get(), i, &data) != FALSE; ++i) {
        std::wstring instance = instance_of(set.get(), data);
        if (sys::same_path(std::wstring_view(instance).substr(0, kInstancePrefix.size()),
                           kInstancePrefix)) {
            found.push_back(std::move(instance));
        }
    }
    std::ranges::sort(found);
    return found;
}

/// From its next start the device has a driver host process of its own. Both values are needed:
/// the INF puts every device in one group, and a group shares its process.
bool isolate(Device& device, std::wstring_view instance) {
    HKEY raw = SetupDiCreateDevRegKeyW(device.set.get(), &device.data, DICS_FLAG_GLOBAL, 0,
                                       DIREG_DEV, nullptr, nullptr);
    if (raw == INVALID_HANDLE_VALUE) {
        return false;
    }
    const Key parameters(raw);
    std::wstring group = std::wstring(kHostGroupPrefix) + std::wstring(instance);
    std::ranges::replace(group, L'\\', L'.');
    const DWORD no_sharing = 0;
    return RegSetKeyValueW(parameters.get(), kHostKey, L"HostProcessSharingEnabled", REG_DWORD,
                           &no_sharing, sizeof(no_sharing)) == ERROR_SUCCESS &&
           RegSetKeyValueW(parameters.get(), kHostKey, L"DeviceGroupId", REG_SZ, group.c_str(),
                           static_cast<DWORD>((group.size() + 1) * sizeof(wchar_t))) ==
               ERROR_SUCCESS;
}

bool change_state(Device& device, DWORD state) {
    SP_PROPCHANGE_PARAMS change{};
    change.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    change.ClassInstallHeader.InstallFunction = DIF_PROPERTYCHANGE;
    change.StateChange = state;
    change.Scope = DICS_FLAG_GLOBAL;
    return SetupDiSetClassInstallParamsW(device.set.get(), &device.data, &change.ClassInstallHeader,
                                         sizeof(change)) != FALSE &&
           SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, device.set.get(), &device.data) != FALSE;
}

/// Both leave the reason of a failure for last_error(), which ending the waker could change.
bool stop_device(Device& device) {
    std::optional<DriverPipeWaker> waker(std::in_place);
    const bool stopped = change_state(device, DICS_DISABLE);
    const DWORD error = GetLastError();
    waker.reset();
    SetLastError(error);
    return stopped;
}

bool remove_device(Device& device) {
    std::optional<DriverPipeWaker> waker(std::in_place); // it may run
    const bool removed =
        SetupDiCallClassInstaller(DIF_REMOVE, device.set.get(), &device.data) != FALSE;
    const DWORD error = GetLastError();
    waker.reset();
    SetLastError(error);
    return removed;
}

struct NodeState {
    bool running = false;
    ULONG problem = 0;
};

NodeState state_of(const std::wstring& instance) {
    auto device = open_device(instance);
    NodeState state;
    ULONG status = 0;
    if (device &&
        CM_Get_DevNode_Status(&status, &state.problem, device->data.DevInst, 0) == CR_SUCCESS) {
        state.running = (status & DN_STARTED) != 0 && (status & DN_HAS_PROBLEM) == 0;
    }
    return state;
}

/// The package (oemNN.inf) the device's driver came from; empty when it has none.
std::wstring package_of(Device& device) {
    DEVPROPTYPE type = 0;
    std::array<wchar_t, MAX_PATH> text{};
    if (!SetupDiGetDevicePropertyW(device.set.get(), &device.data, &kDriverInfPath, &type,
                                   reinterpret_cast<BYTE*>(text.data()),
                                   static_cast<DWORD>((text.size() - 1) * sizeof(wchar_t)), nullptr,
                                   0) ||
        type != DEVPROP_TYPE_STRING) {
        return {};
    }
    return {text.data()};
}

/// Errors of DiInstallDevice that mean the driver store has nothing for the hardware ID.
bool means_no_driver(DWORD error) {
    return error == ERROR_NO_DRIVER_SELECTED || error == ERROR_NO_COMPAT_DRIVERS ||
           error == ERROR_NO_MORE_ITEMS || error == ERROR_NOT_FOUND;
}

} // namespace

VddDevices::VddDevices(sys::FileLog& log) : log_(log) {
    const auto present = present_devices();
    std::copy_n(present.begin(), std::min(present.size(), instances_.size()), instances_.begin());
}

Result VddDevices::prepare(std::size_t index) {
    auto packages = driver_packages();
    if (packages.empty()) {
        if (!add_driver_package(log_)) {
            return Result::DriverMissing;
        }
        packages = driver_packages();
    }
    std::wstring& instance = instances_.at(index);
    if (auto present = open_device(instance)) {
        const std::wstring package = package_of(*present);
        if (std::ranges::any_of(packages, [&package](const std::wstring& candidate) {
                return sys::same_path(candidate, package);
            })) {
            return Result::Ok;
        }
        // Osplay's uninstaller took its driver; a new device gets the one that is there now.
        log_.info("Replacing the virtual monitor device " + sys::log_text(instance) +
                  ", whose driver was removed");
        if (!remove_device(*present)) {
            log_.error("Cannot remove it: " + last_error());
            return Result::DeviceFailed;
        }
        instance.clear();
    }
    return add_device(index);
}

Result VddDevices::add_device(std::size_t index) {
    std::wstring& instance = instances_.at(index);
    Device device;
    if (!describe_device(device) ||
        !SetupDiCallClassInstaller(DIF_REGISTERDEVICE, device.set.get(), &device.data)) {
        log_.error("Cannot create a virtual monitor device: " + last_error());
        return Result::DeviceFailed;
    }
    BOOL reboot = FALSE;
    if (!DiInstallDevice(nullptr, device.set.get(), &device.data, nullptr,
                         DIIDFLAG_NOFINISHINSTALLUI, &reboot)) {
        const DWORD error = GetLastError();
        // Without its driver it would stay behind as an unknown device.
        static_cast<void>(remove_device(device));
        log_.error("Cannot install the driver on a virtual monitor device: error " +
                   std::to_string(error));
        return means_no_driver(error) ? Result::DriverMissing : Result::DeviceFailed;
    }
    instance = instance_of(device.set.get(), device.data);
    log_.info("Added the virtual monitor device " + sys::log_text(instance));
    // Installing started it, in the process every device shares; it stops here, so each of its
    // real starts reads the settings of its window and gets a process of its own.
    if (!isolate(device, instance)) {
        log_.warning("Cannot give a virtual monitor device its own driver process: " +
                     last_error());
    }
    for (int i = 0; i < kFirstStopTries; ++i) {
        if (stop(index)) {
            return Result::Ok;
        }
        Sleep(kFirstStopPauseMilliseconds); // Windows still holds the monitor that just came
    }
    return Result::DeviceFailed;
}

bool VddDevices::start(std::size_t index) {
    const std::wstring& instance = instances_.at(index);
    auto device = open_device(instance);
    if (!device || !change_state(*device, DICS_ENABLE)) {
        log_.error("Cannot start the virtual monitor device " + sys::log_text(instance) + ": " +
                   last_error());
        return false;
    }
    const ULONGLONG deadline = GetTickCount64() + kStartTimeoutMilliseconds;
    NodeState state = state_of(instance);
    while (!state.running && GetTickCount64() < deadline) {
        Sleep(kStatePollMilliseconds);
        state = state_of(instance);
    }
    if (!state.running) {
        log_.error("The virtual monitor device " + sys::log_text(instance) +
                   " did not start, problem " + std::to_string(state.problem));
    }
    return state.running;
}

bool VddDevices::stop(std::size_t index) {
    const std::wstring& instance = instances_.at(index);
    auto device = open_device(instance);
    if (!device) {
        return true; // somebody removed it
    }
    const bool changed = stop_device(*device);
    const std::string error = last_error();
    // Windows may accept the change and still keep the device running until a restart.
    if (state_of(instance).running) {
        log_.warning("The virtual monitor device " + sys::log_text(instance) +
                     " still runs: " + (changed ? "Windows wants a restart" : error));
        return false;
    }
    return true;
}

bool VddDevices::is_running(std::size_t index) {
    return state_of(instances_.at(index)).running;
}

std::string VddDevices::instance(std::size_t index) {
    return sys::log_text(instances_.at(index));
}

bool remove_vdd_devices() {
    bool all = true;
    for (const std::wstring& instance : present_devices()) {
        auto device = open_device(instance);
        all = device && remove_device(*device) && all;
    }
    return all;
}

} // namespace osdrop::service
