#include <osdrop/win/window_view.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace osdrop::win {
namespace {

constexpr std::int64_t kCoordScale = 16; // the protocol's 1/16 pixel
constexpr std::int64_t kStandardDpi = 96;
constexpr std::int64_t kPercent = 100;
constexpr std::uint8_t kLines = 1;
constexpr std::uint8_t kDown = 1;
constexpr std::uint8_t kUp = 2;
constexpr std::uint8_t kRepeat = 3;

osdrop_input blank(osdrop_input_kind kind) {
    return osdrop_input{.kind = kind,
                        .x = 0,
                        .y = 0,
                        .dx = 0,
                        .dy = 0,
                        .page = 0,
                        .usage = 0,
                        .action = 0,
                        .button = 0,
                        .click_count = 0,
                        .scroll_unit = 0,
                        .scroll_phase = 0,
                        .momentum = 0};
}

bool is_empty(PixelSize size) {
    return size.width <= 0 || size.height <= 0;
}

/// `size` made smaller, keeping its shape, so that it fits in `available`.
PixelSize fitted(PixelSize size, PixelSize available) {
    const std::int64_t width = size.width;
    const std::int64_t height = size.height;
    if (width <= available.width && height <= available.height) {
        return size;
    }
    if (width * available.height >= height * available.width) {
        return {.width = available.width,
                .height = static_cast<std::int32_t>(
                    std::max<std::int64_t>(height * available.width / width, 1))};
    }
    return {.width = static_cast<std::int32_t>(
                std::max<std::int64_t>(width * available.height / height, 1)),
            .height = available.height};
}

} // namespace

ViewRect fit_picture(PixelSize picture, PixelSize client) {
    if (is_empty(picture) || is_empty(client)) {
        return {};
    }
    PixelSize shown;
    if (std::int64_t{picture.width} * client.height >=
        std::int64_t{picture.height} * client.width) {
        shown = {.width = client.width,
                 .height = static_cast<std::int32_t>(std::max<std::int64_t>(
                     std::int64_t{picture.height} * client.width / picture.width, 1))};
    } else {
        shown = {.width = static_cast<std::int32_t>(std::max<std::int64_t>(
                     std::int64_t{picture.width} * client.height / picture.height, 1)),
                 .height = client.height};
    }
    const std::int32_t left = (client.width - shown.width) / 2;
    const std::int32_t top = (client.height - shown.height) / 2;
    return {.left = left, .top = top, .right = left + shown.width, .bottom = top + shown.height};
}

PixelSize initial_client(PixelSize picture, std::uint32_t scale_percent, std::uint32_t dpi,
                         PixelSize available) {
    if (is_empty(picture) || is_empty(available) || scale_percent == 0 || dpi == 0) {
        return {};
    }
    const auto scaled = [&](std::int32_t pixels) {
        return static_cast<std::int32_t>(std::max<std::int64_t>(
            std::int64_t{pixels} * kPercent * dpi / (std::int64_t{scale_percent} * kStandardDpi),
            1));
    };
    return fitted({.width = scaled(picture.width), .height = scaled(picture.height)}, available);
}

WindowView::WindowView(PixelSize picture, ClickSettings clicks, Sink sink)
    : picture_(picture), clicks_(clicks), sink_(std::move(sink)) {}

bool WindowView::in_picture(Pixel at) const {
    const ViewRect shown = fit_picture(picture_, client_);
    return at.x >= shown.left && at.x < shown.right && at.y >= shown.top && at.y < shown.bottom;
}

void WindowView::place(osdrop_input& input, Pixel at) const {
    const ViewRect shown = fit_picture(picture_, client_);
    const auto scaled = [](std::int32_t offset, std::int32_t picture, std::int32_t view) {
        return view <= 0
                   ? 0
                   : static_cast<std::int32_t>(std::int64_t{offset} * kCoordScale * picture / view);
    };
    input.x = scaled(at.x - shown.left, picture_.width, shown.right - shown.left);
    input.y = scaled(at.y - shown.top, picture_.height, shown.bottom - shown.top);
}

void WindowView::report(std::uint8_t modifiers) {
    const osdrop_window_presence presence{.hovered = static_cast<std::uint8_t>(hovered()),
                                          .keyboard = static_cast<std::uint8_t>(keyboard_),
                                          .modifiers = modifiers,
                                          .caps_lock = static_cast<std::uint8_t>(caps_lock_)};
    if (reported_ && reported_->hovered == presence.hovered &&
        reported_->keyboard == presence.keyboard && reported_->caps_lock == presence.caps_lock) {
        return;
    }
    reported_ = presence;
    sink_.presence(presence);
}

void WindowView::move_to(Pixel at, bool send_motion) {
    last_at_ = at;
    over_picture_ = in_picture(at);
    report();
    if (hovered() && send_motion) {
        osdrop_input input = blank(OSDROP_INPUT_POINTER);
        place(input, at);
        sink_.input(input);
    }
}

void WindowView::mouse_moved(Pixel at) {
    move_to(at, true);
}

void WindowView::mouse_left() {
    over_picture_ = false;
    report();
}

void WindowView::button(std::uint8_t button, bool down, Pixel at, Clock::time_point now) {
    move_to(at, false); // the button carries the position
    if (down ? !over_picture_ && buttons_.empty() : !buttons_.contains(button)) {
        return; // beside the picture, or the release of a press that was
    }
    osdrop_input input = blank(OSDROP_INPUT_BUTTON);
    place(input, at);
    input.button = button;
    input.action = down ? kDown : kUp;
    if (down) {
        const bool continues =
            last_press_ && last_press_->button == button &&
            now - last_press_->time <= clicks_.interval &&
            2 * std::int64_t{std::abs(at.x - last_press_->at.x)} <= clicks_.width &&
            2 * std::int64_t{std::abs(at.y - last_press_->at.y)} <= clicks_.height;
        const std::uint8_t count =
            continues ? static_cast<std::uint8_t>(std::min<int>(
                            last_press_->count + 1, std::numeric_limits<std::uint8_t>::max()))
                      : std::uint8_t{1};
        last_press_ = LastPress{.button = button, .at = at, .time = now, .count = count};
        buttons_.insert(button);
        input.click_count = count;
        sink_.input(input);
        return;
    }
    input.click_count =
        last_press_ && last_press_->button == button ? last_press_->count : std::uint8_t{1};
    buttons_.erase(button);
    sink_.input(input);
    report(); // the last button may have been held outside the picture
}

void WindowView::release_buttons() {
    while (!buttons_.empty()) {
        button(*buttons_.begin(), false, last_at_, {});
    }
}

void WindowView::wheel(Wheel wheel, Pixel at) {
    move_to(at, false);
    if (!hovered()) {
        return;
    }
    const LineScroll scroll = scroll_of(wheel);
    osdrop_input input = blank(OSDROP_INPUT_SCROLL);
    place(input, at);
    input.scroll_unit = kLines;
    input.dx = scroll.dx;
    input.dy = scroll.dy;
    sink_.input(input);
}

void WindowView::focused(std::uint8_t modifiers, bool caps_lock) {
    keyboard_ = true;
    caps_lock_ = caps_lock;
    report(modifiers);
}

void WindowView::unfocused() {
    keyboard_ = false;
    keys_.clear(); // the owner releases them
    report();
}

void WindowView::key(ScanCode scan, bool down) {
    const auto usage = usage_of(scan);
    if (!keyboard_ || !usage) {
        return;
    }
    osdrop_input input = blank(OSDROP_INPUT_KEY);
    input.page = usage->page;
    input.usage = usage->usage;
    if (down) {
        input.action = keys_.insert(scan).second ? kDown : kRepeat;
    } else {
        keys_.erase(scan); // one held as the window got the keyboard is not listed
        input.action = kUp;
    }
    sink_.input(input);
}

void WindowView::caps_lock(bool on) {
    caps_lock_ = on;
    if (keyboard_) {
        report();
    }
}

} // namespace osdrop::win
