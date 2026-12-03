#pragma once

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
    enum class State { Idle, Awaiting, Stale, Ready, Disabled };
    State state_ = State::Idle;
};
} // namespace osdrop::win
