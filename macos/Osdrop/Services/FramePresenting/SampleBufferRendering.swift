import AVFoundation
import CoreMedia

/// Accepts decoded frames from the decoder's thread, so that a picture never waits for the main
/// actor.
protocol FrameSink: AnyObject, Sendable {
    func enqueue(_ frame: DecodedFrame)
}

/// Shows frames in a layer through its renderer, each at once and without buffering. The last one
/// is kept: a window that does not change sends no other.
final class RendererSink: FrameSink, @unchecked Sendable {
    // @unchecked: AVSampleBufferVideoRenderer accepts samples from any thread; `lock` keeps them in
    // order and guards `last`.
    private let renderer: AVSampleBufferVideoRenderer
    private let lock = NSLock()
    private var last: DecodedFrame?

    init(renderer: AVSampleBufferVideoRenderer) {
        self.renderer = renderer
    }

    func enqueue(_ frame: DecodedFrame) {
        lock.withLock {
            last = frame
            if needsFlush {
                renderer.flush()
            }
            show(frame)
        }
    }

    /// Shows the last frame again when macOS dropped it, as it may while the window cannot be seen.
    func restore() {
        lock.withLock {
            guard needsFlush, let last else { return }
            renderer.flush()
            show(last)
        }
    }

    private var needsFlush: Bool {
        guard renderer.status == .failed || renderer.requiresFlushToResumeDecoding else { return false }
        Log.windows.notice(
            "A window's picture is shown anew: \(String(describing: self.renderer.error), privacy: .public)")
        return true
    }

    private func show(_ frame: DecodedFrame) {
        guard let sample = Self.sampleBuffer(frame) else { return }
        renderer.enqueue(sample)
    }

    private static func sampleBuffer(_ frame: DecodedFrame) -> CMSampleBuffer? {
        var format: CMVideoFormatDescription?
        guard
            CMVideoFormatDescriptionCreateForImageBuffer(
                allocator: nil, imageBuffer: frame.pixelBuffer, formatDescriptionOut: &format) == noErr,
            let format
        else { return nil }
        var timing = CMSampleTimingInfo(
            duration: .invalid,
            presentationTimeStamp: CMTime(
                value: CMTimeValue(clamping: frame.captureTimeMicroseconds), timescale: 1_000_000),
            decodeTimeStamp: .invalid)
        var sample: CMSampleBuffer?
        guard
            CMSampleBufferCreateReadyWithImageBuffer(
                allocator: nil, imageBuffer: frame.pixelBuffer, formatDescription: format, sampleTiming: &timing,
                sampleBufferOut: &sample) == noErr,
            let sample
        else { return nil }
        // Shown as soon as it is enqueued, regardless of its timestamp.
        if let attachments = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: true),
            CFArrayGetCount(attachments) > 0
        {
            let dictionary = unsafeBitCast(CFArrayGetValueAtIndex(attachments, 0), to: CFMutableDictionary.self)
            CFDictionarySetValue(
                dictionary, Unmanaged.passUnretained(kCMSampleAttachmentKey_DisplayImmediately).toOpaque(),
                Unmanaged.passUnretained(kCFBooleanTrue).toOpaque())
        }
        return sample
    }
}
