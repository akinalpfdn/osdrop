#include <osdrop/win/window_borrow.hpp>
#include <osdrop/win/window_stage.hpp>

#include <utility>

namespace osdrop::win {
namespace {

constexpr std::int32_t kSixteenths = 16;

bool contains(const PixelRect& rect, Pixel at) {
    return at.x >= rect.left && at.x < rect.right && at.y >= rect.top && at.y < rect.bottom;
}

bool has_position(osdrop_input_kind kind) {
    return kind == OSDROP_INPUT_POINTER || kind == OSDROP_INPUT_BUTTON ||
           kind == OSDROP_INPUT_SCROLL;
}

} // namespace

WindowBorrow::WindowBorrow(BorrowableInput& device, std::function<Clock::time_point()> now)
    : device_(device), now_(std::move(now)) {}

void WindowBorrow::begin(const PixelRect& picture) {
    picture_ = picture;
    if (!home_) {
        home_ = device_.cursor();
    }
}

void WindowBorrow::apply(const osdrop_input& input) {
    if (!home_ || paused()) {
        return;
    }
    if (!taken_) {
        taken_ = device_.take();
        if (!taken_) {
            return;
        }
    }
    osdrop_input placed = input;
    if (has_position(input.kind)) {
        const Pixel at = stage_point(input.x, input.y, picture_);
        placed.x = at.x * kSixteenths;
        placed.y = at.y * kSixteenths;
    }
    device_.inject(placed);
}

void WindowBorrow::end(bool keep_cursor) {
    if (!home_) {
        return;
    }
    if (taken_) {
        device_.give_back(keep_cursor ? std::nullopt : home_);
    }
    taken_ = false;
    home_.reset();
    local_until_.reset();
}

void WindowBorrow::used_locally() {
    if (!home_) {
        return;
    }
    const Pixel cursor = device_.cursor();
    const bool on_stage = contains(picture_, cursor);
    if (taken_ || on_stage) {
        // From where the user last saw it, not on a monitor nobody sees.
        device_.give_back(on_stage ? home_ : std::nullopt);
        taken_ = false;
    }
    if (!on_stage) {
        home_ = cursor; // it comes back to where they leave it
    }
    local_until_ = now_() + kLocalInputPause;
}

bool WindowBorrow::paused() const {
    return local_until_ && now_() < *local_until_;
}

} // namespace osdrop::win
