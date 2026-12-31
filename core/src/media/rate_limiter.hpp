#pragma once

#include "util/time.hpp"

#include <optional>

namespace osdrop::media {

/// Allows an action at most once per interval (keyframe requests of a shared window).
class RateLimiter {
public:
    explicit RateLimiter(Microseconds interval) : interval_(interval) {}

    [[nodiscard]] bool allow(TimePoint now) {
        if (last_ && now - *last_ < interval_) {
            return false;
        }
        last_ = now;
        return true;
    }

    /// When allow() next returns true; TimePoint{} before its first use.
    [[nodiscard]] TimePoint next_allowed() const {
        return last_ ? *last_ + interval_ : TimePoint{};
    }

private:
    Microseconds interval_;
    std::optional<TimePoint> last_;
};

} // namespace osdrop::media
