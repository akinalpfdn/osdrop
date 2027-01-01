#pragma once

// OsdropService's pipe for virtual monitors (DEVPLAN Phase 26). One client at a time, and only
// Osdrop's own executables next to this service, run by the user at the console in the console's
// session. The client's monitors go when it disconnects for any reason, when another user comes to
// the console and when the service stops; those an earlier run left go at the start.

#include <osdrop/sys/file_log.hpp>
#include <osdrop/sys/handles.hpp>
#include <osdrop/win/monitor_keeper.hpp>
#include <osdrop/win/refusal_tally.hpp>

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace osdrop::service {

class MonitorServer {
public:
    /// `session_changed` is an event of this server's own: it is reset here.
    MonitorServer(win::monitor::MonitorKeeper& keeper, sys::FileLog& log, HANDLE stop,
                  HANDLE session_changed);
    ~MonitorServer() = default;
    MonitorServer(const MonitorServer&) = delete;
    MonitorServer& operator=(const MonitorServer&) = delete;
    MonitorServer(MonitorServer&&) = delete;
    MonitorServer& operator=(MonitorServer&&) = delete;

    /// Serves until `stop` is set; no monitor is left when it returns, unless Windows kept one
    /// through every try.
    void run();

private:
    enum class Wait : std::uint8_t { Done, Failed, Leaving };
    struct User {
        DWORD session = 0;
        std::wstring sid;
        bool operator==(const User&) const = default;
    };

    [[nodiscard]] static std::optional<User> console_user();
    /// Serves one client after another until the console's user changes or the service stops.
    void serve(const User& user);
    [[nodiscard]] Wait wait_for_client(HANDLE pipe, const User& user);
    /// Whether the client on the pipe may use it; a refused one is logged.
    [[nodiscard]] bool admit(HANDLE pipe, const User& user);
    void serve_client(HANDLE pipe, const User& user);
    /// Why the client on the pipe may not connect; nullopt when it may.
    [[nodiscard]] std::optional<std::string> refusal(HANDLE pipe, const User& user) const;
    [[nodiscard]] bool write(HANDLE pipe, const win::monitor::Bytes& bytes, const User& user);
    /// Waits for an operation on the pipe; meanwhile monitors that did not go are tried again.
    /// Leaving, with the operation cancelled: the service stops or the user changed.
    [[nodiscard]] Wait wait_for(HANDLE pipe, OVERLAPPED& overlapped, DWORD& transferred,
                                const User& user);
    void release_with_retries();
    /// Waits for `stop`, or for a change at the console; false when stopping.
    [[nodiscard]] bool pause(DWORD milliseconds);

    win::monitor::MonitorKeeper& keeper_;
    sys::FileLog& log_;
    HANDLE stop_;
    HANDLE session_changed_;
    sys::UniqueHandle done_;
    std::vector<std::wstring> clients_; // executables that may connect
    win::input::RefusalTally refusals_; // a client that keeps trying is logged once in a while
};

} // namespace osdrop::service
