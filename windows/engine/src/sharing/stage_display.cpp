#include "sharing/stage_display.hpp"

#include <windows.h>

#include <shellscalingapi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cwctype>
#include <iterator>
#include <utility>

namespace osdrop::engine::sharing {
namespace {

/// As it appears in a display adapter's device path: \\?\ROOT#OSDROPDISPLAY#0000#{...}.
constexpr const wchar_t* kStageDevice = L"ROOT#OSDROPDISPLAY#";
constexpr int kQueryAttempts = 3; // the configuration may change between sizing and reading it

/// The scales Settings offers, in its order.
constexpr std::array<std::uint32_t, 12> kScaleSteps{100, 125, 150, 175, 200, 225,
                                                    250, 300, 350, 400, 450, 500};
constexpr auto kGetScale = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-3);
constexpr auto kSetScale = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-4);

/// Steps from the scale Windows recommends. Windows refuses a request of another size.
struct ScaleRange {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    std::int32_t least;
    std::int32_t current;
    std::int32_t most;
};
static_assert(sizeof(ScaleRange) == 0x20);
struct ScaleChange {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    std::int32_t step;
};
static_assert(sizeof(ScaleChange) == 0x18);

struct DisplayConfig {
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
};

DisplayConfig active_config() {
    for (int attempt = 0; attempt < kQueryAttempts; ++attempt) {
        UINT32 path_count = 0;
        UINT32 mode_count = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) !=
            ERROR_SUCCESS) {
            return {};
        }
        DisplayConfig config{.paths = std::vector<DISPLAYCONFIG_PATH_INFO>(path_count),
                             .modes = std::vector<DISPLAYCONFIG_MODE_INFO>(mode_count)};
        const LONG result =
            QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, config.paths.data(), &mode_count,
                               config.modes.data(), nullptr);
        if (result == ERROR_SUCCESS) {
            config.paths.resize(path_count);
            config.modes.resize(mode_count);
            return config;
        }
        if (result != ERROR_INSUFFICIENT_BUFFER) {
            return {};
        }
    }
    return {};
}

std::vector<DISPLAYCONFIG_PATH_INFO> active_paths() {
    return active_config().paths;
}

std::wstring gdi_name_of(const DISPLAYCONFIG_PATH_INFO& path) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{
        .header = {.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,
                   .size = static_cast<UINT32>(sizeof(source)),
                   .adapterId = path.sourceInfo.adapterId,
                   .id = path.sourceInfo.id},
        .viewGdiDeviceName = {}};
    if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) {
        return {};
    }
    return {std::data(source.viewGdiDeviceName)};
}

std::wstring upper(std::wstring text) {
    std::ranges::transform(text, text.begin(),
                           [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
    return text;
}

/// The path of the device whose monitor this is, in capitals.
std::wstring adapter_path_of(const DISPLAYCONFIG_PATH_INFO& path) {
    DISPLAYCONFIG_ADAPTER_NAME adapter{
        .header = {.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADAPTER_NAME,
                   .size = static_cast<UINT32>(sizeof(adapter)),
                   .adapterId = path.targetInfo.adapterId,
                   .id = 0},
        .adapterDevicePath = {}};
    if (DisplayConfigGetDeviceInfo(&adapter.header) != ERROR_SUCCESS) {
        return {};
    }
    return upper(std::data(adapter.adapterDevicePath));
}

struct Monitor {
    std::wstring gdi_name;
    win::PixelRect rect;
    std::uint32_t dpi = USER_DEFAULT_SCREEN_DPI;
};

BOOL CALLBACK collect_monitor(HMONITOR handle, HDC /*dc*/, LPRECT /*rect*/, LPARAM context) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(handle, &info) == FALSE) {
        return TRUE;
    }
    UINT dpi_x = USER_DEFAULT_SCREEN_DPI;
    UINT dpi_y = USER_DEFAULT_SCREEN_DPI;
    if (FAILED(GetDpiForMonitor(handle, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)) || dpi_x == 0) {
        dpi_x = USER_DEFAULT_SCREEN_DPI;
    }
    // NOLINTNEXTLINE(performance-no-int-to-ptr): EnumDisplayMonitors passes our pointer back
    reinterpret_cast<std::vector<Monitor>*>(context)->push_back(
        {.gdi_name = std::data(info.szDevice),
         .rect = {.left = info.rcMonitor.left,
                  .top = info.rcMonitor.top,
                  .right = info.rcMonitor.right,
                  .bottom = info.rcMonitor.bottom},
         .dpi = dpi_x});
    return TRUE;
}

std::vector<Monitor> all_monitors() {
    std::vector<Monitor> monitors;
    EnumDisplayMonitors(nullptr, nullptr, collect_monitor, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

} // namespace

std::optional<StageDisplay> find_stage_display(const std::string& device) {
    std::wstring wanted(device.begin(), device.end()); // instance IDs are ASCII
    std::ranges::replace(wanted, L'\\', L'#');
    wanted = upper(wanted + L"#");
    for (const DISPLAYCONFIG_PATH_INFO& path : active_paths()) {
        if (adapter_path_of(path).find(wanted) == std::wstring::npos) {
            continue;
        }
        const std::wstring name = gdi_name_of(path);
        const std::vector<Monitor> monitors = all_monitors();
        const auto found = std::ranges::find(monitors, name, &Monitor::gdi_name);
        if (found == monitors.end()) {
            return std::nullopt;
        }
        return StageDisplay{.gdi_name = name, .rect = found->rect, .dpi = found->dpi};
    }
    return std::nullopt;
}

std::vector<std::wstring> stage_display_names() {
    std::vector<std::wstring> names;
    for (const DISPLAYCONFIG_PATH_INFO& path : active_paths()) {
        if (adapter_path_of(path).find(kStageDevice) != std::wstring::npos) {
            names.push_back(gdi_name_of(path));
        }
    }
    return names;
}

std::vector<win::ShownDisplay> shown_displays() {
    const std::vector<std::wstring> stages = stage_display_names();
    std::vector<win::ShownDisplay> displays;
    for (const Monitor& monitor : all_monitors()) {
        displays.push_back({.name = monitor.gdi_name,
                            .rect = monitor.rect,
                            .stage = std::ranges::find(stages, monitor.gdi_name) != stages.end()});
    }
    std::ranges::sort(displays, {}, &win::ShownDisplay::name);
    return displays;
}

void arrange_displays(const std::map<std::wstring, win::PixelRect>& places) {
    DisplayConfig config = active_config();
    for (const DISPLAYCONFIG_PATH_INFO& path : config.paths) {
        const auto place = places.find(gdi_name_of(path));
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): not a virtual mode's path
        const UINT32 index = path.sourceInfo.modeInfoIdx;
        if (place == places.end() || index >= config.modes.size() ||
            config.modes[index].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
            continue;
        }
        // NOLINTBEGIN(cppcoreguidelines-pro-type-union-access): infoType says which member is set
        config.modes[index].sourceMode.position = {.x = place->second.left, .y = place->second.top};
        // NOLINTEND(cppcoreguidelines-pro-type-union-access)
    }
    // Not saved: Windows keeps the arrangement the user made.
    static_cast<void>(
        SetDisplayConfig(static_cast<UINT32>(config.paths.size()), config.paths.data(),
                         static_cast<UINT32>(config.modes.size()), config.modes.data(),
                         SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES));
}

bool place_display(const std::wstring& gdi_name, win::PixelSize size, win::Pixel origin) {
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    mode.dmPelsWidth = static_cast<DWORD>(size.width);
    mode.dmPelsHeight = static_cast<DWORD>(size.height);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): dmFields says which member is set
    mode.dmPosition = {.x = origin.x, .y = origin.y};
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_POSITION;
    return ChangeDisplaySettingsExW(gdi_name.c_str(), &mode, nullptr, 0, nullptr) ==
           DISP_CHANGE_SUCCESSFUL;
}

std::optional<std::uint32_t> scale_display(const std::wstring& gdi_name, std::uint32_t percent) {
    for (const DISPLAYCONFIG_PATH_INFO& path : active_paths()) {
        if (gdi_name_of(path) != gdi_name) {
            continue;
        }
        ScaleRange range{.header = {.type = kGetScale,
                                    .size = static_cast<UINT32>(sizeof(range)),
                                    .adapterId = path.sourceInfo.adapterId,
                                    .id = path.sourceInfo.id},
                         .least = 0,
                         .current = 0,
                         .most = 0};
        if (DisplayConfigGetDeviceInfo(&range.header) != ERROR_SUCCESS) {
            return std::nullopt;
        }
        const std::int32_t recommended = -range.least;
        const std::int32_t most = recommended + range.most;
        if (recommended < 0 || most < 0 || std::cmp_greater_equal(most, kScaleSteps.size())) {
            return std::nullopt; // Windows offers other scales than it did
        }
        std::int32_t step = most;
        while (step > 0 && kScaleSteps.at(static_cast<std::size_t>(step)) > percent) {
            --step;
        }
        if (step - recommended != range.current) {
            ScaleChange change{.header = {.type = kSetScale,
                                          .size = static_cast<UINT32>(sizeof(change)),
                                          .adapterId = path.sourceInfo.adapterId,
                                          .id = path.sourceInfo.id},
                               .step = step - recommended};
            if (DisplayConfigSetDeviceInfo(&change.header) != ERROR_SUCCESS) {
                return std::nullopt;
            }
        }
        return kScaleSteps.at(static_cast<std::size_t>(step));
    }
    return std::nullopt;
}

} // namespace osdrop::engine::sharing
