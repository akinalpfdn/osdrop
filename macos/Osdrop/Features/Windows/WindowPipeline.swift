import CoreBridge
import CoreMedia
import Foundation

/// Why a shared window's picture stopped on its own.
enum WindowPipelineFailure: Error, Equatable, Sendable {
    case capture(ScreenCaptureError)
    case encoder(VideoEncoderError)
}

/// Capture → encode → core for one shared window. Frames never leave `queue` before they are encoded, and
/// pixels are never copied: ScreenCaptureKit's IOSurface goes straight into VideoToolbox.
final class WindowPipeline: @unchecked Sendable {
    // @unchecked: mutable state (`lastFrame`, `keyframePending`, `lastPresentationTime`,
    // `stopped`) is only touched on `queue`; `capture` and `encoder` are set once in `start`.
    private let displayID: CGDirectDisplayID
    private let size: DisplaySize
    private let queue: DispatchQueue
    private let captures: any ScreenCaptureMaking
    private let encoders: any VideoEncoderMaking
    private let sink: @Sendable (WindowFrame) -> Void
    private let onFailure: @Sendable (WindowPipelineFailure) -> Void
    private var capture: (any ScreenCapturing)?
    private var encoder: (any VideoEncoding)?
    private var lastFrame: CapturedFrame?
    private var lastPresentationTime = CMTime.negativeInfinity
    private var keyframePending = true
    private var stopped = false

    init(
        displayID: CGDirectDisplayID, size: DisplaySize, captures: any ScreenCaptureMaking,
        encoders: any VideoEncoderMaking, sink: @escaping @Sendable (WindowFrame) -> Void,
        onFailure: @escaping @Sendable (WindowPipelineFailure) -> Void
    ) {
        self.displayID = displayID
        self.size = size
        self.captures = captures
        self.encoders = encoders
        self.sink = sink
        self.onFailure = onFailure
        queue = DispatchQueue(label: "com.akinalpfdn.osdrop.window-\(displayID)", qos: .userInteractive)
    }

    /// Creates the encoder and starts capturing; the first frame is a keyframe.
    func start() async throws(WindowPipelineFailure) {
        let sink = sink
        let onFailure = onFailure
        do {
            encoder = try encoders.makeEncoder(
                EncoderConfiguration(
                    width: size.width, height: size.height, frameRate: Tunables.Windows.frameRate,
                    bitrateKbps: Self.bitrateKbps(for: size))
            ) { result in
                switch result {
                case .success(let frame):
                    sink(
                        WindowFrame(
                            data: frame.data, isKeyframe: frame.isKeyframe,
                            captureTimeMicroseconds: CaptureClock.coreMicroseconds(
                                fromHostMicroseconds: frame.captureTimeMicroseconds)))
                case .failure(let error):
                    onFailure(.encoder(error))
                }
            }
        } catch {
            throw .encoder(error)
        }
        let capture = captures.makeCapture(
            ScreenCaptureConfiguration(
                displayID: displayID, width: size.width, height: size.height, frameRate: Tunables.Windows.frameRate,
                showsCursor: false),
            queue: queue
        ) { [weak self] event in
            self?.handle(event)
        }
        self.capture = capture
        do {
            try await capture.start()
        } catch {
            throw .capture(error)
        }
    }

    /// The next frame becomes a keyframe. A window that does not change produces no frames, so the last one
    /// is encoded again right away; otherwise the viewer would wait until something moves.
    func requestKeyframe() {
        queue.async { [weak self] in
            guard let self, !stopped else { return }
            keyframePending = true
            if let lastFrame {
                encode(lastFrame.pixelBuffer, at: max(Self.hostTime(), nextPresentationTime))
            }
        }
    }

    func stop() async {
        await capture?.stop()
        queue.sync {
            stopped = true
            lastFrame = nil
        }
        encoder?.invalidate()
    }

    private func handle(_ event: ScreenCaptureEvent) {
        guard !stopped else { return }
        switch event {
        case .frame(let frame):
            lastFrame = frame
            encode(frame.pixelBuffer, at: max(frame.presentationTime, nextPresentationTime))
        case .stopped(let error):
            stopped = true
            lastFrame = nil
            onFailure(.capture(error))
        }
    }

    private func encode(_ pixelBuffer: CVPixelBuffer, at time: CMTime) {
        guard let encoder else { return }
        do {
            try encoder.encode(pixelBuffer, presentationTime: time, forceKeyframe: keyframePending)
            keyframePending = false
            lastPresentationTime = time
        } catch {
            stopped = true
            onFailure(.encoder(error))
        }
    }

    /// The encoder needs strictly increasing timestamps, also for re-sent frames.
    private var nextPresentationTime: CMTime {
        lastPresentationTime.isNumeric
            ? CMTimeAdd(lastPresentationTime, CMTime(value: 1, timescale: 1_000_000)) : .negativeInfinity
    }

    static func bitrateKbps(for size: DisplaySize) -> Int {
        let tunables = Tunables.Encoding.self
        let bits = Double(size.width * size.height) * Tunables.Windows.frameRate * tunables.bitsPerPixel
        return min(max(Int(bits / 1_000), tunables.bitrateRangeKbps.lowerBound), tunables.bitrateRangeKbps.upperBound)
    }

    private static func hostTime() -> CMTime {
        CMClockGetTime(CMClockGetHostTimeClock())
    }
}
