// The monitor pipe's messages (DEVPLAN Phase 26): requests and replies survive a round trip, and
// malformed or out-of-range messages are refused with the right error.
#include <osdrop/win/monitor_protocol.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

namespace monitor = osdrop::win::monitor;
using monitor::DecodeError;

TEST(MonitorProtocol, RequestsRoundTrip) {
    const std::vector<monitor::Request> requests{
        monitor::Start{.width = monitor::kMinWidth, .height = monitor::kMinHeight},
        monitor::Start{.width = monitor::kMaxPixels, .height = monitor::kMaxPixels},
        monitor::Start{.width = 1237, .height = 811},
        monitor::Stop{.monitor = 0},
        monitor::Stop{.monitor = monitor::kMaxMonitors - 1},
    };
    for (const monitor::Request& request : requests) {
        const auto decoded = monitor::decode_request(monitor::encode(request));
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), request);
    }
}

TEST(MonitorProtocol, RepliesRoundTrip) {
    const std::vector<monitor::Reply> replies{
        {.result = monitor::Result::Ok, .monitor = 2, .device = "ROOT\\OSDROPDISPLAY\\0002"},
        {.result = monitor::Result::NotStarted, .monitor = 0, .device = ""},
        {.result = monitor::Result::Ok,
         .monitor = 0,
         .device = std::string(monitor::kMaxDeviceLength, 'A')},
    };
    for (const monitor::Reply& reply : replies) {
        const auto bytes = monitor::encode(reply);
        ASSERT_LE(bytes.size(), monitor::kMaxMessageSize);
        const auto decoded = monitor::decode_reply(bytes);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), reply);
    }
}

TEST(MonitorProtocol, RefusesEveryCutRequest) {
    const auto whole = monitor::encode(monitor::Start{.width = 1600, .height = 1000});
    for (std::size_t length = 0; length < whole.size(); ++length) {
        const std::vector<std::uint8_t> cut(whole.begin(),
                                            whole.begin() + static_cast<std::ptrdiff_t>(length));
        EXPECT_FALSE(monitor::decode_request(cut).has_value()) << length;
    }
}

TEST(MonitorProtocol, RefusesEveryCutReply) {
    const auto whole =
        monitor::encode(monitor::Reply{.result = monitor::Result::Ok, .monitor = 1, .device = "A"});
    for (std::size_t length = 0; length < whole.size(); ++length) {
        const std::vector<std::uint8_t> cut(whole.begin(),
                                            whole.begin() + static_cast<std::ptrdiff_t>(length));
        EXPECT_FALSE(monitor::decode_reply(cut).has_value()) << length;
    }
}

TEST(MonitorProtocol, NamesWhatIsWrongWithARequest) {
    const auto good = monitor::encode(monitor::Start{.width = 1600, .height = 1000});
    const auto error_of = [](std::vector<std::uint8_t> bytes) {
        const auto decoded = monitor::decode_request(bytes);
        EXPECT_FALSE(decoded.has_value());
        return decoded.has_value() ? DecodeError::Truncated : decoded.error();
    };
    auto bytes = good;
    bytes[0] ^= 0xFFU;
    EXPECT_EQ(error_of(bytes), DecodeError::BadMagic);
    bytes = good;
    bytes[4] = 9;
    EXPECT_EQ(error_of(bytes), DecodeError::UnsupportedVersion);
    bytes = good;
    bytes[6] = 77;
    EXPECT_EQ(error_of(bytes), DecodeError::UnknownType);
    bytes = good;
    bytes.push_back(0);
    EXPECT_EQ(error_of(bytes), DecodeError::LengthMismatch);
    EXPECT_EQ(error_of(monitor::encode(monitor::Start{.width = 639, .height = 1000})),
              DecodeError::ValueOutOfRange);
    EXPECT_EQ(error_of(monitor::encode(monitor::Start{.width = 1600, .height = 8193})),
              DecodeError::ValueOutOfRange);
    EXPECT_EQ(error_of(monitor::encode(monitor::Stop{.monitor = monitor::kMaxMonitors})),
              DecodeError::ValueOutOfRange);
}

TEST(MonitorProtocol, RefusesADeviceNameWithControlCharacters) {
    const auto decoded = monitor::decode_reply(monitor::encode(
        monitor::Reply{.result = monitor::Result::Ok, .monitor = 0, .device = "ROOT\n"}));
    ASSERT_FALSE(decoded.has_value());
    EXPECT_EQ(decoded.error(), DecodeError::ValueOutOfRange);
}

} // namespace
