#include <osdrop/win/monitor_protocol.hpp>

#include <algorithm>
#include <optional>

namespace osdrop::win::monitor {
namespace {

enum class Type : std::uint8_t { Start = 1, Stop = 2, Reply = 101 };

constexpr std::size_t kStartSize = 4;
constexpr std::size_t kStopSize = 1;
constexpr std::size_t kReplyFixedSize = 3; // result, monitor, device length

void put(Bytes& bytes, std::uint32_t value, int count) {
    for (int i = 0; i < count; ++i) {
        bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    }
}

/// Little-endian; the caller has checked that `count` bytes are there.
std::uint32_t get(std::span<const std::uint8_t> bytes, std::size_t offset, std::size_t count) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < count; ++i) {
        value |= static_cast<std::uint32_t>(bytes[offset + i]) << (8 * i);
    }
    return value;
}

Bytes message(Type type, const Bytes& body) {
    Bytes bytes;
    bytes.reserve(kHeaderSize + body.size());
    put(bytes, kMagic, 4);
    put(bytes, kVersion, 2);
    put(bytes, static_cast<std::uint32_t>(type), 2);
    put(bytes, static_cast<std::uint32_t>(body.size()), 4);
    bytes.insert(bytes.end(), body.begin(), body.end());
    return bytes;
}

struct Message {
    std::uint32_t type = 0;
    std::span<const std::uint8_t> body;
};

Expected<Message, DecodeError> read_message(std::span<const std::uint8_t> bytes) {
    using Read = Expected<Message, DecodeError>;
    if (bytes.size() < kHeaderSize) {
        return Read::failure(DecodeError::Truncated);
    }
    if (get(bytes, 0, 4) != kMagic) {
        return Read::failure(DecodeError::BadMagic);
    }
    if (get(bytes, 4, 2) != kVersion) {
        return Read::failure(DecodeError::UnsupportedVersion);
    }
    if (get(bytes, 8, 4) != bytes.size() - kHeaderSize) {
        return Read::failure(DecodeError::LengthMismatch);
    }
    return Message{.type = get(bytes, 6, 2), .body = bytes.subspan(kHeaderSize)};
}

bool printable_ascii(std::uint8_t c) {
    return c >= 0x20 && c < 0x7F;
}

} // namespace

Bytes encode(const Request& request) {
    Bytes body;
    if (const auto* start = std::get_if<Start>(&request)) {
        put(body, start->width, 2);
        put(body, start->height, 2);
        return message(Type::Start, body);
    }
    put(body, std::get<Stop>(request).monitor, 1);
    return message(Type::Stop, body);
}

Bytes encode(const Reply& reply) {
    const std::size_t length = std::min(reply.device.size(), kMaxDeviceLength);
    Bytes body;
    put(body, static_cast<std::uint32_t>(reply.result), 1);
    put(body, reply.monitor, 1);
    put(body, static_cast<std::uint32_t>(length), 1);
    body.insert(body.end(), reply.device.begin(),
                reply.device.begin() + static_cast<std::ptrdiff_t>(length));
    return message(Type::Reply, body);
}

Expected<Request, DecodeError> decode_request(std::span<const std::uint8_t> message) {
    using Decoded = Expected<Request, DecodeError>;
    const auto read = read_message(message);
    if (!read) {
        return Decoded::failure(read.error());
    }
    const auto body = read.value().body;
    switch (read.value().type) {
    case static_cast<std::uint32_t>(Type::Start): {
        if (body.size() != kStartSize) {
            return Decoded::failure(DecodeError::LengthMismatch);
        }
        const Start start{.width = static_cast<std::uint16_t>(get(body, 0, 2)),
                          .height = static_cast<std::uint16_t>(get(body, 2, 2))};
        if (start.width < kMinWidth || start.width > kMaxPixels || start.height < kMinHeight ||
            start.height > kMaxPixels) {
            return Decoded::failure(DecodeError::ValueOutOfRange);
        }
        return Request{start};
    }
    case static_cast<std::uint32_t>(Type::Stop):
        if (body.size() != kStopSize) {
            return Decoded::failure(DecodeError::LengthMismatch);
        }
        if (body[0] >= kMaxMonitors) {
            return Decoded::failure(DecodeError::ValueOutOfRange);
        }
        return Request{Stop{.monitor = body[0]}};
    default:
        return Decoded::failure(DecodeError::UnknownType);
    }
}

Expected<Reply, DecodeError> decode_reply(std::span<const std::uint8_t> message) {
    using Decoded = Expected<Reply, DecodeError>;
    const auto read = read_message(message);
    if (!read) {
        return Decoded::failure(read.error());
    }
    if (read.value().type != static_cast<std::uint32_t>(Type::Reply)) {
        return Decoded::failure(DecodeError::UnknownType);
    }
    const auto body = read.value().body;
    if (body.size() < kReplyFixedSize || body.size() - kReplyFixedSize != body[2]) {
        return Decoded::failure(DecodeError::LengthMismatch);
    }
    const auto device = body.subspan(kReplyFixedSize);
    if (body[0] > static_cast<std::uint8_t>(Result::NotStarted) || body[1] >= kMaxMonitors ||
        device.size() > kMaxDeviceLength || !std::ranges::all_of(device, printable_ascii)) {
        return Decoded::failure(DecodeError::ValueOutOfRange);
    }
    return Reply{.result = static_cast<Result>(body[0]),
                 .monitor = body[1],
                 .device = std::string(device.begin(), device.end())};
}

} // namespace osdrop::win::monitor
