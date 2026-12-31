/// Text as names and titles may travel (docs/PROTOCOL.md "Conventions"): without control characters
/// and cut to a number of bytes, never inside a character.
enum WireText {
    static func cut(_ text: String, toBytes maximum: Int) -> String {
        var result = ""
        for character in text
        where !character.unicodeScalars.contains(where: { $0.properties.generalCategory == .control }) {
            guard result.utf8.count + String(character).utf8.count <= maximum else { break }
            result.append(character)
        }
        return result
    }
}
