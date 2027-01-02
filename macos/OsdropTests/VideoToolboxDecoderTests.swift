import CoreBridge
import CoreMedia
import CoreVideo
import Foundation
import Testing

@testable import Osdrop

@Suite("VideoToolbox decoder", .serialized)
struct VideoToolboxDecoderTests {
    private typealias Output = Result<DecodedFrame, VideoDecoderError>

    @Test("A stream from the encoder decodes frame by frame")
    func decodesEncodedStream() async throws {
        let frames = try encodedFrames(count: 6, keyframes: [0])
        let results = Locked<[Output]>([])
        let decoder = VideoToolboxDecoder { result in results.withLock { $0.append(result) } }
        frames.forEach(decoder.decode)
        try await waitUntil { results.withLock { $0.count } == 6 }

        let decoded = try results.withLock { $0 }.map { try $0.get() }
        #expect(decoded.map(\.captureTimeMicroseconds) == frames.map(\.captureTimeMicroseconds))
        #expect(CVPixelBufferGetWidth(decoded[0].pixelBuffer) == 320)
        #expect(CVPixelBufferGetIOSurface(decoded[0].pixelBuffer) != nil)
        decoder.invalidate()
    }

    @Test("Frames before the first keyframe, and after invalid data, wait for the next keyframe")
    func waitsForKeyframes() async throws {
        let frames = try encodedFrames(count: 6, keyframes: [1, 4])
        let results = Locked<[Output]>([])
        let decoder = VideoToolboxDecoder { result in results.withLock { $0.append(result) } }
        decoder.decode(WindowFrame(data: frames[2].data, isKeyframe: false, captureTimeMicroseconds: 1))
        decoder.decode(frames[1])
        decoder.decode(WindowFrame(data: Data([1, 2, 3]), isKeyframe: false, captureTimeMicroseconds: 2))
        decoder.decode(frames[3])  // depends on the broken one
        decoder.decode(frames[4])
        decoder.decode(frames[5])
        try await waitUntil { results.withLock { $0.count } == 6 }
        #expect(Self.times(results) == Set([1, 4, 5].map { frames[$0].captureTimeMicroseconds }))
        decoder.invalidate()
    }

    @Test("After a frame VideoToolbox refuses, the same stream decodes again from its next keyframe")
    func recoversFromABrokenFrame() async throws {
        let frames = try encodedFrames(count: 3, keyframes: [0, 2])
        let results = Locked<[Output]>([])
        let decoder = VideoToolboxDecoder { result in results.withLock { $0.append(result) } }
        decoder.decode(frames[0])
        let broken = Data(AnnexB.startCode + [0x65] + [UInt8](repeating: 0xFF, count: 40))
        decoder.decode(WindowFrame(data: broken, isKeyframe: false, captureTimeMicroseconds: 1))
        try await waitUntil { results.withLock { $0.count } == 2 }
        decoder.decode(frames[2])
        try await waitUntil { results.withLock { $0.count } == 3 }
        #expect(Self.times(results).contains(frames[2].captureTimeMicroseconds))
        decoder.invalidate()
    }

    @Test("A picture size changes with a keyframe")
    func followsAnotherSize() async throws {
        let results = Locked<[Output]>([])
        let decoder = VideoToolboxDecoder { result in results.withLock { $0.append(result) } }
        for frame in try encodedFrames(count: 1, keyframes: [0]) + encodedFrames(count: 1, keyframes: [0], width: 480) {
            decoder.decode(frame)
        }
        try await waitUntil { results.withLock { $0.count } == 2 }
        let widths = try results.withLock { $0 }.map { CVPixelBufferGetWidth(try $0.get().pixelBuffer) }
        #expect(Set(widths) == [320, 480])
        decoder.invalidate()
    }

    private static func times(_ results: Locked<[Output]>) -> Set<UInt64> {
        Set(results.withLock { $0 }.compactMap { try? $0.get().captureTimeMicroseconds })
    }

    private func waitUntil(_ condition: () -> Bool) async throws {
        for _ in 0..<300 where !condition() {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(condition())
    }

    /// Frames from the real encoder, each of another shade.
    private func encodedFrames(count: Int, keyframes: Set<Int>, width: Int = 320) throws -> [WindowFrame] {
        let frames = Locked<[Result<EncodedFrame, VideoEncoderError>]>([])
        let encoder = try VideoToolboxEncoder(
            EncoderConfiguration(width: width, height: 180, frameRate: 60, bitrateKbps: 2_000)
        ) { result in frames.withLock { $0.append(result) } }
        for index in 0..<count {
            try encoder.encode(
                try makeFrame(width: width, height: 180, shade: UInt8(index * 20)),
                presentationTime: CMTime(value: CMTimeValue(index + 1), timescale: 60),
                forceKeyframe: index == 0 || keyframes.contains(index))
        }
        encoder.flush()
        encoder.invalidate()
        return try frames.withLock { $0 }.map { try $0.get() }.map {
            WindowFrame(
                data: $0.data, isKeyframe: $0.isKeyframe, captureTimeMicroseconds: $0.captureTimeMicroseconds)
        }
    }
}
