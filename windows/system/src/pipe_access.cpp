#include <osdrop/sys/pipe_access.hpp>
#include <osdrop/sys/session.hpp>

#include <sddl.h>

#include <exception>

namespace osdrop::sys {

std::unique_ptr<void, LocalFreer> pipe_descriptor(const std::wstring& user_sid) {
    // P blocks inherited entries.
    const std::wstring text = L"D:P(A;;GA;;;SY)(A;;GRGW;;;" + user_sid + L")";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(), SDDL_REVISION_1,
                                                             &descriptor, nullptr) == FALSE) {
        return nullptr;
    }
    return std::unique_ptr<void, LocalFreer>(descriptor);
}

std::optional<std::wstring> pipe_client_sid(HANDLE pipe) {
    if (!ImpersonateNamedPipeClient(pipe)) {
        return std::nullopt;
    }
    HANDLE raw = nullptr;
    const BOOL opened = OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &raw);
    if (!RevertToSelf()) {
        std::terminate(); // a SYSTEM process must never go on as its client
    }
    if (!opened) {
        return std::nullopt;
    }
    const UniqueHandle token(raw);
    return token_user_sid(token.get());
}

} // namespace osdrop::sys
