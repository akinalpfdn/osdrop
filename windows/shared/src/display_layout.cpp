#include <osdrop/win/display_layout.hpp>
#include <osdrop/win/window_stage.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

namespace osdrop::win {
namespace {

PixelSize size_of(const PixelRect& rect) {
    return {.width = rect.right - rect.left, .height = rect.bottom - rect.top};
}

PixelRect rect_at(Pixel place, PixelSize size) {
    return {.left = place.x,
            .top = place.y,
            .right = place.x + size.width,
            .bottom = place.y + size.height};
}

Pixel origin(const PixelRect& rect) {
    return {.x = rect.left, .y = rect.top};
}

/// At least in a corner.
bool touches_one(const PixelRect& rect, const std::vector<PixelRect>& others) {
    return std::ranges::any_of(others, [&](const PixelRect& other) {
        return rect.left <= other.right && rect.right >= other.left && rect.top <= other.bottom &&
               rect.bottom >= other.top;
    });
}

} // namespace

void DisplayLayout::changing(std::span<const ShownDisplay> now, Clock::time_point time) {
    look(now, time);
    changing_ = true;
}

void DisplayLayout::changed(Clock::time_point time) {
    changing_ = false;
    changed_ = time;
}

Pixel DisplayLayout::add(const std::wstring& name, PixelSize size) {
    const auto known = stages_.find(name);
    if (known == stages_.end() || size_of(known->second) != size) {
        stages_.erase(name);
        std::vector<PixelRect> others;
        others.reserve(stages_.size());
        for (const auto& [stage, rect] : stages_) {
            others.push_back(rect);
        }
        stages_[name] = place_for(size, std::move(others));
    }
    return origin(stages_.at(name));
}

void DisplayLayout::remove(const std::wstring& name) {
    if (stages_.erase(name) > 0) {
        close_gaps();
    }
}

std::map<std::wstring, PixelRect> DisplayLayout::moves(std::span<const ShownDisplay> now,
                                                       Clock::time_point time) {
    look(now, time);
    std::map<std::wstring, PixelRect> places;
    bool right = true;
    for (const ShownDisplay& display : now) {
        const auto& belongs = display.stage ? stages_ : own_;
        const auto found = belongs.find(display.name);
        if (found == belongs.end()) {
            continue; // a stage that is not set up yet, or one that is leaving
        }
        places[display.name] = found->second;
        // The size of the user's displays is theirs.
        right = right && (display.stage ? found->second == display.rect
                                        : origin(found->second) == origin(display.rect));
    }
    if (right || std::ranges::equal(now, tried_)) {
        return {};
    }
    return places;
}

void DisplayLayout::tried(std::span<const ShownDisplay> now) {
    tried_.assign(now.begin(), now.end());
}

/// Learns where the user's displays belong. While Windows rearranges, only new ones count.
void DisplayLayout::look(std::span<const ShownDisplay> now, Clock::time_point time) {
    const bool settling = changing_ || (changed_ && time - *changed_ < kSettling);
    std::map<std::wstring, PixelRect> own;
    for (const ShownDisplay& display : now) {
        if (!display.stage) {
            own[display.name] = display.rect;
        }
    }
    if (settling) {
        own_.merge(own);
        return;
    }
    if (own == own_) {
        return;
    }
    own_ = std::move(own);
    close_gaps();
}

std::vector<PixelRect> DisplayLayout::own_rects() const {
    std::vector<PixelRect> rects;
    rects.reserve(own_.size());
    for (const auto& [name, rect] : own_) {
        rects.push_back(rect);
    }
    return rects;
}

/// Off a corner of the user's displays, or of them and the stages together, where Windows leaves
/// it; where there is none, at least where it touches the others in no more than a corner.
PixelRect DisplayLayout::place_for(PixelSize size, std::vector<PixelRect> stages) const {
    std::vector<PixelRect> others = own_rects();
    std::vector<Pixel> corners = stage_places(size, others);
    others.insert(others.end(), stages.begin(), stages.end());
    std::ranges::copy(stage_places(size, others), std::back_inserter(corners));
    for (const auto good : {stands_clear, stands_apart}) {
        for (const Pixel corner : corners) {
            if (good(rect_at(corner, size), others)) {
                return rect_at(corner, size);
            }
        }
    }
    return rect_at(corners.empty() ? Pixel{} : corners.front(), size);
}

/// Gives a new place to every stage that the user's displays are in the way of, or that no longer
/// hangs together with them: Windows would move it.
void DisplayLayout::close_gaps() {
    std::vector<PixelRect> placed;
    std::vector<PixelRect> all = own_rects();
    std::vector<PixelRect*> left;
    for (auto& [name, rect] : stages_) {
        left.push_back(&rect); // NOLINT(performance-inefficient-vector-operation): five at most
    }
    while (!left.empty()) {
        auto next = std::ranges::find_if(left, [&](const PixelRect* rect) {
            return touches_one(*rect, all) && stands_apart(*rect, all);
        });
        if (next == left.end()) {
            next = left.begin();
            **next = place_for(size_of(**next), placed);
        }
        placed.push_back(**next);
        all.push_back(**next);
        left.erase(next);
    }
}

} // namespace osdrop::win
