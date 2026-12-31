#pragma once

// Hardware H.264 decoding with the Media Foundation H.264 decoder (DXVA through a DXGI device
// manager), low-latency mode, NV12 D3D11 output. Not thread-safe: one thread creates it
// and decodes.

#include <windows.h>

#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <wrl/client.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>

namespace osdrop::engine {

class MfH264Decoder {
public:
    /// A decoded picture: one slice of the decoder's texture array.
    using Output = std::function<void(ID3D11Texture2D* texture, UINT slice)>;

    /// Requires MFStartup on this thread.
    /// Null when this PC has no D3D11 H.264 decoder.
    [[nodiscard]] static std::unique_ptr<MfH264Decoder>
    create(ID3D11Device* device, std::uint32_t width, std::uint32_t height, Output output);

    ~MfH264Decoder();
    MfH264Decoder(const MfH264Decoder&) = delete;
    MfH264Decoder& operator=(const MfH264Decoder&) = delete;
    MfH264Decoder(MfH264Decoder&&) = delete;
    MfH264Decoder& operator=(MfH264Decoder&&) = delete;

    /// Decodes one Annex B access unit; decoded pictures go to `Output` before this returns.
    /// False when the frame could not be decoded: ask its owner for a keyframe.
    [[nodiscard]] bool decode(std::span<const std::uint8_t> annexb);

private:
    explicit MfH264Decoder(Microsoft::WRL::ComPtr<IMFTransform> transform, Output output);
    bool configure(ID3D11Device* device, std::uint32_t width, std::uint32_t height);
    bool select_nv12_output();
    bool drain();

    Microsoft::WRL::ComPtr<IMFTransform> transform_;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> device_manager_;
    Output output_;
};

} // namespace osdrop::engine
