#include <osdrop/win/driver_settings.hpp>

#include <algorithm>
#include <charconv>
#include <optional>
#include <vector>

namespace osdrop::win::monitor {
namespace {

constexpr std::string_view kDefaultGpu = "default";
constexpr std::string_view kRefreshRate = "60";
constexpr std::size_t kMaxGpuLength = 256;
constexpr std::size_t kMaxRateLength = 8;
constexpr unsigned kMaxModePixels = 16384;

struct Mode {
    unsigned width = 0;
    unsigned height = 0;
    std::string rate;
    bool operator==(const Mode&) const = default;
};

std::string_view trimmed(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r\n";
    const std::size_t first = text.find_first_not_of(kSpace);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

/// What the next <name>...</name> in `xml` holds; `xml` then starts after it.
std::optional<std::string_view> take_element(std::string_view& xml, std::string_view name) {
    const std::string open = "<" + std::string(name) + ">";
    const std::string close = "</" + std::string(name) + ">";
    const std::size_t begin = xml.find(open);
    if (begin == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t content = begin + open.size();
    const std::size_t end = xml.find(close, content);
    if (end == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view held = xml.substr(content, end - content);
    xml.remove_prefix(end + close.size());
    return trimmed(held);
}

std::optional<std::string_view> element(std::string_view xml, std::string_view name) {
    return take_element(xml, name);
}

std::optional<unsigned> pixels(std::optional<std::string_view> text) {
    unsigned value = 0;
    if (!text) {
        return std::nullopt;
    }
    const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), value);
    if (error != std::errc() || end != text->data() + text->size() || value == 0 ||
        value > kMaxModePixels) {
        return std::nullopt;
    }
    return value;
}

bool is_rate(std::string_view text) {
    return !text.empty() && text.size() <= kMaxRateLength && text.front() != '.' &&
           std::ranges::count(text, '.') <= 1 &&
           std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
}

std::optional<Mode> mode_of(std::string_view resolution) {
    const auto width = pixels(element(resolution, "width"));
    const auto height = pixels(element(resolution, "height"));
    const auto rate = element(resolution, "refresh_rate");
    if (!width || !height || !rate || !is_rate(*rate)) {
        return std::nullopt;
    }
    return Mode{.width = *width, .height = *height, .rate = std::string(*rate)};
}

/// The name as the file has it, still escaped, so it is written back unchanged.
std::string gpu_of(std::string_view xml) {
    const auto gpu = element(xml, "gpu");
    const auto name = gpu ? element(*gpu, "friendlyname") : std::nullopt;
    const bool usable = name && !name->empty() && name->size() <= kMaxGpuLength &&
                        std::ranges::none_of(*name, [](char c) {
                            return c == '<' || c == '>' || static_cast<unsigned char>(c) < 0x20;
                        });
    return std::string(usable ? *name : kDefaultGpu);
}

} // namespace

std::string settings_for(std::uint16_t width, std::uint16_t height, std::string_view existing) {
    std::vector<Mode> modes{{.width = width, .height = height, .rate = std::string(kRefreshRate)}};
    std::string_view rest = existing;
    while (modes.size() < kMaxModes) {
        const auto resolution = take_element(rest, "resolution");
        if (!resolution) {
            break;
        }
        const auto mode = mode_of(*resolution);
        if (mode && std::ranges::find(modes, *mode) == modes.end()) {
            modes.push_back(*mode);
        }
    }
    std::string xml = "<?xml version='1.0' encoding='utf-8'?>\n"
                      "<!-- Written by Osdrop while one of its monitors starts. -->\n"
                      "<vdd_settings>\n"
                      "    <monitors><count>1</count></monitors>\n"
                      "    <gpu><friendlyname>" +
                      gpu_of(existing) +
                      "</friendlyname></gpu>\n"
                      "    <global></global>\n"
                      "    <resolutions>\n";
    for (const Mode& mode : modes) {
        xml += "        <resolution><width>" + std::to_string(mode.width) + "</width><height>" +
               std::to_string(mode.height) + "</height><refresh_rate>" + mode.rate +
               "</refresh_rate></resolution>\n";
    }
    // The hardware cursor stays out of the captured picture; Osdrop sends its shape by itself.
    xml += "    </resolutions>\n"
           "    <logging><SendLogsThroughPipe>false</SendLogsThroughPipe><logging>false</logging>"
           "<debuglogging>false</debuglogging></logging>\n"
           "    <colour><SDR10bit>false</SDR10bit><HDRPlus>false</HDRPlus>"
           "<ColourFormat>RGB</ColourFormat></colour>\n"
           "    <cursor><HardwareCursor>true</HardwareCursor></cursor>\n"
           "    <edid><CustomEdid>false</CustomEdid></edid>\n"
           "</vdd_settings>\n";
    return xml;
}

} // namespace osdrop::win::monitor
