#pragma once

// When the user's cursor scheme is reloaded after a capture ends (issue #42). OsdropInput, which
// runs as SYSTEM, puts back copies of the cursors it hid; copying fades a scaled accessibility
// cursor a little more on every return, and only the desktop user's process can reload the real
// scheme. The bridge asks OsdropInput for an ordered reply after StopCapture and reloads once it
// arrives, without waiting on the input path. Portable and unit tested.

#include <cstdint>
#include <utility>

namespace osdrop::win {

/// Tracks one ordered input-pipe acknowledgement, with no wait on the input path.
class CursorReload {
public:
    void capture_started() {
        if (state_ == State::Awaiting) {
            state_ = State::Stale;
        } else if (state_ == State::Ready) {
            state_ = State::Idle;
        }
    }

    [[nodiscard]] bool request() {
        if (state_ != State::Idle) {
            return false;
        }
        state_ = State::Awaiting;
        return true;
    }

    // A failed write may still produce a reply. Do not trust this pipe again.
    void send_failed() { state_ = State::Disabled; }

    void acknowledge() {
        if (state_ == State::Awaiting) {
            state_ = State::Ready;
        } else if (state_ == State::Stale) {
            state_ = State::Idle;
        }
    }

    [[nodiscard]] bool ready() const { return state_ == State::Ready; }
    [[nodiscard]] bool take() {
        return ready() && std::exchange(state_, State::Idle) == State::Ready;
    }

private:
    enum class State : std::uint8_t { Idle, Awaiting, Stale, Ready, Disabled };
    State state_ = State::Idle;
};

} // namespace osdrop::win
