import AppKit
import CoreBridge
import SwiftUI

/// This Mac's windows on other computers, in the menu: send the front window, bring one back.
struct WindowsMenuSection: View {
    let windows: WindowSharingController
    let group: GroupController
    /// The window that would go; read when the menu opens, because it needs the other app.
    @State private var candidate: String?

    private var viewers: [GroupMember] {
        group.members.filter { $0.isConnected && group.windowViewers.contains($0.deviceID) }
    }

    var body: some View {
        if !viewers.isEmpty || !windows.windows.isEmpty || windows.notice != nil {
            VStack(alignment: .leading, spacing: Theme.Spacing.medium) {
                Divider()
                Text("windows.title")
                    .font(Theme.Typography.title)
                ForEach(windows.windows) { window in
                    SharedWindowRow(window: window, computer: group.name(of: window.device)) {
                        windows.bringBack(window.id)
                    }
                }
                if let candidate {
                    ForEach(viewers) { member in
                        Button("windows.send \(candidate) \(member.name)") {
                            Task { await windows.send(to: member.deviceID) }
                        }
                        .disabled(windows.isSending)
                    }
                }
                if let notice = windows.notice {
                    WindowNoticeBanner(notice: notice, dismiss: windows.dismissNotice)
                }
            }
            .font(Theme.Typography.body)
            .onAppear { candidate = windows.candidateTitle() }
        }
    }
}

private struct SharedWindowRow: View {
    let window: WindowSharingController.SharedWindow
    let computer: String
    let bringBack: () -> Void

    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: Theme.Spacing.medium) {
            Image(systemName: Theme.Symbol.window)
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: Theme.Spacing.small) {
                Text(window.title.isEmpty ? window.appName : window.title)
                    .lineLimit(1)
                Text("windows.shownOn \(computer)")
                    .font(Theme.Typography.caption)
                    .foregroundStyle(Theme.Colors.secondary)
            }
            Spacer()
            Button("windows.bringBack", action: bringBack)
        }
    }
}

private struct WindowNoticeBanner: View {
    let notice: WindowNotice
    let dismiss: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: Theme.Spacing.small) {
            Label(message, systemImage: Theme.Symbol.warning)
                .foregroundStyle(Theme.Colors.warning)
                .fixedSize(horizontal: false, vertical: true)
            HStack(spacing: Theme.Spacing.medium) {
                if notice == .needsScreenRecording, let url = Tunables.Permissions.screenRecordingSettings {
                    Button("windows.openScreenRecording") { NSWorkspace.shared.open(url) }
                }
                Button("clipboard.dismiss", action: dismiss)
            }
        }
        .font(Theme.Typography.caption)
    }

    private var message: LocalizedStringKey {
        switch notice {
        case .needsAccessibility: "menu.accessibility.missing"
        case .needsScreenRecording: "windows.notice.screenRecording"
        case .noWindow: "windows.notice.noWindow"
        case .fullScreen: "windows.notice.fullScreen"
        case .cannotMove: "windows.notice.cannotMove"
        case .tooMany: "windows.notice.tooMany"
        case .refused(let name): "windows.notice.refused \(name)"
        case .needsUpdate(let name): "windows.notice.needsUpdate \(name)"
        case .disconnected(let name): "windows.notice.disconnected \(name)"
        case .failed: "windows.notice.failed"
        }
    }
}
