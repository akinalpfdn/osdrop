#pragma once

// Video datagrams of shared windows (docs/PROTOCOL.md, "Video datagrams"), in plaintext: the
// 12-byte datagram header followed by the body. They travel through the input socket under keys
// and a sequence of their own. Decoding never allocates: the payload is a view into the input
// buffer and stays valid only as long as it does.

#include "protocol/constants.hpp"
#include "protocol/error.hpp"
#include "util/expected.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace osdrop::protocol {

/// Shares the type byte's space with InputType, so a receiver tells the two families apart before
/// it decrypts.
enum class VideoType : std::uint8_t {
    VideoFragment = 0x10,
};

inline constexpr std::uint8_t kVideoKeyframe = 1U << 0U;
inline constexpr std::uint8_t kVideoCodecConfig = 1U << 1U; ///< only with kVideoKeyframe

/// One piece of an encoded frame; every fragment but a frame's last is full.
struct VideoFragment {
    static constexpr VideoType kType = VideoType::VideoFragment;
    std::uint32_t window_id = 0;
    std::uint8_t flags = 0;
    std::uint32_t frame_id = 0;
    std::uint16_t fragment_index = 0;
    std::uint16_t fragment_count = 0;
    std::uint64_t capture_time_us = 0;
    std::span<const std::uint8_t> payload;
    bool operator==(const VideoFragment& other) const;
};

struct VideoDatagram {
    std::uint64_t sequence = 0;
    VideoFragment fragment;
    bool operator==(const VideoDatagram&) const = default;
};

/// Whether an undecrypted datagram says it is a video datagram; its key decides if that is true.
[[nodiscard]] bool is_video_datagram(std::span<const std::uint8_t> datagram);

/// Decodes a plaintext datagram: header and body.
[[nodiscard]] Expected<VideoDatagram, Error> decode_video(std::span<const std::uint8_t> bytes);

/// Encodes a plaintext datagram into `out` and returns its size.
[[nodiscard]] Expected<std::size_t, Error> encode_video(const VideoDatagram& datagram,
                                                        std::span<std::uint8_t> out);

} // namespace osdrop::protocol
