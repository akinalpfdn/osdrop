// Fuzz entry point for the decoder of video datagrams, and for the reassembler behind it: whatever
// decodes is also fed to a reassembler, as from a hostile member.
#include "fuzz_check.hpp"
#include "media/reassembler.hpp"
#include "protocol/video_messages.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

class IgnoringSink final : public osdrop::media::ReassemblySink {
public:
    void on_frame(const osdrop::media::CompletedFrame& /*frame*/) override {}
    void on_nack(const osdrop::protocol::VideoNack& /*nack*/) override {}
    void on_keyframe_needed() override {}
};

osdrop::Expected<std::vector<std::uint8_t>, osdrop::Error>
encode(const osdrop::protocol::VideoDatagram& datagram) {
    using Result = osdrop::Expected<std::vector<std::uint8_t>, osdrop::Error>;
    std::array<std::uint8_t, osdrop::protocol::kMaxInputPlaintextSize> buffer{};
    const auto size = osdrop::protocol::encode_video(datagram, buffer);
    if (!size) {
        return Result::failure(size.error());
    }
    return std::vector<std::uint8_t>(buffer.begin(),
                                     buffer.begin() + static_cast<std::ptrdiff_t>(size.value()));
}

} // namespace

// NOLINTNEXTLINE(readability-identifier-naming): name required by libFuzzer
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> input(data, size);
    osdrop::fuzz::check_round_trip(input, osdrop::protocol::decode_video, encode);

    if (const auto datagram = osdrop::protocol::decode_video(input)) {
        IgnoringSink sink;
        osdrop::media::Reassembler reassembler(datagram.value().fragment.window_id, {}, sink);
        const osdrop::TimePoint start{};
        reassembler.add(datagram.value().fragment, start);
        reassembler.tick(start + std::chrono::milliseconds(20));
    }
    return 0;
}
