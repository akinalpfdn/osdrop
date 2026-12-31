// Windows dragged across computers by their title bar (docs/PROTOCOL.md, "Window drags"): the parts
// of Control that carry one as the controller, hand it over where it is, and hold it where it goes.

#include "control/control.hpp"

namespace osdrop::control {

namespace {

std::int32_t coord(std::int64_t value) {
    return static_cast<std::int32_t>(value); // positions stay within kMaxCoord
}

} // namespace

// --- As the controller ---------------------------------------------------------------------------

bool Control::window_can_go(const DraggedWindow& window, const DeviceId& from,
                            const DeviceId& device) const {
    if (device == from || device == window.owner) {
        return true;
    }
    const auto peer = peers_.find(device);
    return window.owner == from && peer != peers_.end() && peer->second.shows_windows;
}

void Control::receive_window_offer(const DeviceId& device, const protocol::WindowDragOffer& offer) {
    if (!probe_ || probe_->device != device || probe_->probe_id != offer.probe_id) {
        return; // an answer nobody waits for any more
    }
    probe_.reset();
    if (!away_ || away_->device != device || !only_left_held()) {
        return; // the cursor or the button moved on meanwhile
    }
    carry_window(CarriedWindow{.drag_id = offer.drag_id,
                               .window = {.owner = offer.owner, .window_id = offer.window_id},
                               .from = device});
}

void Control::carry_window(std::optional<CarriedWindow> carried) {
    if (!carried && !carried_window_) {
        return;
    }
    carried_window_ = carried;
    refresh();
    update_lock();
}

void Control::hand_over_window(const DeviceId& target) {
    if (!carried_window_) {
        return;
    }
    if (carried_window_->from == self_) {
        take_window(target);
    } else {
        send(carried_window_->from,
             protocol::WindowDragTaken{.drag_id = carried_window_->drag_id, .target = target});
    }
}

// --- Where the window is -------------------------------------------------------------------------

void Control::window_drag_started(const DraggedWindow& window) {
    if (moved_window_ && moved_window_->window == window) {
        return;
    }
    last_drag_id_ = last_drag_id_ == UINT32_MAX ? 1 : last_drag_id_ + 1;
    moved_window_ = MovedWindow{.drag_id = last_drag_id_, .window = window};
}

void Control::window_drag_stopped() {
    moved_window_.reset();
    if (carried_window_ && carried_window_->from == self_) {
        carry_window(std::nullopt);
    }
}

void Control::receive_window_taken(const DeviceId& device, const protocol::WindowDragTaken& taken) {
    if (!controlled_ || controlled_->controller != device || !moved_window_ ||
        moved_window_->drag_id != taken.drag_id || taken.target == self_) {
        return; // the move ended meanwhile
    }
    // The platform ends the move, which includes the release: the Leave that follows must not
    // release the button at the edge, where the system would snap the window to it.
    static_cast<void>(controlled_->held.button(kDragButton, protocol::ButtonAction::Up));
    take_window(taken.target);
}

void Control::take_window(const DeviceId& target) {
    if (!moved_window_) {
        return;
    }
    const DraggedWindow window = moved_window_->window;
    moved_window_.reset();
    observer_.on_window_taken(window, target);
    let_window_go(); // it came with the cursor and leaves with it again
}

// --- Where the window goes -----------------------------------------------------------------------

void Control::hold_window(const DeviceId& controller) {
    let_window_go();
    held_window_ = HeldWindow{.controller = controller};
    observer_.on_window_held(true);
}

void Control::let_window_go() {
    if (held_window_) {
        held_window_.reset();
        observer_.on_window_held(false);
    }
}

bool Control::window_placed(Point at) {
    if (!held_window_ || held_window_->pressed) {
        return false; // let go before the window was there
    }
    held_window_->pressed = true;
    if (!controlled_) {
        return true;
    }
    // Recorded and injected here, in order with the release that may already be on its way.
    static_cast<void>(controlled_->held.button(kDragButton, protocol::ButtonAction::Down));
    observer_.on_inject(protocol::ButtonEvent{.control_id = controlled_->control_id,
                                              .button = kDragButton,
                                              .action = protocol::ButtonAction::Down,
                                              .click_count = 1,
                                              .x = coord(at.x),
                                              .y = coord(at.y)});
    observer_.on_inject(MoveCursor{.position = controlled_->position});
    return false;
}

} // namespace osdrop::control
