#pragma once

// Who may use a pipe of Osdrop's SYSTEM processes, and who is at its other end.

#include <osdrop/sys/handles.hpp>

#include <windows.h>

#include <memory>
#include <optional>
#include <string>

namespace osdrop::sys {

/// Full access for SYSTEM, read and write for the user, nobody else; empty when it cannot be made.
[[nodiscard]] std::unique_ptr<void, LocalFreer> pipe_descriptor(const std::wstring& user_sid);

/// The string SID of the client's user, from an identification-level impersonation.
[[nodiscard]] std::optional<std::wstring> pipe_client_sid(HANDLE pipe);

} // namespace osdrop::sys
