#include "vdd_driver.hpp"

#include "setup_api.hpp"

#include <osdrop/sys/session.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iterator>

namespace osdrop::service {
namespace {

constexpr const wchar_t* kPackageFolder = L"\\driver";
constexpr const wchar_t* kPackageInf = L"\\MttVDD.inf";

/// The file name of the INF a driver comes from; empty when Windows does not tell.
std::wstring inf_of(Device& device, SP_DRVINFO_DATA_W& driver) {
    DWORD required = 0;
    SetupDiGetDriverInfoDetailW(device.set.get(), &device.data, &driver, nullptr, 0, &required);
    if (required < sizeof(SP_DRVINFO_DETAIL_DATA_W)) {
        return {};
    }
    std::vector<std::byte> buffer(required);
    auto* detail = reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W*>(buffer.data());
    detail->cbSize = sizeof(SP_DRVINFO_DETAIL_DATA_W);
    if (!SetupDiGetDriverInfoDetailW(device.set.get(), &device.data, &driver, detail, required,
                                     nullptr)) {
        return {};
    }
    return std::filesystem::path(std::data(detail->InfFileName)).filename().wstring();
}

} // namespace

std::vector<std::wstring> driver_packages() {
    std::vector<std::wstring> packages;
    Device device;
    if (!describe_device(device) ||
        !SetupDiBuildDriverInfoList(device.set.get(), &device.data, SPDIT_COMPATDRIVER)) {
        return packages;
    }
    SP_DRVINFO_DATA_W driver{};
    driver.cbSize = sizeof(driver);
    for (DWORD i = 0; SetupDiEnumDriverInfoW(device.set.get(), &device.data, SPDIT_COMPATDRIVER, i,
                                             &driver) != FALSE;
         ++i) {
        std::wstring inf = inf_of(device, driver);
        if (!inf.empty() && std::ranges::find(packages, inf) == packages.end()) {
            packages.push_back(std::move(inf));
        }
    }
    SetupDiDestroyDriverInfoList(device.set.get(), &device.data, SPDIT_COMPATDRIVER);
    return packages;
}

bool add_driver_package(sys::FileLog& log) {
    const auto folder = sys::executable_folder();
    if (!folder) {
        return false;
    }
    const std::wstring source = *folder + kPackageFolder;
    const std::wstring inf = source + kPackageInf;
    if (!SetupCopyOEMInfW(inf.c_str(), source.c_str(), SPOST_PATH, 0, nullptr, 0, nullptr,
                          nullptr)) {
        log.error("Cannot add the virtual monitor driver from " + sys::log_text(source) + ": " +
                  last_error());
        return false;
    }
    log.info("Added the virtual monitor driver, which was missing");
    return true;
}

bool remove_unused_driver_package() {
    bool all = true;
    for (const std::wstring& package : driver_packages()) {
        // Without SUOI_FORCEDELETE Windows refuses while any device has the driver.
        all = (SetupUninstallOEMInfW(package.c_str(), 0, nullptr) != FALSE ||
               GetLastError() == ERROR_INF_IN_USE_BY_DEVICES) &&
              all;
    }
    return all;
}

} // namespace osdrop::service
