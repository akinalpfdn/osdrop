#pragma once

// The Virtual Display Driver's settings file on this PC (see driver_settings.hpp for what is in
// it). Its folder can be one that every user may write to, and this process is SYSTEM, so links
// are never followed and nothing but a small ordinary file is read.

#include <osdrop/sys/file_log.hpp>
#include <osdrop/win/monitor_keeper.hpp>

#include <filesystem>

namespace osdrop::service {

class VddSettingsFile final : public win::monitor::DriverSettingsFile {
public:
    explicit VddSettingsFile(sys::FileLog& log);

    [[nodiscard]] std::optional<std::string> read() override;
    [[nodiscard]] bool write(const std::string& contents) override;
    void remove() override;

private:
    sys::FileLog& log_;
    std::filesystem::path folder_;
    std::filesystem::path file_;
};

} // namespace osdrop::service
