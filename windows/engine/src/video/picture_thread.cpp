#include "video/picture_thread.hpp"

#include "video/media_thread_scope.hpp"
#include "video/mf_h264_decoder.hpp"

#include <d2d1_1.h>
#include <d3d11_4.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace osdrop::engine::video {
namespace {

using Microsoft::WRL::ComPtr;

/// More frames than this waiting: the decoder fell behind and starts over from a keyframe.
constexpr std::size_t kQueueLimit = 30;
/// The longest wait for the display to take the last picture, so a hidden window never blocks.
constexpr DWORD kPresentWaitMilliseconds = 100;
constexpr DXGI_RATIONAL kFrameRate{.Numerator = 60, .Denominator = 1};
constexpr float kDpi = 96.0F; // one Direct2D unit per pixel

struct QueuedUnit {
    std::vector<std::uint8_t> annexb;
    bool keyframe = false;
};

/// The sizes a drawing pass uses, taken together.
struct Sizes {
    win::PixelSize picture;
    win::PixelSize client;
};

UINT unsigned_of(std::int32_t value) {
    return static_cast<UINT>(std::max(value, 1));
}

} // namespace

class PictureThread::Impl {
public:
    Impl(HWND window, win::PixelSize picture, win::PixelSize client, Callbacks callbacks)
        : window_(window), callbacks_(std::move(callbacks)),
          wanted_{.picture = picture, .client = client}, thread_([this] { run(); }) {}

    ~Impl() {
        try {
            {
                const std::scoped_lock lock(mutex_);
                stopping_ = true;
            }
            changed_.notify_all();
            answer_messages_until_ended();
            thread_.join();
        } catch (...) {
            std::terminate(); // the thread cannot be left running behind its owner
        }
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    void submit(std::span<const std::uint8_t> annexb, bool keyframe) {
        {
            const std::scoped_lock lock(mutex_);
            if (queue_.size() >= kQueueLimit) {
                queue_.clear();
                start_over_ = true;
            }
            queue_.push_back({.annexb = {annexb.begin(), annexb.end()}, .keyframe = keyframe});
        }
        changed_.notify_all();
    }

    void set_picture(win::PixelSize picture) {
        {
            const std::scoped_lock lock(mutex_);
            if (wanted_.picture == picture) {
                return;
            }
            // Frames travel apart from this news: the first of the new size may have been decoded
            // already, as if it had the old one. Another keyframe settles it.
            wanted_.picture = picture;
            start_over_ = true;
        }
        changed_.notify_all();
    }

    void set_client(win::PixelSize client) {
        {
            const std::scoped_lock lock(mutex_);
            wanted_.client = client;
            client_changed_ = true;
        }
        changed_.notify_all();
    }

private:
    /// DXGI may send messages to the window from the picture's thread, and waits for the answer:
    /// the window's thread, which is the one that waits here, has to go on giving it.
    void answer_messages_until_ended() {
        HANDLE thread = thread_.native_handle();
        while (MsgWaitForMultipleObjectsEx(1, &thread, INFINITE, QS_SENDMESSAGE, 0) ==
               WAIT_OBJECT_0 + 1) {
            MSG message{};
            PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        }
    }

    void run() {
        const MediaThreadScope scope;
        if (!scope.ready() || !initialize()) {
            release();
            callbacks_.failed();
            return;
        }
        while (step()) {
            if (!device_lost_) {
                continue;
            }
            // The graphics driver restarted or its adapter went away: everything is made again.
            release();
            device_lost_ = false;
            if (!initialize()) {
                release();
                callbacks_.failed();
                return;
            }
            wait_for_keyframe();
        }
        release();
    }

    /// Drops frames until a keyframe, and asks for one; core repeats the request until it comes.
    void wait_for_keyframe() {
        waiting_for_keyframe_ = true;
        callbacks_.keyframe_needed();
    }

    /// Waits for work and does one piece of it; false when the thread is to end.
    bool step() {
        std::optional<QueuedUnit> unit;
        bool redraw = false;
        bool start_over = false;
        {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, [this] {
                return stopping_ || !queue_.empty() || client_changed_ || start_over_;
            });
            if (stopping_) {
                return false;
            }
            if (std::exchange(client_changed_, false)) {
                sizes_.client = wanted_.client;
                redraw = true;
            }
            start_over = std::exchange(start_over_, false);
            if (!queue_.empty()) {
                unit = std::move(queue_.front());
                queue_.pop_front();
                more_waiting_ = !queue_.empty();
                next_picture_ = wanted_.picture;
            }
        }
        if (redraw) {
            resize();
            draw();
        }
        if (start_over) {
            wait_for_keyframe();
        }
        if (unit && (unit->keyframe || !waiting_for_keyframe_)) {
            decode(*unit);
        }
        return true;
    }

    void decode(const QueuedUnit& unit) {
        if (unit.keyframe && next_picture_ != sizes_.picture) {
            sizes_.picture = next_picture_;
            release_picture();
            decoder_ = make_decoder();
        }
        if (decoder_ != nullptr && decoder_->decode(unit.annexb)) {
            waiting_for_keyframe_ = false;
            return;
        }
        if (FAILED(device_->GetDeviceRemovedReason())) {
            device_lost_ = true; // run() starts over
            return;
        }
        wait_for_keyframe();
    }

    // --- Setup -----------------------------------------------------------------------------------

    bool initialize() {
        {
            const std::scoped_lock lock(mutex_);
            sizes_ = wanted_;
            next_picture_ = wanted_.picture;
        }
        if (FAILED(D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0,
                D3D11_SDK_VERSION, &device_, nullptr, &context_))) {
            return false;
        }
        ComPtr<ID3D11Multithread> multithread;
        if (SUCCEEDED(device_.As(&multithread))) {
            multithread->SetMultithreadProtected(TRUE); // the decoder uses the device too
        }
        if (FAILED(device_.As(&video_device_)) || FAILED(context_.As(&video_context_)) ||
            !create_swap_chain() || !create_drawing()) {
            return false;
        }
        decoder_ = make_decoder();
        return decoder_ != nullptr;
    }

    std::unique_ptr<MfH264Decoder> make_decoder() {
        return MfH264Decoder::create(
            device_.Get(), unsigned_of(sizes_.picture.width), unsigned_of(sizes_.picture.height),
            [this](ID3D11Texture2D* texture, UINT slice) { decoded(texture, slice); });
    }

    bool create_swap_chain() {
        ComPtr<IDXGIDevice> dxgi_device;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(device_.As(&dxgi_device)) || FAILED(dxgi_device->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
            return false;
        }
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = unsigned_of(sizes_.client.width);
        desc.Height = unsigned_of(sizes_.client.height);
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_NONE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        desc.Flags = kSwapChainFlags;
        ComPtr<IDXGISwapChain1> swap_chain;
        if (FAILED(factory->CreateSwapChainForHwnd(device_.Get(), window_, &desc, nullptr, nullptr,
                                                   &swap_chain)) ||
            FAILED(swap_chain.As(&swap_chain_)) || FAILED(swap_chain_->SetMaximumFrameLatency(1))) {
            return false;
        }
        static_cast<void>(factory->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER));
        waitable_ = swap_chain_->GetFrameLatencyWaitableObject();
        return true;
    }

    bool create_drawing() {
        ComPtr<IDXGIDevice> dxgi_device;
        ComPtr<ID2D1Device> draw_device;
        // Multithreaded: the decoder uses the same D3D11 device from Media Foundation's threads.
        return SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
                                           draw_factory_.GetAddressOf())) &&
               SUCCEEDED(device_.As(&dxgi_device)) &&
               SUCCEEDED(draw_factory_->CreateDevice(dxgi_device.Get(), &draw_device)) &&
               SUCCEEDED(draw_device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
                                                          &draw_context_));
    }

    /// Media Foundation and COM objects go before this thread leaves its apartment.
    void release() {
        decoder_.reset();
        release_picture();
        if (draw_context_ != nullptr) {
            draw_context_->SetTarget(nullptr);
        }
        target_.Reset();
        draw_context_.Reset();
        draw_factory_.Reset();
        swap_chain_.Reset();
        if (context_ != nullptr) {
            // The window takes another swap chain only once this one is really gone.
            context_->ClearState();
            context_->Flush();
        }
        video_context_.Reset();
        video_device_.Reset();
        context_.Reset();
        device_.Reset();
        if (waitable_ != nullptr) {
            CloseHandle(waitable_);
            waitable_ = nullptr;
        }
    }

    void release_picture() {
        picture_bitmap_.Reset();
        picture_.Reset();
        processor_.Reset();
        enumerator_.Reset();
        has_picture_ = false;
    }

    // --- Pictures --------------------------------------------------------------------------------

    /// A decoded picture: kept as BGRA, so a resized window can draw it again, and drawn unless a
    /// newer one waits.
    void decoded(ID3D11Texture2D* texture, UINT slice) {
        if (!create_picture() || !convert(texture, slice)) {
            return;
        }
        has_picture_ = true;
        if (!more_waiting_) {
            draw();
        }
    }

    bool create_picture() {
        if (picture_ != nullptr) {
            return true;
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = unsigned_of(sizes_.picture.width);
        desc.Height = unsigned_of(sizes_.picture.height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<IDXGISurface> surface;
        const D2D1_BITMAP_PROPERTIES1 properties = bitmap_properties(D2D1_BITMAP_OPTIONS_NONE);
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &picture_)) ||
            FAILED(picture_.As(&surface)) ||
            FAILED(draw_context_->CreateBitmapFromDxgiSurface(surface.Get(), &properties,
                                                              &picture_bitmap_))) {
            release_picture();
            return false;
        }
        return true;
    }

    static D2D1_BITMAP_PROPERTIES1 bitmap_properties(D2D1_BITMAP_OPTIONS options) {
        return {.pixelFormat = {.format = DXGI_FORMAT_B8G8R8A8_UNORM,
                                .alphaMode = D2D1_ALPHA_MODE_IGNORE},
                .dpiX = kDpi,
                .dpiY = kDpi,
                .bitmapOptions = options,
                .colorContext = nullptr};
    }

    /// NV12 (BT.709, video range) to BGRA at the picture's own size.
    bool convert(ID3D11Texture2D* source, UINT slice) {
        if (processor_ == nullptr && !create_processor(source)) {
            return false;
        }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC input_desc{};
        input_desc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): D3D11 API
        input_desc.Texture2D.ArraySlice = slice;
        ComPtr<ID3D11VideoProcessorInputView> input;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC output_desc{};
        output_desc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11VideoProcessorOutputView> output;
        if (FAILED(video_device_->CreateVideoProcessorInputView(source, enumerator_.Get(),
                                                                &input_desc, &input)) ||
            FAILED(video_device_->CreateVideoProcessorOutputView(picture_.Get(), enumerator_.Get(),
                                                                 &output_desc, &output))) {
            return false;
        }
        // The decoder pads its textures; only the picture's area counts.
        const RECT area{
            .left = 0, .top = 0, .right = sizes_.picture.width, .bottom = sizes_.picture.height};
        video_context_->VideoProcessorSetStreamSourceRect(processor_.Get(), 0, TRUE, &area);
        video_context_->VideoProcessorSetStreamDestRect(processor_.Get(), 0, TRUE, &area);
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = input.Get();
        return SUCCEEDED(
            video_context_->VideoProcessorBlt(processor_.Get(), output.Get(), 0, 1, &stream));
    }

    bool create_processor(ID3D11Texture2D* source) {
        D3D11_TEXTURE2D_DESC source_desc{};
        source->GetDesc(&source_desc);
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc{};
        desc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        desc.InputFrameRate = kFrameRate;
        desc.InputWidth = source_desc.Width;
        desc.InputHeight = source_desc.Height;
        desc.OutputFrameRate = kFrameRate;
        desc.OutputWidth = unsigned_of(sizes_.picture.width);
        desc.OutputHeight = unsigned_of(sizes_.picture.height);
        desc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(video_device_->CreateVideoProcessorEnumerator(&desc, &enumerator_)) ||
            FAILED(video_device_->CreateVideoProcessor(enumerator_.Get(), 0, &processor_))) {
            processor_.Reset();
            enumerator_.Reset();
            return false;
        }
        // The driver must not "improve" text.
        video_context_->VideoProcessorSetStreamAutoProcessingMode(processor_.Get(), 0, FALSE);
        video_context_->VideoProcessorSetStreamFrameFormat(processor_.Get(), 0,
                                                           D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        ComPtr<ID3D11VideoContext1> context1;
        if (SUCCEEDED(video_context_.As(&context1))) {
            context1->VideoProcessorSetStreamColorSpace1(
                processor_.Get(), 0, DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
            context1->VideoProcessorSetOutputColorSpace1(processor_.Get(),
                                                         DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        }
        return true;
    }

    // --- Drawing ---------------------------------------------------------------------------------

    void resize() {
        if (sizes_.client.width <= 0 || sizes_.client.height <= 0) {
            return; // minimised: the buffers wait for the window to come back
        }
        draw_context_->SetTarget(nullptr);
        target_.Reset();
        check(swap_chain_->ResizeBuffers(0, unsigned_of(sizes_.client.width),
                                         unsigned_of(sizes_.client.height), DXGI_FORMAT_UNKNOWN,
                                         kSwapChainFlags));
    }

    /// The last picture, centred in the client area at the largest size that fits.
    void draw() {
        if (!has_picture_ || device_lost_ || sizes_.client.width <= 0 ||
            sizes_.client.height <= 0 || !create_target()) {
            return;
        }
        if (waitable_ != nullptr) {
            // At most one picture waits for the display.
            WaitForSingleObjectEx(waitable_, kPresentWaitMilliseconds, TRUE);
        }
        const win::ViewRect shown = win::fit_picture(sizes_.picture, sizes_.client);
        const D2D1_RECT_F destination{.left = static_cast<float>(shown.left),
                                      .top = static_cast<float>(shown.top),
                                      .right = static_cast<float>(shown.right),
                                      .bottom = static_cast<float>(shown.bottom)};
        const bool same_size = shown.right - shown.left == sizes_.picture.width &&
                               shown.bottom - shown.top == sizes_.picture.height;
        const D2D1_COLOR_F black{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
        draw_context_->SetTarget(target_.Get());
        draw_context_->BeginDraw();
        draw_context_->Clear(&black);
        draw_context_->DrawBitmap(picture_bitmap_.Get(), &destination, 1.0F,
                                  same_size ? D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                            : D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,
                                  nullptr, nullptr);
        const HRESULT drawn = draw_context_->EndDraw();
        draw_context_->SetTarget(nullptr);
        if (drawn == D2DERR_RECREATE_TARGET) {
            device_lost_ = true;
            return;
        }
        check(swap_chain_->Present(0, 0));
    }

    bool create_target() {
        if (target_ != nullptr) {
            return true;
        }
        ComPtr<IDXGISurface> surface;
        const D2D1_BITMAP_PROPERTIES1 properties =
            bitmap_properties(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW);
        // The flip model's buffer 0 always names the buffer being drawn, so one target serves
        // every picture.
        return SUCCEEDED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&surface))) &&
               SUCCEEDED(draw_context_->CreateBitmapFromDxgiSurface(surface.Get(), &properties,
                                                                    &target_));
    }

    void check(HRESULT result) {
        if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET) {
            device_lost_ = true;
        }
    }

    static constexpr UINT kSwapChainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    HWND window_;
    Callbacks callbacks_;

    // The picture's thread only.
    Sizes sizes_;
    win::PixelSize next_picture_;
    bool waiting_for_keyframe_ = true;
    bool more_waiting_ = false;
    bool device_lost_ = false;
    bool has_picture_ = false;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11VideoDevice> video_device_;
    ComPtr<ID3D11VideoContext> video_context_;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator_;
    ComPtr<ID3D11VideoProcessor> processor_;
    ComPtr<IDXGISwapChain2> swap_chain_;
    HANDLE waitable_ = nullptr;
    std::unique_ptr<MfH264Decoder> decoder_;
    ComPtr<ID3D11Texture2D> picture_;
    ComPtr<ID2D1Factory1> draw_factory_;
    ComPtr<ID2D1DeviceContext> draw_context_;
    ComPtr<ID2D1Bitmap1> picture_bitmap_;
    ComPtr<ID2D1Bitmap1> target_;

    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<QueuedUnit> queue_;
    Sizes wanted_;
    bool client_changed_ = false;
    bool start_over_ = false;
    bool stopping_ = false;
    std::thread thread_; // declared last: started when everything else exists
};

PictureThread::PictureThread(HWND window, win::PixelSize picture, win::PixelSize client,
                             Callbacks callbacks)
    : impl_(std::make_unique<Impl>(window, picture, client, std::move(callbacks))) {}

PictureThread::~PictureThread() = default;

void PictureThread::submit(std::span<const std::uint8_t> annexb, bool keyframe) {
    impl_->submit(annexb, keyframe);
}

void PictureThread::set_picture(win::PixelSize picture) {
    impl_->set_picture(picture);
}

void PictureThread::set_client(win::PixelSize client) {
    impl_->set_client(client);
}

} // namespace osdrop::engine::video
