import CoreGraphics

/// Unit numbers (`CGDisplayUnitNumber`) of the displays that are online.
///
/// macOS numbers a new virtual display by how many virtual displays are online, not by which
/// numbers are free, so it can get the number another display still has. ScreenCaptureKit then
/// captures the other display (Osplay issue #71): the other computer would see a screen the user
/// never shared.
enum DisplayUnits {
    /// Whether `display` shares its unit number with another online display; nil while its own
    /// number is not known.
    static func collides(_ display: CGDirectDisplayID, units: [CGDirectDisplayID: UInt32]) -> Bool? {
        guard let unit = units[display] else { return nil }
        return units.contains { $0.key != display && $0.value == unit }
    }

    /// Only the numbers known to this process: a new display's arrives a moment after it is made
    /// (until then the number reads as `UInt32.max`, measured in Osplay on 2026-12-30).
    static func current() -> [CGDirectDisplayID: UInt32] {
        var count: UInt32 = 0
        guard CGGetOnlineDisplayList(0, nil, &count) == .success, count > 0 else { return [:] }
        var ids = [CGDirectDisplayID](repeating: 0, count: Int(count))
        guard CGGetOnlineDisplayList(count, &ids, &count) == .success else { return [:] }
        let units = ids.prefix(Int(count)).map { ($0, CGDisplayUnitNumber($0)) }.filter { $0.1 != UInt32.max }
        return Dictionary(units, uniquingKeysWith: { first, _ in first })
    }
}
