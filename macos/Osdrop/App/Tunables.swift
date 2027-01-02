import Carbon.HIToolbox
import Foundation

/// The macOS app's tunable values. Protocol constants live in `core`, not here.
enum Tunables {
    enum Input {
        /// Written into the source user data of every event Osdrop posts ("OSDROP" in ASCII), so
        /// its own event tap never mistakes injected input for the user's.
        static let injectedEventTag: Int64 = 0x4F53_4452_4F50
        /// Presses within this distance (points) of the previous one continue a double click.
        static let clickRadius = 4.0
        /// Capture ends by itself when its owner stops confirming it for this long, so a hung
        /// main thread never keeps the cursor frozen (DEVPLAN, input safety invariants).
        static let captureHeartbeatTimeout: Duration = .seconds(1)
        /// How often the owner of a capture confirms it.
        static let captureHeartbeatInterval: Duration = .milliseconds(250)
        /// How often the capture watchdog checks the last confirmation. Each healthy check also
        /// sends the capture guard a heartbeat.
        static let watchdogCheckInterval: Duration = .milliseconds(100)
        /// Watchdog checks in a row that may find the event tap disabled before capture ends;
        /// the tap callback normally turns it back on within one.
        static let tapLostChecks = 3
        /// While captured, a cursor further than this (points) from where it was frozen follows the
        /// mouse again: macOS reconnects them when another app comes to the front.
        static let looseCursorDistance = 2.0
        /// For this long after it is frozen, the cursor may still finish the movement already on
        /// its way: macOS disconnects it from the mouse a moment after being asked.
        static let freezeSettleTime: Duration = .milliseconds(150)
        /// Captured events buffered for a slow consumer before the oldest are dropped.
        static let eventBufferLimit = 4096
        /// How long `stop` waits for the event tap thread to finish.
        static let tapThreadStopTimeout: Duration = .seconds(2)
    }

    enum Control {
        /// This Mac's own pointer speed, in thousandths.
        static let normalSpeed: UInt32 = 1_000
        /// The pointer speeds Settings offers, as a share of this Mac's own.
        static let speedRange = 0.25...4.0
        /// The push times Settings offers, in seconds.
        static let pushSecondsRange = 0.2...3.0
        /// How often Osdrop checks whether Accessibility was granted, until it can watch input.
        static let permissionCheckInterval: Duration = .seconds(1)
        /// How often a controlled Mac compares its cursor with where the controller put it.
        static let cursorCheckInterval: Duration = .milliseconds(100)
        /// A cursor further than this (points) from where the controller put it was moved by an
        /// application, and the controller is told.
        static let cursorReportDistance = 1.0
        /// After Osdrop sets Caps Lock, a Caps Lock event this soon is its echo, not the user's key.
        static let capsEchoWindow: Duration = .milliseconds(300)
        /// How often Caps Lock is read while the cursor is home.
        static let capsCheckInterval: Duration = .milliseconds(250)
        /// Pointer speeds core takes, in thousandths of this Mac's own.
        static let pointerSpeeds = 250...4_000
    }

    enum Drag {
        /// How often the drag monitor looks at the mouse button and the drag pasteboard.
        static let monitorInterval: Duration = .milliseconds(33)
        /// Items up to this size are also offered as a staged file URL, for apps that do not take
        /// file promises. The copy is made synchronously when the target asks for it.
        static let stagedURLLimit: UInt64 = 64 * 1024 * 1024
        /// How long a capture waits for the source app to write promised files. Photos may first
        /// download originals from iCloud.
        static let promiseTimeout: Duration = .seconds(120)
        /// A drag from another computer: the window it starts from shows for this long before the
        /// press reaches it, and the drag is given up when it has not begun this long after.
        static let pressDelay: Duration = .milliseconds(50)
        static let beginTimeout: Duration = .seconds(1)
        /// This Mac's drag waiting at the edge: the drop target under it shows for this long
        /// before the release, and stays this long after.
        static let releaseSettle: Duration = .milliseconds(50)
        static let releaseHold: Duration = .seconds(1)
        /// Promised files taken at the edge stay staged for this many later drags: core keeps
        /// offering dropped drags until 16 newer ones were dropped.
        static let keptStagings = 16
    }

    enum Corner {
        /// A box that only sent files closes this long after the last one ended.
        static let sentLinger: Duration = .seconds(3)
    }

    enum Transfers {
        /// Ended transfers the transfers window still lists, newest first.
        static let endedRows = 50
        /// Transfers the menu shows; the rest are in the transfers window.
        static let menuRows = 3
        /// This Mac's drags whose item names are kept for the transfers that fetch them.
        static let rememberedDrags = 32
        /// Ends of transfers kept until the transfer is registered.
        static let earlyEnds = 64
    }

    enum Logs {
        /// Copy diagnostics includes this many of the newest log lines.
        static let diagnosticsLines = 300
        /// How far back an exported log reaches (the current run only: the store is per process).
        static let exportWindow: TimeInterval = 24 * 60 * 60
    }

    enum Updates {
        static let latestReleaseURL = URL(string: "https://api.github.com/repos/akinalpfdn/osdrop/releases/latest")
        static let releasesPage = URL(string: "https://github.com/akinalpfdn/osdrop/releases")
        /// The automatic check runs at most this often.
        static let interval: TimeInterval = 24 * 60 * 60
        static let timeout: TimeInterval = 15
    }

    enum Files {
        /// The agent named in the quarantine mark of received files.
        static let quarantineAgent = "Osdrop"
    }

    enum Clipboard {
        /// macOS has no notification for pasteboard changes; its change count is read this often.
        static let pollInterval: Duration = .milliseconds(500)
        /// The largest text, RTF or HTML copy shared, either way.
        static let textLimit: UInt64 = 16 * 1024 * 1024
        static let imageLimit: UInt64 = 64 * 1024 * 1024
        /// Files copied on another computer are fetched up to this total (user decision, Phase 15;
        /// a setting in Phase 16). Larger copies are moved by drag and drop.
        static let filesLimit: UInt64 = 512 * 1024 * 1024
        /// The limits Settings offers for files copied on another computer.
        static let filesLimitChoices: [UInt64] = [128, 512, 1024, 4096].map { $0 * 1024 * 1024 }
    }

    enum KeyStore {
        static let keychainService = "com.akinalpfdn.osdrop"
        static let identityAccount = "identity"
        static let groupAccount = "group"
        /// Shown in Keychain Access.
        static let itemLabel = "Osdrop"
    }

    enum Screens {
        /// After the last display change macOS reports, before the displays are read.
        static let settle: Duration = .milliseconds(300)
    }

    /// Windows of this Mac shown on another computer (DEVPLAN Phase 24).
    enum Windows {
        /// Core shares at most this many; each has a corner of the desktop for its display.
        static let maximumShared = 4
        static let frameRate = 60.0
        /// The title bar of an app that stopped answering must not hold Osdrop up.
        static let accessibilityTimeout: Float = 1
        /// Added to a window's height for the menu bar of its display; the window then fills
        /// whatever macOS leaves below the menu bar. 30 points on such a display (measured on
        /// macOS 27, 2026-12-31).
        static let menuBarHeight = 30
        /// The largest picture the hardware H.264 encoder takes (measured on an M3, 2026-12-31:
        /// 4096×2304 works, 4096×2560 and 5120×2880 are refused).
        static let largestPicture = DisplaySize(width: 4096, height: 2304)
        /// After someone used this Mac's own mouse or keyboard, input from the computer showing a
        /// window waits this long.
        static let localInputPause: Duration = .seconds(1)
        /// How often the cursor's shape is read while the other computer's cursor is over a window.
        static let cursorCheckInterval: Duration = .milliseconds(50)
        /// Smaller windows get a display of this size (points); one at least as high as
        /// `narrowestDisplay` may be as narrow as that. macOS calls the modes of smaller displays
        /// unusable for a desktop. Measured on macOS 27, 2026-12-31: these two are usable; 640×480,
        /// 640×750, 700×510, 700×686 and 800×510 are not.
        static let smallestDisplay = DisplaySize(width: 800, height: 600)
        static let narrowestDisplay = DisplaySize(width: 640, height: 1010)
        /// A window dragged to another computer is let go this far (points) from the screen's edges,
        /// for this long after it got there: at an edge macOS offers to tile it and does so on the
        /// release.
        static let tilingDistance = 60.0
        static let tilingSettle: Duration = .milliseconds(60)
        /// After the button is released, before a moved window's place is read.
        static let moveSettle: Duration = .milliseconds(100)
        /// A window dragged back is held this far (points) below its top.
        static let titleBarGrab = 14.0
        /// How often a window dragged back follows the cursor.
        static let followInterval: Duration = .milliseconds(16)
        /// An app's icon goes to the other computer as large as fits, in pixels and bytes (the
        /// protocol's limit).
        static let iconSides = [128, 64, 32]
        static let iconBytes = 32_768
    }

    /// Windows of other computers shown on this Mac (DEVPLAN Phase 26).
    enum ShownWindows {
        /// Zooming, tiling and full screen change a window's size in steps: the other computer is
        /// asked for the last one, this long after it.
        static let resizeSettle: Duration = .milliseconds(200)
        /// After this many frames in a row that could not be decoded, the window goes back.
        static let decodeFailures = 5
        /// Pictures with a longer side than the protocol allows are refused.
        static let largestPictureSide = 8192
        /// The largest side of an app's icon from another computer, in pixels.
        static let largestIconSide = 256
    }

    enum VirtualDisplay {
        static let pixelWidthRange = 640...7680
        static let pixelHeightRange = 480...4320
        static let refreshRateRange = 24.0...240.0
        /// Pixels per inch the display claims, which macOS only reports back.
        static let pixelsPerInch = 110.0
        /// How long to wait for a new display's modes, unit number and place to become visible.
        static let readinessTimeout: Duration = .seconds(3)
        static let readinessPollInterval: Duration = .milliseconds(50)
        /// A display that got another display's unit number is made again with up to this many
        /// spacer displays online (Osplay issue #71); each pushes its number up by one.
        static let maximumSpacerCount = 8
        static let spacerPixelSize = DisplaySize(width: 640, height: 480)
        static let spacerSizeMillimeters = CGSize(width: 160, height: 120)
        static let spacerRefreshRate = 60.0
    }

    enum Capture {
        /// Buffers ScreenCaptureKit may have in flight; one stays with the encoder and one is kept
        /// as the last frame for keyframe re-sends, so this must leave room for both.
        static let queueDepth = 5
        /// Capture may run this much faster than the display's refresh rate; the display itself
        /// limits it to real changes, so this only absorbs timing jitter.
        static let frameRateHeadroom = 2.0
        /// A new virtual display appears in ScreenCaptureKit's list shortly after it is made.
        static let displayLookupTimeout: Duration = .seconds(3)
        static let displayLookupInterval: Duration = .milliseconds(100)
    }

    enum Encoding {
        /// Osplay's High quality: about 34 Mbit/s for a 1470×956 window on a Retina scale.
        static let bitsPerPixel = 0.1
        static let bitrateRangeKbps = 2_000...80_000
        /// Rate control may exceed the average by this factor within one second.
        static let peakBitrateFactor = 1.5
        /// Safety-net keyframe interval in seconds; keyframes normally come on request.
        static let maximumKeyframeInterval = 60.0
        /// Frames a P-frame may reference; decoders hold back as many as the stream allows.
        static let referenceFrames = 1
    }

    enum Network {
        /// How often the switch looks whether the user approved the helper in System Settings.
        static let approvalPoll: Duration = .seconds(2)
        /// Before asking a helper that ended again.
        static let helperRetry: Duration = .seconds(1)
    }

    enum Settings {
        static let layoutStateKey = "layoutState"
        static let listenPortKey = "listenPort"
    }

    enum Permissions {
        /// System Settings › Privacy & Security › Local Network.
        static let localNetworkSettings = URL(
            string: "x-apple.systempreferences:com.apple.preference.security?Privacy_LocalNetwork")
        /// System Settings › Privacy & Security › Screen & System Audio Recording.
        static let screenRecordingSettings = URL(
            string: "x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture")
        /// macOS posts no reliable notification when Accessibility access changes, so it is
        /// re-read on this interval while the app runs.
        static let accessibilityPollInterval: Duration = .seconds(2)
    }

    enum Menu {
        /// Right after launch the menu bar icon may not exist yet: opening the menu by itself is
        /// tried this many times, this far apart.
        static let openAttempts = 20
        static let openRetry: Duration = .milliseconds(100)
        /// After the click, before looking whether the menu's window shows.
        static let openCheck: Duration = .milliseconds(500)
    }

    #if DEBUG
        enum Developer {
            static let captureDurations: [Int] = [3, 5, 10]
            static let defaultCaptureSeconds = 5
            /// Gaps between recorded events longer than this are shortened during replay.
            static let maximumReplayGap: Duration = .milliseconds(500)
            /// Seconds between pressing Capture and the capture starting.
            static let captureCountdownSeconds = 3
            /// The loopback drag starts this far inside the primary display's left edge.
            static let dragOriginInset = 40.0
            /// The loopback drag moves in this many steps, this far apart.
            static let dragSteps = 24
            static let dragStepDelay: Duration = .milliseconds(25)
            /// Pause on each small movement over the drop target before releasing.
            static let dropHover: Duration = .milliseconds(150)
            /// How long the loopback waits for macOS to report the end of the drag.
            static let dragEndTimeout: Duration = .seconds(5)
        }
    #endif
}
