#include "vdd_settings_file.hpp"

#include <osdrop/sys/handles.hpp>
#include <osdrop/sys/session.hpp>

#include <windows.h>

#include <sddl.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>

namespace osdrop::service {
namespace {

constexpr const wchar_t* kDriverKey = L"SOFTWARE\\MikeTheTech\\VirtualDisplayDriver";
constexpr const wchar_t* kFolderValue = L"VDDPATH";
constexpr const wchar_t* kDefaultFolder = L"C:\\VirtualDisplayDriver";
constexpr const wchar_t* kFileName = L"vdd_settings.xml";
constexpr const wchar_t* kTemporarySuffix = L".osdrop.tmp";
constexpr LONGLONG kMaxFileSize = 256LL * 1024;
/// Full access for SYSTEM and administrators, read for everyone: the driver runs as LocalService.
constexpr const wchar_t* kFolderAccess = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FRFX;;;WD)";

std::filesystem::path settings_folder() {
    std::array<wchar_t, MAX_PATH> text{};
    auto size = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kDriverKey, kFolderValue, RRF_RT_REG_SZ, nullptr,
                     text.data(), &size) == ERROR_SUCCESS &&
        text[0] != L'\0') {
        return {text.data()};
    }
    return {kDefaultFolder};
}

/// Whether `folder` is an ordinary folder; made when it is not there.
bool usable_folder(const std::filesystem::path& folder) {
    const DWORD attributes = GetFileAttributesW(folder.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
               (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
    }
    PSECURITY_DESCRIPTOR raw = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kFolderAccess, SDDL_REVISION_1, &raw,
                                                              nullptr)) {
        return false;
    }
    const std::unique_ptr<void, sys::LocalFreer> descriptor(raw);
    SECURITY_ATTRIBUTES security{.nLength = sizeof(SECURITY_ATTRIBUTES),
                                 .lpSecurityDescriptor = descriptor.get(),
                                 .bInheritHandle = FALSE};
    return CreateDirectoryW(folder.c_str(), &security) != FALSE;
}

bool ordinary_file(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION about{};
    return GetFileInformationByHandle(file, &about) != FALSE && about.nNumberOfLinks == 1 &&
           (about.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ==
               0;
}

} // namespace

VddSettingsFile::VddSettingsFile(sys::FileLog& log)
    : log_(log), folder_(settings_folder()), file_(folder_ / kFileName) {}

std::optional<std::string> VddSettingsFile::read() {
    const sys::UniqueHandle file(CreateFileW(
        file_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return std::string();
        }
        log_.error("Cannot read the display driver's settings: error " + std::to_string(error));
        return std::nullopt;
    }
    LARGE_INTEGER size{};
    if (!ordinary_file(file.get()) || !GetFileSizeEx(file.get(), &size) ||
        size.QuadPart > kMaxFileSize) {
        log_.error("The display driver's settings are not an ordinary small file; left alone");
        return std::nullopt;
    }
    std::string contents(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD received = 0;
    if (!ReadFile(file.get(), contents.data(), static_cast<DWORD>(contents.size()), &received,
                  nullptr)) {
        log_.error("Cannot read the display driver's settings: error " +
                   std::to_string(GetLastError()));
        return std::nullopt;
    }
    contents.resize(received);
    return contents;
}

bool VddSettingsFile::write(const std::string& contents) {
    if (!usable_folder(folder_)) {
        log_.error("The display driver's settings folder cannot be used: " +
                   sys::log_text(folder_.native()));
        return false;
    }
    // Written beside it and moved over it, so a device that starts never reads half a file.
    std::filesystem::path temporary = file_;
    temporary += kTemporarySuffix;
    DeleteFileW(temporary.c_str()); // left by a crash; a link goes, not what it names
    {
        const sys::UniqueHandle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                                                 CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        DWORD written = 0;
        if (file.get() == INVALID_HANDLE_VALUE ||
            !WriteFile(file.get(), contents.data(), static_cast<DWORD>(contents.size()), &written,
                       nullptr) ||
            written != contents.size()) {
            log_.error("Cannot write the display driver's settings: error " +
                       std::to_string(GetLastError()));
            return false;
        }
    }
    if (!MoveFileExW(temporary.c_str(), file_.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        log_.error("Cannot replace the display driver's settings: error " +
                   std::to_string(GetLastError()));
        DeleteFileW(temporary.c_str());
        return false;
    }
    return true;
}

void VddSettingsFile::remove() {
    if (!DeleteFileW(file_.c_str())) {
        log_.warning("Cannot remove the display driver's settings: error " +
                     std::to_string(GetLastError()));
    }
}

} // namespace osdrop::service
