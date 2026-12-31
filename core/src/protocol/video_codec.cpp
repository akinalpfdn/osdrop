#include "protocol/byte_io.hpp"
#include "protocol/video_messages.hpp"
#include "protocol/wire.hpp"

#include <algorithm>

namespace osdrop::protocol {
namespace {

constexpr std::size_t kTypeOffset = 3; // after magic and version

Check validate(const VideoFragment& m) {
    const auto known_flags = static_cast<std::uint8_t>(kVideoKeyframe | kVideoCodecConfig);
    const bool flags_ok = (m.flags & static_cast<std::uint8_t>(~known_flags)) == 0 &&
                          ((m.flags & kVideoCodecConfig) == 0 || (m.flags & kVideoKeyframe) != 0);
    if (m.window_id == 0 || !flags_ok || !in_range(m.fragment_count, 1, kMaxFragmentsPerFrame) ||
        m.fragment_index >= m.fragment_count || !in_range(m.payload.size(), 1, kMaxVideoPayload)) {
        return fail(Error::ValueOutOfRange);
    }
    // Every fragment but the last is full, so a receiver can place it without knowing the frame's
    // size.
    const bool last = m.fragment_index + 1 == m.fragment_count;
    return range(last || m.payload.size() == kMaxVideoPayload);
}

} // namespace

bool VideoFragment::operator==(const VideoFragment& other) const {
    return window_id == other.window_id && flags == other.flags && frame_id == other.frame_id &&
           fragment_index == other.fragment_index && fragment_count == other.fragment_count &&
           capture_time_us == other.capture_time_us && std::ranges::equal(payload, other.payload);
}

bool is_video_datagram(std::span<const std::uint8_t> datagram) {
    return datagram.size() > kTypeOffset &&
           datagram[kTypeOffset] == static_cast<std::uint8_t>(VideoType::VideoFragment);
}

Expected<VideoDatagram, Error> decode_video(std::span<const std::uint8_t> bytes) {
    using Result = Expected<VideoDatagram, Error>;
    if (bytes.size() > kMaxInputPlaintextSize) {
        return Result::failure(Error::TooLarge);
    }
    Reader r(bytes);
    std::uint8_t type = 0;
    if (const Check prefix = read_prefix(r, type); !prefix) {
        return Result::failure(prefix.error());
    }
    VideoDatagram datagram;
    if (!r.u64(datagram.sequence)) {
        return Result::failure(Error::Truncated);
    }
    if (type != static_cast<std::uint8_t>(VideoType::VideoFragment)) {
        return Result::failure(Error::UnknownType);
    }
    VideoFragment& m = datagram.fragment;
    FieldReader fields(r);
    // The payload runs to the end, so there are never trailing bytes.
    if (!r.u32(m.window_id) || !r.u8(m.flags) || !fields.reserved(1) || !r.u32(m.frame_id) ||
        !r.u16(m.fragment_index) || !r.u16(m.fragment_count) || !r.u64(m.capture_time_us) ||
        !r.bytes(r.remaining(), m.payload)) {
        return Result::failure(Error::Truncated);
    }
    if (!fields.reserved_zero()) {
        return Result::failure(Error::ValueOutOfRange);
    }
    if (const Check valid = validate(m); !valid) {
        return Result::failure(valid.error());
    }
    return datagram;
}

Expected<std::size_t, Error> encode_video(const VideoDatagram& datagram,
                                          std::span<std::uint8_t> out) {
    using Result = Expected<std::size_t, Error>;
    const VideoFragment& m = datagram.fragment;
    if (const Check valid = validate(m); !valid) {
        return Result::failure(valid.error());
    }
    Writer w(out);
    write_prefix(w, static_cast<std::uint8_t>(VideoType::VideoFragment));
    w.u64(datagram.sequence);
    w.u32(m.window_id);
    w.u8(m.flags);
    write_reserved(w, 1);
    w.u32(m.frame_id);
    w.u16(m.fragment_index);
    w.u16(m.fragment_count);
    w.u64(m.capture_time_us);
    w.bytes(m.payload);
    if (!w.ok()) {
        return Result::failure(Error::BufferTooSmall);
    }
    return w.size();
}

} // namespace osdrop::protocol
