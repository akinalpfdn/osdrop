#pragma once

// What the service's SetupAPI code shares: the driver's class and hardware ID, and owners for the
// handles.

#include <windows.h>

#include <setupapi.h>

#include <memory>
#include <string>
#include <string_view>
#include <type_traits>

namespace osdrop::service {

/// GUID_DEVCLASS_DISPLAY of devguid.h.
inline constexpr GUID kDisplayClass{.Data1 = 0x4d36e968,
                                    .Data2 = 0xe325,
                                    .Data3 = 0x11ce,
                                    .Data4 = {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
/// The second hardware ID of MttVDD.inf; Osplay's devices have the first, Root\MttVDD.
inline constexpr std::wstring_view kHardwareId = L"MttVDD";
inline constexpr const wchar_t* kDeviceName = L"OSDROPDISPLAY";

struct DeviceSetCloser {
    void operator()(HDEVINFO set) const noexcept { SetupDiDestroyDeviceInfoList(set); }
};
using DeviceSet = std::unique_ptr<std::remove_pointer_t<HDEVINFO>, DeviceSetCloser>;

struct Device {
    DeviceSet set;
    SP_DEVINFO_DATA data{};
};

inline DeviceSet owned(HDEVINFO set) {
    return DeviceSet(set == INVALID_HANDLE_VALUE ? nullptr : set);
}

inline SP_DEVINFO_DATA empty_data() {
    SP_DEVINFO_DATA data{};
    data.cbSize = sizeof(data);
    return data;
}

inline std::string last_error() {
    return "error " + std::to_string(GetLastError());
}

/// A device with Osdrop's hardware ID that is in `device.set` only: Windows does not know it
/// until it is registered. False leaves the reason in GetLastError.
inline bool describe_device(Device& device) {
    device = {.set = owned(SetupDiCreateDeviceInfoList(&kDisplayClass, nullptr)),
              .data = empty_data()};
    std::wstring hardware_ids(kHardwareId);
    hardware_ids.append(2, L'\0'); // the end of the ID and of the list
    return device.set &&
           SetupDiCreateDeviceInfoW(device.set.get(), kDeviceName, &kDisplayClass, nullptr, nullptr,
                                    DICD_GENERATE_ID, &device.data) != FALSE &&
           SetupDiSetDeviceRegistryPropertyW(
               device.set.get(), &device.data, SPDRP_HARDWAREID,
               reinterpret_cast<const BYTE*>(hardware_ids.data()),
               static_cast<DWORD>(hardware_ids.size() * sizeof(wchar_t))) != FALSE;
}

} // namespace osdrop::service
