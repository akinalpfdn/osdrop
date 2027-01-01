#include "monitor_server.hpp"

#include <osdrop/sys/pipe_access.hpp>
#include <osdrop/sys/session.hpp>

#include <wtsapi32.h>

#include <array>
#include <chrono>
#include <span>

namespace osdrop::service {
namespace {

namespace monitor = win::monitor;

constexpr DWORD kNoSession = 0xFFFFFFFF;
constexpr DWORD kPauseMilliseconds = 2000;
/// Between the tries to stop a monitor that Windows holds.
constexpr DWORD kTidyMilliseconds = 1000;
constexpr int kReleaseTries = 3;
constexpr DWORD kReleasePauseMilliseconds = 500;
constexpr std::array<const wchar_t*, 2> kClientNames{L"Osdrop.exe", L"OsdropInputTool.exe"};

/// The pipe for the user, or INVALID_HANDLE_VALUE; fails if another process already has the name.
sys::UniqueHandle make_pipe(const std::wstring& user_sid) {
    const auto descriptor = sys::pipe_descriptor(user_sid);
    if (!descriptor) {
        return sys::UniqueHandle(INVALID_HANDLE_VALUE);
    }
    SECURITY_ATTRIBUTES security{.nLength = sizeof(SECURITY_ATTRIBUTES),
                                 .lpSecurityDescriptor = descriptor.get(),
                                 .bInheritHandle = FALSE};
    return sys::UniqueHandle(CreateNamedPipeW(
        monitor::kPipeName,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
        monitor::kMaxMessageSize, monitor::kMaxMessageSize, 0, &security));
}

} // namespace

MonitorServer::MonitorServer(monitor::MonitorKeeper& keeper, sys::FileLog& log, HANDLE stop,
                             HANDLE session_changed)
    : keeper_(keeper), log_(log), stop_(stop), session_changed_(session_changed),
      done_(sys::make_event(true)) {
    if (const auto folder = sys::executable_folder()) {
        for (const wchar_t* name : kClientNames) {
            clients_.push_back(*folder + L"\\" + name);
        }
    }
}

void MonitorServer::run() {
    if (!done_) {
        log_.error("Cannot create an event for the monitor pipe");
        return;
    }
    release_with_retries();
    while (WaitForSingleObject(stop_, 0) == WAIT_TIMEOUT) {
        ResetEvent(session_changed_);
        if (const auto user = console_user()) {
            serve(*user);
            release_with_retries();
        } else if (!pause(kPauseMilliseconds)) {
            break; // nobody is logged on at the console yet
        }
    }
    release_with_retries();
}

std::optional<MonitorServer::User> MonitorServer::console_user() {
    const DWORD session = WTSGetActiveConsoleSessionId();
    if (session == kNoSession) {
        return std::nullopt;
    }
    auto sid = sys::session_user_sid(session);
    return sid ? std::optional(User{.session = session, .sid = std::move(*sid)}) : std::nullopt;
}

void MonitorServer::serve(const User& user) {
    const sys::UniqueHandle pipe = make_pipe(user.sid);
    if (pipe.get() == INVALID_HANDLE_VALUE) {
        log_.error("Cannot create the monitor pipe: " + std::to_string(GetLastError()));
        static_cast<void>(pause(kPauseMilliseconds));
        return;
    }
    while (WaitForSingleObject(stop_, 0) == WAIT_TIMEOUT && console_user() == user) {
        const Wait waited = wait_for_client(pipe.get(), user);
        if (waited == Wait::Leaving) {
            return;
        }
        if (waited == Wait::Done && admit(pipe.get(), user)) {
            serve_client(pipe.get(), user);
            keeper_.release_all();
        }
        DisconnectNamedPipe(pipe.get());
        if (waited == Wait::Failed && !pause(kTidyMilliseconds)) {
            return;
        }
    }
}

MonitorServer::Wait MonitorServer::wait_for_client(HANDLE pipe, const User& user) {
    OVERLAPPED overlapped{};
    overlapped.hEvent = done_.get();
    ResetEvent(done_.get());
    if (ConnectNamedPipe(pipe, &overlapped)) {
        return Wait::Done;
    }
    const DWORD error = GetLastError();
    if (error == ERROR_IO_PENDING) {
        DWORD ignored = 0;
        return wait_for(pipe, overlapped, ignored, user);
    }
    return error == ERROR_PIPE_CONNECTED ? Wait::Done : Wait::Failed;
}

bool MonitorServer::admit(HANDLE pipe, const User& user) {
    const auto refused = refusal(pipe, user);
    if (!refused) {
        for (const auto& line : refusals_.accepted()) {
            log_.warning("Refused " + line.refusal + " on the monitor pipe " +
                         std::to_string(line.more) + " more times");
        }
        return true;
    }
    if (const auto line = refusals_.refused(*refused, std::chrono::steady_clock::now())) {
        log_.warning(
            "Refused " + line->refusal + " on the monitor pipe" +
            (line->more > 0 ? " " + std::to_string(line->more) + " more times" : std::string()));
    }
    return false;
}

void MonitorServer::serve_client(HANDLE pipe, const User& user) {
    std::array<std::uint8_t, monitor::kMaxMessageSize> buffer{};
    while (true) {
        OVERLAPPED overlapped{};
        overlapped.hEvent = done_.get();
        ResetEvent(done_.get());
        DWORD received = 0;
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr,
                      &overlapped) &&
            GetLastError() != ERROR_IO_PENDING) {
            return; // the client went, or sent more than the protocol allows
        }
        if (wait_for(pipe, overlapped, received, user) != Wait::Done) {
            return;
        }
        const monitor::Bytes reply =
            keeper_.handle(std::span<const std::uint8_t>(buffer.data(), received));
        if (const auto said = monitor::decode_reply(reply)) {
            const monitor::Reply& answer = said.value();
            if (answer.result != monitor::Result::Ok) {
                log_.warning("A monitor request failed with result " +
                             std::to_string(static_cast<int>(answer.result)));
            } else {
                log_.info(answer.device.empty() ? "A virtual monitor stopped"
                                                : "A virtual monitor started on " + answer.device);
            }
        }
        if (!write(pipe, reply, user)) {
            return;
        }
    }
}

std::optional<std::string> MonitorServer::refusal(HANDLE pipe, const User& user) const {
    ULONG session = 0;
    if (!GetNamedPipeClientSessionId(pipe, &session) || session != user.session) {
        return "a client from another session";
    }
    if (sys::pipe_client_sid(pipe) != user.sid) {
        return "a client of another user";
    }
    ULONG process = 0;
    const auto image =
        GetNamedPipeClientProcessId(pipe, &process) ? sys::process_image(process) : std::nullopt;
    if (!image) {
        return "a client whose executable is unknown";
    }
    for (const std::wstring& allowed : clients_) {
        if (sys::same_path(*image, allowed)) {
            return std::nullopt;
        }
    }
    return "a client run from " + sys::log_text(*image);
}

bool MonitorServer::write(HANDLE pipe, const monitor::Bytes& bytes, const User& user) {
    OVERLAPPED overlapped{};
    overlapped.hEvent = done_.get();
    ResetEvent(done_.get());
    DWORD written = 0;
    if (!WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), nullptr, &overlapped) &&
        GetLastError() != ERROR_IO_PENDING) {
        return false;
    }
    return wait_for(pipe, overlapped, written, user) == Wait::Done;
}

MonitorServer::Wait MonitorServer::wait_for(HANDLE pipe, OVERLAPPED& overlapped, DWORD& transferred,
                                            const User& user) {
    const std::array<HANDLE, 3> handles{overlapped.hEvent, stop_, session_changed_};
    while (true) {
        const DWORD timeout = keeper_.tidy() ? INFINITE : kTidyMilliseconds;
        const DWORD signaled = WaitForMultipleObjects(static_cast<DWORD>(handles.size()),
                                                      handles.data(), FALSE, timeout);
        if (signaled == WAIT_OBJECT_0) {
            return GetOverlappedResult(pipe, &overlapped, &transferred, FALSE) ? Wait::Done
                                                                               : Wait::Failed;
        }
        if (signaled == WAIT_TIMEOUT) {
            continue;
        }
        if (signaled == WAIT_OBJECT_0 + 2) {
            ResetEvent(session_changed_);
            if (console_user() == user) {
                continue; // a change in another session
            }
        }
        // The kernel references `overlapped` until the cancellation completes.
        CancelIoEx(pipe, &overlapped);
        GetOverlappedResult(pipe, &overlapped, &transferred, TRUE);
        return Wait::Leaving;
    }
}

void MonitorServer::release_with_retries() {
    keeper_.release_all();
    for (int i = 1; i < kReleaseTries && !keeper_.tidy(); ++i) {
        Sleep(kReleasePauseMilliseconds);
    }
    if (!keeper_.tidy()) {
        log_.error("Windows keeps a virtual monitor; the service tries again at its next start");
    }
}

bool MonitorServer::pause(DWORD milliseconds) {
    const std::array<HANDLE, 2> handles{stop_, session_changed_};
    return WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE,
                                  milliseconds) != WAIT_OBJECT_0;
}

} // namespace osdrop::service
