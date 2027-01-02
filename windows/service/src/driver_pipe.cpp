#include "driver_pipe.hpp"

#include <osdrop/sys/handles.hpp>

#include <windows.h>

#include <stop_token>

namespace osdrop::service {
namespace {

constexpr const wchar_t* kDriverPipe = L"\\\\.\\pipe\\MTTVirtualDisplayPipe";
constexpr DWORD kWakeMilliseconds = 20;

void wake(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
        // Any user can open a pipe of this name: whoever does must not act as the service.
        const sys::UniqueHandle pipe(
            CreateFileW(kDriverPipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                        SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr));
        Sleep(kWakeMilliseconds);
    }
}

} // namespace

DriverPipeWaker::DriverPipeWaker() : thread_(wake) {}

} // namespace osdrop::service
