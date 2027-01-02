using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Osdrop.App.Engine;
using Osdrop.App.Group;
using Osdrop.App.Interop;
using Osdrop.App.Services;

namespace Osdrop.App.Sharing;

/// <summary>A window of this PC on another computer, as the panel lists it.</summary>
public sealed record SharedWindowItem(uint Id, string Name, string ShownOn);

/// <summary>A computer the front window can go to; <paramref name="Text"/> names both.</summary>
public sealed record WindowTarget(string DeviceId, string Text);

/// <summary>
/// This PC's windows on other computers, as the panel shows them (the Mac's WindowsMenuSection): the
/// ones that are away, the computers the front window can go to, and why one did not go or came back.
/// </summary>
public sealed partial class WindowSharingViewModel : ObservableObject
{
    private readonly IGroupEngine _engine;
    private readonly GroupViewModel _group;
    private WindowSharingState _state = WindowSharingState.Empty;
    private IReadOnlyList<string> _viewers = [];
    private FrontWindow? _front;

    internal WindowSharingViewModel(IGroupEngine engine, GroupViewModel group)
    {
        _engine = engine;
        _group = group;
        _engine.EventReceived += received =>
        {
            if (received.Kind == EngineEventKind.WindowsChanged)
            {
                _ = RefreshAsync();
            }
        };
        _group.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName is nameof(GroupViewModel.HasConnectedOthers))
            {
                _ = RefreshAsync(); // the computers that show windows, and names, follow the members
            }
        };
    }

    public ObservableCollection<SharedWindowItem> Windows { get; } = [];

    public ObservableCollection<WindowTarget> Targets { get; } = [];

    /// <summary>Some computer can show a window, one is away, or there is something to say.</summary>
    [ObservableProperty]
    public partial bool IsShown { get; private set; }

    [ObservableProperty]
    [NotifyCanExecuteChangedFor(nameof(SendCommand))]
    public partial bool IsSending { get; private set; }

    /// <summary>Why no window can be sent now; null while one can, or no computer would show it.</summary>
    [ObservableProperty]
    public partial string? WhyNone { get; private set; }

    /// <summary>Why a window did not go or came back; null when there is nothing to say.</summary>
    [ObservableProperty]
    [NotifyPropertyChangedFor(nameof(HasNotice))]
    public partial string? Notice { get; private set; }

    public bool HasNotice => Notice is not null;

    public async Task RefreshAsync()
    {
        _viewers = await _engine.GetWindowViewersAsync().ConfigureAwait(true);
        _state = await _engine.GetSharedWindowsAsync().ConfigureAwait(true);
        Update();
    }

    /// <summary>Looks at the window the user worked in last; the panel asks when it opens.</summary>
    public async Task RefreshFrontWindowAsync()
    {
        _front = await _engine.GetFrontWindowAsync().ConfigureAwait(true);
        Update();
    }

    /// <summary>The result comes with the next WindowsChanged: the window, or a notice.</summary>
    [RelayCommand(CanExecute = nameof(CanSend))]
    private Task SendAsync(WindowTarget? target) =>
        target is null ? Task.CompletedTask : _engine.SendWindowAsync(target.DeviceId);

    private bool CanSend() => !IsSending;

    [RelayCommand]
    private Task BringBackAsync(SharedWindowItem? window) =>
        window is null ? Task.CompletedTask : _engine.BringWindowBackAsync(window.Id);

    [RelayCommand]
    private Task DismissNoticeAsync()
    {
        Notice = null;
        return _engine.DismissWindowNoticeAsync();
    }

    private void Update()
    {
        Windows.Clear();
        foreach (SharedWindow window in _state.Windows)
        {
            Windows.Add(new SharedWindowItem(
                window.Id, NameOf(window.Title, window.AppName),
                LocalizedText.Format(Localization.Strings.WindowsShownOn, _group.NameOf(window.DeviceId))));
        }
        Targets.Clear();
        if (_front is { Notice: WindowNotice.Ok } front)
        {
            foreach (string viewer in _viewers)
            {
                Targets.Add(new WindowTarget(viewer, LocalizedText.Format(
                    Localization.Strings.WindowsSend, NameOf(front.Title, front.AppName), _group.NameOf(viewer))));
            }
        }
        IsSending = _state.IsSending;
        WhyNone = _viewers.Count > 0 && _front is { } none ? Describe(none.Notice, string.Empty) : null;
        Notice = Describe(_state.Notice, _state.NoticeDeviceId);
        IsShown = _viewers.Count > 0 || Windows.Count > 0 || HasNotice;
    }

    private static string NameOf(string title, string appName) => title.Length > 0 ? title : appName;

    private string? Describe(WindowNotice notice, string deviceId) => notice switch
    {
        WindowNotice.Ok => null,
        WindowNotice.NoWindow => Localization.Strings.WindowsNoticeNoWindow,
        WindowNotice.FullScreen => Localization.Strings.WindowsNoticeFullScreen,
        WindowNotice.Elevated => Localization.Strings.WindowsNoticeElevated,
        WindowNotice.CannotMove => Localization.Strings.WindowsNoticeCannotMove,
        WindowNotice.TooMany => Localization.Strings.WindowsNoticeTooMany,
        WindowNotice.Refused => LocalizedText.Format(Localization.Strings.WindowsNoticeRefused, _group.NameOf(deviceId)),
        WindowNotice.NeedsUpdate => LocalizedText.Format(Localization.Strings.WindowsNoticeNeedsUpdate, _group.NameOf(deviceId)),
        WindowNotice.Disconnected => LocalizedText.Format(Localization.Strings.WindowsNoticeDisconnected, _group.NameOf(deviceId)),
        WindowNotice.NoMonitor => Localization.Strings.WindowsNoticeNoMonitor,
        _ => Localization.Strings.WindowsNoticePictureFailed,
    };
}
