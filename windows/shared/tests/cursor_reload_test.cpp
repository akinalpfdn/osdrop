// When the cursor scheme is reloaded after a capture (issue #42): only after OsdropInput's ordered
// reply, never for a reply that belongs to an older capture, and not again on a pipe whose write
// failed.
#include <osdrop/win/cursor_reload.hpp>

#include <gtest/gtest.h>

namespace {
using osdrop::win::CursorReload;

TEST(CursorReload, DoesNotReloadUntilAcknowledged) {
    CursorReload reload;
    ASSERT_TRUE(reload.request());
    EXPECT_FALSE(reload.take());
    reload.acknowledge();
    EXPECT_TRUE(reload.take());
    EXPECT_FALSE(reload.take());
}

TEST(CursorReload, AnOldReplyCannotUnhideANewerCapture) {
    CursorReload reload;
    ASSERT_TRUE(reload.request());
    reload.capture_started();
    EXPECT_FALSE(reload.request());
    reload.acknowledge();
    EXPECT_FALSE(reload.take());
    ASSERT_TRUE(reload.request());
    reload.acknowledge();
    EXPECT_TRUE(reload.take());
}

TEST(CursorReload, ANewCaptureCancelsAnAlreadyAcknowledgedReload) {
    CursorReload reload;
    ASSERT_TRUE(reload.request());
    reload.acknowledge();
    reload.capture_started();
    EXPECT_FALSE(reload.take());
}

TEST(CursorReload, AmbiguousSendDisablesReloadsUntilReconnect) {
    CursorReload reload;
    ASSERT_TRUE(reload.request());
    reload.send_failed();
    reload.acknowledge();
    EXPECT_FALSE(reload.request());
    EXPECT_FALSE(reload.take());
    reload = {};
    ASSERT_TRUE(reload.request());
    reload.acknowledge();
    EXPECT_TRUE(reload.take());
}
} // namespace
