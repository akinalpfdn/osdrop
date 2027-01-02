#include <osdrop/sys/monitor_client.hpp>

#include <array>
#include <span>
#include <utility>

namespace osdrop::sys {
namespace {

constexpr DWORD kBusyWaitMilliseconds = 2000;
constexpr DWORD kReplyTimeoutMilliseconds = 15'000;
constexpr ULONG kServiceSession = 0; // only services run there

} // namespace

std::unique_ptr<MonitorClient> MonitorClient::connect() {
    const wchar_t* name = win::monitor::kPipeName;
    for (int attempt = 0; attempt < 2; ++attempt) {
        // Identification lets the service check who connects; it cannot act as this user.
        UniqueHandle pipe(CreateFileW(
            name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        if (pipe.get() != INVALID_HANDLE_VALUE) {
            ULONG session = 0;
            DWORD mode = PIPE_READMODE_MESSAGE;
            if (!GetNamedPipeServerSessionId(pipe.get(), &session) || session != kServiceSession ||
                !SetNamedPipeHandleState(pipe.get(), &mode, nullptr, nullptr)) {
                return nullptr;
            }
            return std::unique_ptr<MonitorClient>(new MonitorClient(std::move(pipe)));
        }
        if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(name, kBusyWaitMilliseconds)) {
            return nullptr;
        }
    }
    return nullptr;
}

MonitorClient::MonitorClient(UniqueHandle pipe) : pipe_(std::move(pipe)), done_(make_event(true)) {}

std::optional<win::monitor::Reply> MonitorClient::ask(const win::monitor::Request& request) {
    const std::scoped_lock lock(mutex_);
    if (std::exchange(broken_, true)) {
        return std::nullopt;
    }
    win::monitor::Bytes bytes = win::monitor::encode(request);
    std::array<std::uint8_t, win::monitor::kMaxMessageSize> buffer{};
    OVERLAPPED overlapped{};
    overlapped.hEvent = done_.get();
    if (!TransactNamedPipe(pipe_.get(), bytes.data(), static_cast<DWORD>(bytes.size()),
                           buffer.data(), static_cast<DWORD>(buffer.size()), nullptr,
                           &overlapped) &&
        GetLastError() != ERROR_IO_PENDING) {
        return std::nullopt;
    }
    if (WaitForSingleObject(done_.get(), kReplyTimeoutMilliseconds) != WAIT_OBJECT_0) {
        CancelIoEx(pipe_.get(), &overlapped);
    }
    DWORD received = 0;
    if (!GetOverlappedResult(pipe_.get(), &overlapped, &received, TRUE)) {
        return std::nullopt;
    }
    const auto reply =
        win::monitor::decode_reply(std::span<const std::uint8_t>(buffer.data(), received));
    broken_ = !reply;
    return reply ? std::optional(reply.value()) : std::nullopt;
}

} // namespace osdrop::sys
