import CoreGraphics
import Foundation

/// Screen Recording access, which capturing a shared window's display needs. Asked for when the
/// first window is sent, never before.
@MainActor
protocol ScreenRecordingPermissionChecking: AnyObject {
    var isGranted: Bool { get }
    /// Shows macOS's own prompt, once per app; afterwards it only adds Osdrop to the list in System
    /// Settings. macOS applies the user's answer when Osdrop starts again.
    func request()
}

@MainActor
final class ScreenRecordingPermission: ScreenRecordingPermissionChecking {
    var isGranted: Bool { CGPreflightScreenCaptureAccess() }

    func request() {
        if !CGRequestScreenCaptureAccess() {
            Log.permissions.info("Screen Recording access is missing")
        }
    }
}
