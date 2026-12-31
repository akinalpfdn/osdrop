#pragma once

// The picture of one shared window: a thread that decodes its H.264 frames (Media Foundation on
// D3D11), converts them to BGRA at their own size, and draws them into the window's flip-model
// swap chain at the client area's size (Direct2D, high-quality scaling, so text stays readable when
// it is made smaller). From Osplay's viewer stream, without its overlay and separate cursor.

#include <osdrop/win/window_view.hpp>

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>

namespace osdrop::engine::video {

class PictureThread {
public:
    /// Called on the picture's thread.
    struct Callbacks {
        std::function<void()> keyframe_needed; ///< a frame was lost or could not be decoded
        std::function<void()> failed; ///< this PC cannot show the picture; nothing more follows
    };

    /// Draws into `window`, which outlives this object.
    PictureThread(HWND window, win::PixelSize picture, win::PixelSize client, Callbacks callbacks);
    /// Waits for the thread; not to be called from a callback.
    ~PictureThread();
    PictureThread(const PictureThread&) = delete;
    PictureThread& operator=(const PictureThread&) = delete;
    PictureThread(PictureThread&&) = delete;
    PictureThread& operator=(PictureThread&&) = delete;

    // From any thread; none of them blocks.
    /// Copies the access unit and decodes it on the thread.
    void submit(std::span<const std::uint8_t> annexb, bool keyframe);
    /// The picture has another size from its next keyframe on.
    void set_picture(win::PixelSize picture);
    /// The client area changed: the last picture is drawn again at its size.
    void set_client(win::PixelSize client);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace osdrop::engine::video
