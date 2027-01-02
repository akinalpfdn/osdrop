#pragma once

// Hardware H.264 encoding through a Media Foundation transform, from Osplay: enumerated with
// MFTEnumEx, asynchronous event model, D3D11 NV12 input through a DXGI device manager, low-latency
// mode, no B-frames, a very long GOP and keyframes on request.
//
// Not thread-safe: create it, submit frames and poll on one thread (the pipeline's).

#include <osdrop/win/h264_stream.hpp>
#include <osdrop/win/window_view.hpp>

#include <windows.h>

#include <codecapi.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <wrl/client.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace osdrop::engine::video {

struct EncoderSettings {
    win::PixelSize picture; ///< even sides
    std::uint32_t frames_per_second = 60;
    std::uint32_t bitrate_kbps = 0;
};

class MfH264Encoder {
public:
    /// Annex B access unit (keyframes start with SPS/PPS) and its sample time in 100 ns units.
    using Output = std::function<void(std::span<const std::uint8_t> annexb, bool keyframe,
                                      std::int64_t sample_time)>;
    /// Diagnostics: each encoder tried, and the step and HRESULT at which it refused.
    using Log = std::function<void(const std::string& message)>;

    /// The first hardware encoder that accepts `device` and the settings, or null. Requires
    /// MFStartup on this thread.
    [[nodiscard]] static std::unique_ptr<MfH264Encoder> create(ID3D11Device* device,
                                                               const EncoderSettings& settings,
                                                               const Output& output,
                                                               const Log& log);

    ~MfH264Encoder();
    MfH264Encoder(const MfH264Encoder&) = delete;
    MfH264Encoder& operator=(const MfH264Encoder&) = delete;
    MfH264Encoder(MfH264Encoder&&) = delete;
    MfH264Encoder& operator=(MfH264Encoder&&) = delete;

    /// Queues an NV12 texture of the stream size. The texture must stay unchanged until the
    /// encoder has taken it (at most `kMaxPendingInputs` frames later).
    void submit(ID3D11Texture2D* nv12, std::int64_t sample_time, bool keyframe);

    /// Feeds queued input and drains output; returns false once the encoder has failed.
    [[nodiscard]] bool poll();

    /// Frames waiting for the encoder; the oldest is dropped when the queue is full.
    static constexpr std::size_t kMaxPendingInputs = 2;

private:
    struct Input {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        std::int64_t sample_time = 0;
        bool keyframe = false;
    };

    MfH264Encoder(Microsoft::WRL::ComPtr<IMFTransform> transform, Output output);
    /// Empty when the encoder accepted the device and the settings, otherwise the step that failed
    /// and its HRESULT.
    std::string configure(ID3D11Device* device, const EncoderSettings& settings);
    bool feed();
    bool drain_output();
    bool renegotiate_output();

    Microsoft::WRL::ComPtr<IMFTransform> transform_;
    Microsoft::WRL::ComPtr<IMFMediaEventGenerator> events_;
    Microsoft::WRL::ComPtr<ICodecAPI> codec_api_;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> device_manager_;
    Output output_;
    DWORD input_id_ = 0;
    DWORD output_id_ = 0;
    std::int64_t frame_duration_ = 0;
    std::deque<Input> pending_;
    int input_credits_ = 0;
    win::ParameterSetCache parameter_sets_;
};

} // namespace osdrop::engine::video
