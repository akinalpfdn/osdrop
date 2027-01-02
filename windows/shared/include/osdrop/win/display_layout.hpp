#pragma once

// Where the displays belong while windows are shared (DEVPLAN Phase 26). Windows rearranges all of
// them when a virtual monitor ("stage") comes or goes, the user's own included: those go back to
// where they were, and the stages form a diagonal row off a corner of the desktop. Portable and
// unit tested; the engine reads the displays and moves them.

#include <osdrop/win/pointer.hpp>
#include <osdrop/win/screens.hpp>
#include <osdrop/win/window_view.hpp>

#include <chrono>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace osdrop::win {

struct ShownDisplay {
    std::wstring name; ///< \\.\DISPLAY1
    PixelRect rect;
    bool stage = false; ///< one of Osdrop's virtual monitors
    bool operator==(const ShownDisplay&) const = default;
};

class DisplayLayout {
public:
    using Clock = std::chrono::steady_clock;
    /// Windows goes on rearranging for about a second after a stage came or went. What moves later
    /// was moved by the user or another program, and stays.
    static constexpr std::chrono::milliseconds kSettling{3000};

    /// A stage is about to come or go; `now` is how the displays stand. Until changed(), whatever
    /// moves was moved by Windows.
    void changing(std::span<const ShownDisplay> now, Clock::time_point time);
    /// It came or went, or did not.
    void changed(Clock::time_point time);
    /// The place for a stage of this size; `name` may have had one before.
    Pixel add(const std::wstring& name, PixelSize size);
    /// Those further out in the row move up.
    void remove(const std::wstring& name);

    /// Where each display belongs, by name; empty when all are there, or when the last try led to
    /// just this.
    [[nodiscard]] std::map<std::wstring, PixelRect> moves(std::span<const ShownDisplay> now,
                                                          Clock::time_point time);
    /// After a try: how the displays stand now.
    void tried(std::span<const ShownDisplay> now);

private:
    void look(std::span<const ShownDisplay> now, Clock::time_point time);
    [[nodiscard]] std::vector<PixelRect> own_rects() const;
    [[nodiscard]] PixelRect place_for(PixelSize size, std::vector<PixelRect> stages) const;
    void close_gaps();

    std::map<std::wstring, PixelRect> own_; ///< the user's displays where they belong
    std::map<std::wstring, PixelRect> stages_;
    bool changing_ = false;
    std::optional<Clock::time_point> changed_;
    std::vector<ShownDisplay> tried_;
};

} // namespace osdrop::win
