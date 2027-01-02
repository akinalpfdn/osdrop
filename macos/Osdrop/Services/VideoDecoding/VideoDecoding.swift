import CoreBridge
import CoreVideo
import Foundation

/// A decoded frame: an IOSurface-backed buffer that is shown without copying.
struct DecodedFrame: @unchecked Sendable {
    // @unchecked: the decoder never writes to a buffer after delivering it.
    let pixelBuffer: CVPixelBuffer
    /// The owner's core clock at capture, microseconds.
    let captureTimeMicroseconds: UInt64
}

enum VideoDecoderError: Error, Equatable, Sendable {
    /// Waiting for a keyframe with parameter sets (start, or after an error); the frame was dropped.
    case keyframeNeeded
    /// The access unit is not valid Annex B, or its picture is larger than any window.
    case invalidData
    case sessionCreationFailed(OSStatus)
    /// VideoToolbox rejected or failed to decode the frame; later frames wait for a keyframe.
    case decodeFailed(OSStatus)
}

/// Receives decoded frames, or why one could not be decoded, on the decoder's own thread. Every
/// error means "ask the owner for a keyframe".
typealias DecoderOutput = @Sendable (Result<DecodedFrame, VideoDecoderError>) -> Void

/// An H.264 decoder for one window. `decode` must be called from one serial queue.
protocol VideoDecoding: AnyObject, Sendable {
    func decode(_ frame: WindowFrame)
    /// Stops decoding; no output follows.
    func invalidate()
}

/// Creates decoders; injected so shown windows can be tested without VideoToolbox.
protocol VideoDecoderMaking: Sendable {
    func makeDecoder(output: @escaping DecoderOutput) -> any VideoDecoding
}
