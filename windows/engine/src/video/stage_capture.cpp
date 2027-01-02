#include "video/stage_capture.hpp"

#include "video/media_thread_scope.hpp"
#include "video/mf_h264_encoder.hpp"
#include "video/nv12_converter.hpp"

#include <osdrop/win/frame_pacer.hpp>

#include <windows.h>

#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <timeapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <exception>
#include <format>
#include <future>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

namespace osdrop::engine::video {

using Microsoft::WRL::ComPtr;

namespace {

/// NV12 textures in rotation: the encoder may still read one while the next is converted.
constexpr std::size_t kNv12Ring = MfH264Encoder::kMaxPendingInputs + 4;
constexpr std::uint32_t kFramesPerSecond = 60;
/// As on the Mac: 0.1 bit per pixel and frame, within these.
constexpr std::int64_t kPixelsPerBit = 10;
constexpr std::int64_t kLeastKbps = 2'000;
constexpr std::int64_t kMostKbps = 80'000;

/// Waits for a new image, and how often the encoder is asked while it works on one.
constexpr UINT kIdleAcquireMilliseconds = 16;
constexpr UINT kEncoderPollMilliseconds = 1;
constexpr std::int64_t kEncoderBusyMilliseconds = 40;
/// While the display cannot be duplicated (secure desktop, another mode): the next try, and how
/// long the display itself may be gone.
constexpr ULONGLONG kRetryMilliseconds = 100;
constexpr DWORD kRetrySleepMilliseconds = 10;
constexpr ULONGLONG kGoneMilliseconds = 5'000;

std::int64_t performance_counter() {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

std::uint32_t bitrate_kbps(win::PixelSize picture) {
    const std::int64_t bits =
        std::int64_t{picture.width} * picture.height * kFramesPerSecond / kPixelsPerBit;
    return static_cast<std::uint32_t>(std::clamp(bits / 1000, kLeastKbps, kMostKbps));
}

/// 1 ms waits while a window is shared; Windows otherwise rounds them up to 15.6 ms.
class PreciseWaits {
public:
    PreciseWaits() : active_(timeBeginPeriod(1) == TIMERR_NOERROR) {}
    ~PreciseWaits() {
        if (active_) {
            timeEndPeriod(1);
        }
    }
    PreciseWaits(const PreciseWaits&) = delete;
    PreciseWaits& operator=(const PreciseWaits&) = delete;
    PreciseWaits(PreciseWaits&&) = delete;
    PreciseWaits& operator=(PreciseWaits&&) = delete;

private:
    bool active_;
};

ComPtr<IDXGIOutput1> output_of(IDXGIAdapter* adapter, const std::wstring& gdi_name) {
    ComPtr<IDXGIOutput> output;
    for (UINT i = 0; adapter->EnumOutputs(i, output.ReleaseAndGetAddressOf()) == S_OK; ++i) {
        DXGI_OUTPUT_DESC desc{};
        ComPtr<IDXGIOutput1> found;
        if (SUCCEEDED(output->GetDesc(&desc)) && gdi_name == std::data(desc.DeviceName) &&
            SUCCEEDED(output.As(&found))) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

class StageCapture::Worker {
public:
    Worker(StageCapture& owner, std::wstring gdi_name, win::PixelSize picture, Callbacks callbacks)
        : owner_(&owner), gdi_name_(std::move(gdi_name)), picture_(picture),
          callbacks_(std::move(callbacks)) {}

    [[nodiscard]] bool initialize();
    void run();

private:
    [[nodiscard]] bool open_device();
    [[nodiscard]] bool make_textures();
    /// One round; false once the capture has failed.
    [[nodiscard]] bool step();
    [[nodiscard]] bool duplicate();
    [[nodiscard]] bool wait_for_duplication();
    [[nodiscard]] UINT acquire_timeout() const;
    /// Whether the new image differs in the picture; the taskbar below it does not count.
    [[nodiscard]] bool changed(const DXGI_OUTDUPL_FRAME_INFO& info);
    [[nodiscard]] bool keep_image(IDXGIResource* resource);
    [[nodiscard]] bool encode_if_due();
    [[nodiscard]] std::uint64_t time_us(std::int64_t counter) const;

    StageCapture* owner_;
    std::wstring gdi_name_;
    win::PixelSize picture_;
    Callbacks callbacks_;
    ComPtr<IDXGIFactory1> factory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<IDXGIOutput1> output_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGIOutputDuplication> duplication_;
    ComPtr<ID3D11Texture2D> desktop_; ///< the last image, encoded again for a keyframe
    D3D11_TEXTURE2D_DESC desktop_desc_{};
    std::array<ComPtr<ID3D11Texture2D>, kNv12Ring> nv12_{};
    std::size_t next_slot_ = 0;
    std::unique_ptr<Nv12Converter> converter_;
    std::unique_ptr<MfH264Encoder> encoder_;
    std::int64_t frequency_ = 1;
    win::FramePacer pacer_{1};
    std::int64_t captured_at_ = 0; ///< of the newest image
    std::int64_t submitted_at_ = 0;
    bool fresh_ = true; ///< the next image is a new duplication's first
    std::vector<std::byte> metadata_;
    ULONGLONG next_try_ = 0;
    std::optional<ULONGLONG> gone_since_;
};

bool StageCapture::Worker::initialize() {
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    frequency_ = std::max<std::int64_t>(frequency.QuadPart, 1);
    pacer_ = win::FramePacer(frequency_ / kFramesPerSecond);
    if (!open_device() || !make_textures()) {
        callbacks_.log("A shared window's monitor cannot be captured");
        return false;
    }
    converter_ = std::make_unique<Nv12Converter>(
        device_, context_, static_cast<std::uint32_t>(picture_.width),
        static_cast<std::uint32_t>(picture_.height), kFramesPerSecond);
    encoder_ = MfH264Encoder::create(
        device_.Get(),
        {.picture = picture_,
         .frames_per_second = kFramesPerSecond,
         .bitrate_kbps = bitrate_kbps(picture_)},
        [this](std::span<const std::uint8_t> annexb, bool keyframe, std::int64_t sample_time) {
            // Sample times carry the capture time in 100 ns units.
            callbacks_.frame(annexb, keyframe, static_cast<std::uint64_t>(sample_time / 10));
        },
        [this](const std::string& message) { callbacks_.log(message.c_str()); });
    return encoder_ != nullptr && duplicate();
}

bool StageCapture::Worker::open_device() {
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory_)))) {
        return false;
    }
    for (UINT i = 0; factory_->EnumAdapters1(i, adapter_.ReleaseAndGetAddressOf()) == S_OK; ++i) {
        output_ = output_of(adapter_.Get(), gdi_name_);
        if (output_ != nullptr) {
            break;
        }
    }
    constexpr std::array<D3D_FEATURE_LEVEL, 2> kLevels{D3D_FEATURE_LEVEL_11_1,
                                                       D3D_FEATURE_LEVEL_11_0};
    // The adapter is given, so the driver type must be UNKNOWN.
    if (output_ == nullptr ||
        FAILED(D3D11CreateDevice(
            adapter_.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, kLevels.data(),
            static_cast<UINT>(kLevels.size()), D3D11_SDK_VERSION, &device_, nullptr, &context_))) {
        return false;
    }
    // Media Foundation uses the device from its own threads.
    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(device_.As(&multithread))) {
        multithread->SetMultithreadProtected(TRUE);
    }
    return true;
}

bool StageCapture::Worker::make_textures() {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(picture_.width);
    desc.Height = static_cast<UINT>(picture_.height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_NV12;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    return std::ranges::all_of(nv12_, [&](ComPtr<ID3D11Texture2D>& texture) {
        return SUCCEEDED(device_->CreateTexture2D(&desc, nullptr, &texture));
    });
}

void StageCapture::Worker::run() {
    while (!owner_->stopping_) {
        if (!step()) {
            callbacks_.log("The capture of a shared window failed");
            callbacks_.failed();
            return;
        }
    }
}

bool StageCapture::Worker::step() {
    if (duplication_ == nullptr) {
        return wait_for_duplication() && encoder_->poll();
    }
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const HRESULT acquired = duplication_->AcquireNextFrame(acquire_timeout(), &info, &resource);
    if (acquired == DXGI_ERROR_DEVICE_REMOVED || acquired == DXGI_ERROR_DEVICE_RESET) {
        return false;
    }
    if (FAILED(acquired) && acquired != DXGI_ERROR_WAIT_TIMEOUT) {
        duplication_.Reset(); // another mode, or the secure desktop (UAC, lock screen)
        return true;
    }
    if (SUCCEEDED(acquired)) {
        if (changed(info) && keep_image(resource.Get())) {
            pacer_.on_new_image();
            captured_at_ = info.LastPresentTime.QuadPart != 0 ? info.LastPresentTime.QuadPart
                                                              : performance_counter();
        }
        static_cast<void>(duplication_->ReleaseFrame()); // a lost duplication shows next time
    }
    return encode_if_due() && encoder_->poll();
}

bool StageCapture::Worker::duplicate() {
    const HRESULT result = output_->DuplicateOutput(device_.Get(), &duplication_);
    if (SUCCEEDED(result)) {
        gone_since_.reset();
        fresh_ = true;
        return true;
    }
    duplication_.Reset();
    if (result == E_ACCESSDENIED || result == DXGI_ERROR_SESSION_DISCONNECTED) {
        gone_since_.reset(); // the secure desktop is up, for as long as its user wants
        return false;
    }
    if (const auto found = output_of(adapter_.Get(), gdi_name_); found != nullptr) {
        output_ = found; // another mode may have replaced it
    }
    if (!gone_since_) {
        gone_since_ = GetTickCount64();
    }
    return false;
}

bool StageCapture::Worker::wait_for_duplication() {
    if (GetTickCount64() >= next_try_ && !duplicate()) {
        next_try_ = GetTickCount64() + kRetryMilliseconds;
    }
    if (duplication_ == nullptr) {
        Sleep(kRetrySleepMilliseconds);
    }
    return !gone_since_ || GetTickCount64() - *gone_since_ < kGoneMilliseconds;
}

UINT StageCapture::Worker::acquire_timeout() const {
    const std::int64_t now = performance_counter();
    // Up again when a waiting image is due, also when nothing else changes.
    if (const auto wait = pacer_.wait(now)) {
        return static_cast<UINT>(((*wait * 1000) + frequency_ - 1) / frequency_);
    }
    const bool encoder_works = now - submitted_at_ < frequency_ * kEncoderBusyMilliseconds / 1000;
    return encoder_works ? kEncoderPollMilliseconds : kIdleAcquireMilliseconds;
}

bool StageCapture::Worker::changed(const DXGI_OUTDUPL_FRAME_INFO& info) {
    if (std::exchange(fresh_, false) || desktop_ == nullptr) {
        return true; // all of it, whatever changed
    }
    if (info.LastPresentTime.QuadPart == 0) {
        return false; // only the pointer
    }
    if (info.TotalMetadataBufferSize == 0) {
        return false;
    }
    const auto in_picture = [this](const RECT& rect) {
        return rect.left < picture_.width && rect.top < picture_.height && rect.right > 0 &&
               rect.bottom > 0;
    };
    metadata_.resize(info.TotalMetadataBufferSize);
    UINT used = 0;
    auto* moves = reinterpret_cast<DXGI_OUTDUPL_MOVE_RECT*>(metadata_.data());
    if (FAILED(
            duplication_->GetFrameMoveRects(static_cast<UINT>(metadata_.size()), moves, &used)) ||
        std::any_of(
            moves, moves + (used / sizeof(DXGI_OUTDUPL_MOVE_RECT)),
            [&](const DXGI_OUTDUPL_MOVE_RECT& move) { return in_picture(move.DestinationRect); })) {
        return true;
    }
    auto* dirty = reinterpret_cast<RECT*>(metadata_.data());
    return FAILED(duplication_->GetFrameDirtyRects(static_cast<UINT>(metadata_.size()), dirty,
                                                   &used)) ||
           std::any_of(dirty, dirty + (used / sizeof(RECT)), in_picture);
}

bool StageCapture::Worker::keep_image(IDXGIResource* resource) {
    ComPtr<ID3D11Texture2D> image;
    if (resource == nullptr || FAILED(resource->QueryInterface(IID_PPV_ARGS(&image)))) {
        return false;
    }
    D3D11_TEXTURE2D_DESC desc{};
    image->GetDesc(&desc);
    if (desktop_ == nullptr || desc.Width != desktop_desc_.Width ||
        desc.Height != desktop_desc_.Height || desc.Format != desktop_desc_.Format) {
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.SampleDesc = {.Count = 1, .Quality = 0};
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = 0;
        desc.MiscFlags = 0;
        desktop_.Reset();
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &desktop_))) {
            return false;
        }
        desktop_desc_ = desc;
    }
    // A copy, so the image can be released at once and encoded again later.
    context_->CopyResource(desktop_.Get(), image.Get());
    return true;
}

bool StageCapture::Worker::encode_if_due() {
    if (desktop_ == nullptr) {
        return true; // a wanted keyframe waits for the first image
    }
    const bool keyframe = owner_->keyframe_requested_.exchange(false);
    const std::int64_t now = performance_counter();
    if (!pacer_.should_encode(now, keyframe)) {
        return true;
    }
    // A keyframe of a still window sends the last image again, as of now.
    const std::int64_t captured = pacer_.wait(now).has_value() ? captured_at_ : now;
    ID3D11Texture2D* slot = nv12_.at(next_slot_).Get();
    next_slot_ = (next_slot_ + 1) % nv12_.size();
    if (!converter_->convert(desktop_.Get(), slot)) {
        if (std::cmp_greater_equal(desktop_desc_.Width, picture_.width) &&
            std::cmp_greater_equal(desktop_desc_.Height, picture_.height)) {
            return false;
        }
        // Too small while the displays change: the image of the next mode counts.
        desktop_.Reset();
        owner_->keyframe_requested_ = owner_->keyframe_requested_ || keyframe;
        return true;
    }
    encoder_->submit(slot, static_cast<std::int64_t>(time_us(captured)) * 10, keyframe);
    submitted_at_ = now;
    pacer_.encoded(now);
    return true;
}

std::uint64_t StageCapture::Worker::time_us(std::int64_t counter) const {
    // Core's clock; the age keeps its meaning across the two.
    const std::int64_t age =
        std::max<std::int64_t>(performance_counter() - counter, 0) * 1'000'000 / frequency_;
    const std::int64_t now = std::chrono::duration_cast<std::chrono::microseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
    return static_cast<std::uint64_t>(std::max<std::int64_t>(now - age, 0));
}

std::unique_ptr<win::WindowPicture>
StageCapture::start(const std::wstring& gdi_name, win::PixelSize picture, Callbacks callbacks) {
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): the constructor is private
    std::unique_ptr<StageCapture> capture(new StageCapture());
    std::promise<bool> started;
    auto running = started.get_future();
    capture->thread_ = std::thread([owner = capture.get(), name = std::wstring(gdi_name), picture,
                                    callbacks = std::move(callbacks), &started] {
        try {
            const MediaThreadScope scope;
            const PreciseWaits waits;
            Worker worker(*owner, name, picture, callbacks);
            const bool ready = scope.ready() && worker.initialize();
            started.set_value(ready);
            if (ready) {
                worker.run();
            }
        } catch (...) {
            std::terminate(); // failures are return values: only memory can run out
        }
    });
    if (!running.get()) {
        return nullptr; // its destructor waits for the thread
    }
    return capture;
}

StageCapture::~StageCapture() {
    stopping_ = true;
    try {
        if (thread_.joinable()) {
            thread_.join();
        }
    } catch (...) {
        std::terminate(); // only joining can throw: unrecoverable
    }
}

} // namespace osdrop::engine::video
