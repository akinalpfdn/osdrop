import CoreBridge
import Foundation

/// Core → decode → show for one window of another computer, off the main thread: frames are decoded
/// on `queue`, and go from the decoder's thread straight to the window's layer.
final class ShownPicture: @unchecked Sendable {
    // @unchecked: `decoder` is set once in init and used on `queue`; the rest is guarded by `lock`.
    private let queue = DispatchQueue(label: "com.akinalpfdn.osdrop.shown-window", qos: .userInteractive)
    private let lock = NSLock()
    private var decoder: (any VideoDecoding)?
    private var failures = 0

    /// `failed` is called once, when one frame after another could not be decoded.
    init(
        decoders: any VideoDecoderMaking, sink: any FrameSink, keyframeNeeded: @escaping @Sendable () -> Void,
        failed: @escaping @Sendable () -> Void
    ) {
        decoder = decoders.makeDecoder { [weak self] result in
            switch result {
            case .success(let frame):
                self?.decoded()
                sink.enqueue(frame)
            case .failure(let error):
                if self?.isHopeless(after: error) == true {
                    failed()
                } else {
                    keyframeNeeded()
                }
            }
        }
    }

    func decode(_ frame: WindowFrame) {
        queue.async { [self] in decoder?.decode(frame) }
    }

    func stop() {
        queue.sync {
            decoder?.invalidate()
            decoder = nil
        }
    }

    private func decoded() {
        lock.withLock { failures = 0 }
    }

    private func isHopeless(after error: VideoDecoderError) -> Bool {
        guard error != .keyframeNeeded else { return false }  // follows an error that counted
        return lock.withLock {
            failures += 1
            return failures == Tunables.ShownWindows.decodeFailures
        }
    }
}
