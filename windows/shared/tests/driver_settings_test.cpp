// The Virtual Display Driver's settings file (DEVPLAN Phase 26): Osdrop's mode comes first, what
// Osplay wrote stays, and nothing unchecked gets into the file.
#include <osdrop/win/driver_settings.hpp>

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace {

using osdrop::win::monitor::kMaxModes;
using osdrop::win::monitor::settings_for;

// As Osplay writes it.
constexpr std::string_view kOsplay = R"(<?xml version='1.0' encoding='utf-8'?>
<vdd_settings>
    <monitors>
        <count>1</count>
    </monitors>
    <gpu>
        <friendlyname>NVIDIA &amp; Co</friendlyname>
    </gpu>
    <resolutions>
        <resolution>
            <width>3420</width>
            <height>2214</height>
            <refresh_rate>59.94</refresh_rate>
        </resolution>
    </resolutions>
</vdd_settings>
)";

std::string mode(std::string_view width, std::string_view height, std::string_view rate) {
    return "<resolution><width>" + std::string(width) + "</width><height>" + std::string(height) +
           "</height><refresh_rate>" + std::string(rate) + "</refresh_rate></resolution>";
}

std::size_t count(std::string_view text, std::string_view part) {
    std::size_t found = 0;
    for (std::size_t at = text.find(part); at != std::string_view::npos;
         at = text.find(part, at + part.size())) {
        ++found;
    }
    return found;
}

TEST(DriverSettings, WithoutAFileOffersOnlyTheWantedMode) {
    const std::string xml = settings_for(1237, 811, "");
    EXPECT_NE(xml.find(mode("1237", "811", "60")), std::string::npos);
    EXPECT_EQ(count(xml, "<resolution>"), 1U);
    EXPECT_NE(xml.find("<friendlyname>default</friendlyname>"), std::string::npos);
    EXPECT_NE(xml.find("<count>1</count>"), std::string::npos);
}

TEST(DriverSettings, KeepsOsplaysModesAndGpuBehindItsOwnMode) {
    const std::string xml = settings_for(1600, 1000, kOsplay);
    const auto ours = xml.find(mode("1600", "1000", "60"));
    const auto theirs = xml.find(mode("3420", "2214", "59.94"));
    ASSERT_NE(ours, std::string::npos);
    ASSERT_NE(theirs, std::string::npos);
    EXPECT_LT(ours, theirs);
    EXPECT_NE(xml.find("<friendlyname>NVIDIA &amp; Co</friendlyname>"), std::string::npos);
}

TEST(DriverSettings, ListsAModeOnce) {
    const std::string once = settings_for(1600, 1000, kOsplay);
    EXPECT_EQ(settings_for(1600, 1000, once), once);
}

TEST(DriverSettings, NeverListsMoreModesThanTheDriverTakes) {
    std::string many = "<resolutions>";
    for (int i = 0; i < 400; ++i) {
        many += mode(std::to_string(640 + i), "480", "60");
    }
    EXPECT_EQ(count(settings_for(1600, 1000, many), "<resolution>"), kMaxModes);
}

TEST(DriverSettings, LeavesOutWhatIsNotAMode) {
    const std::string bad = mode("0", "480", "60") + mode("-1", "480", "60") +
                            mode("99999", "480", "60") + mode("640x", "480", "60") +
                            mode("640", "480", "6<0") + mode("640", "480", "1.2.3") +
                            mode("640", "480", "") + "<resolution><width>640</width>" +
                            "<height>480</height></resolution><resolution><width>800";
    EXPECT_EQ(count(settings_for(1600, 1000, bad), "<resolution>"), 1U);
}

TEST(DriverSettings, LeavesOutAGpuNameThatWouldBreakTheFile) {
    for (const std::string& name :
         {std::string("a<b"), std::string("a\x01"), std::string(300, 'x'), std::string()}) {
        const std::string xml =
            settings_for(1600, 1000, "<gpu><friendlyname>" + name + "</friendlyname></gpu>");
        EXPECT_NE(xml.find("<friendlyname>default</friendlyname>"), std::string::npos) << name;
    }
}

} // namespace
