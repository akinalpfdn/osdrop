using Osdrop.App.Engine;
using Osdrop.App.Group;
using Osdrop.App.Interop;
using Osdrop.App.Services;
using Osdrop.App.Sharing;
using Xunit;

namespace Osdrop.App.Tests;

/// <summary>The panel's windows section with a fake engine: what can go where, what is away, and the notices.</summary>
public sealed class WindowSharingViewModelTests
{
    private const string _self = "30303030303030303030303030303030";
    private const string _laptop = "31313131313131313131313131313131";
    private const string _old = "32323232323232323232323232323232";

    private static async Task<(FakeEngine Engine, GroupViewModel Group, WindowSharingViewModel Sharing)> MakeAsync()
    {
        var engine = new FakeEngine();
        engine.Members.Add(new GroupMember(_self, "PC", Platform.Windows, IsSelf: true, IsConnected: false, FakeEngine.AllAllowed));
        engine.Members.Add(new GroupMember(_laptop, "Laptop", Platform.MacOS, IsSelf: false, IsConnected: true, FakeEngine.AllAllowed));
        engine.Members.Add(new GroupMember(_old, "Old", Platform.MacOS, IsSelf: false, IsConnected: true, FakeEngine.AllAllowed));
        var group = new GroupViewModel(engine);
        var sharing = new WindowSharingViewModel(engine, group);
        await group.RefreshAsync();
        return (engine, group, sharing);
    }

    private static WindowSharingState State(WindowNotice notice, bool sending = false, params SharedWindow[] windows) =>
        new(windows, sending, notice, notice == WindowNotice.Ok ? string.Empty : _laptop);

    [Fact]
    public async Task NothingIsShownWhileNoComputerShowsWindows()
    {
        (FakeEngine engine, _, WindowSharingViewModel sharing) = await MakeAsync();
        engine.FrontWindow = new FrontWindow(WindowNotice.NoWindow);
        await sharing.RefreshFrontWindowAsync();
        Assert.False(sharing.IsShown);
        Assert.Null(sharing.WhyNone);
    }

    [Fact]
    public async Task TheFrontWindowIsOfferedToTheComputersThatShowWindowsOnly()
    {
        (FakeEngine engine, GroupViewModel group, WindowSharingViewModel sharing) = await MakeAsync();
        engine.WindowViewers.Add(_laptop);
        engine.FrontWindow = new FrontWindow(WindowNotice.Ok, "Notepad", "notes.txt");
        await group.RefreshAsync(); // it connected
        await sharing.RefreshFrontWindowAsync();
        WindowTarget target = Assert.Single(sharing.Targets);
        Assert.Equal(LocalizedText.Format(Localization.Strings.WindowsSend, "notes.txt", "Laptop"), target.Text);
        Assert.True(sharing.IsShown);
        Assert.Null(sharing.WhyNone);

        await sharing.SendCommand.ExecuteAsync(target);
        Assert.Equal([_laptop], engine.WindowSends);
    }

    [Fact]
    public async Task AWindowThatCannotGoIsExplainedInsteadOfOffered()
    {
        (FakeEngine engine, GroupViewModel group, WindowSharingViewModel sharing) = await MakeAsync();
        engine.WindowViewers.Add(_laptop);
        engine.FrontWindow = new FrontWindow(WindowNotice.Elevated);
        await group.RefreshAsync();
        await sharing.RefreshFrontWindowAsync();
        Assert.Empty(sharing.Targets);
        Assert.Equal(Localization.Strings.WindowsNoticeElevated, sharing.WhyNone);
        Assert.False(sharing.HasNotice);
    }

    [Fact]
    public async Task NoSecondWindowIsSentWhileOneIsOnItsWay()
    {
        (FakeEngine engine, _, WindowSharingViewModel sharing) = await MakeAsync();
        engine.SharedWindows = State(WindowNotice.Ok, sending: true);
        engine.Raise(new EngineEvent(EngineEventKind.WindowsChanged));
        await Task.Yield();
        Assert.False(sharing.SendCommand.CanExecute(new WindowTarget(_laptop, string.Empty)));

        engine.SharedWindows = State(WindowNotice.Ok);
        await sharing.RefreshAsync();
        Assert.True(sharing.SendCommand.CanExecute(new WindowTarget(_laptop, string.Empty)));
    }

    [Fact]
    public async Task AWindowThatIsAwayCanBeBroughtBackEvenAfterItsComputerLeft()
    {
        (FakeEngine engine, _, WindowSharingViewModel sharing) = await MakeAsync();
        engine.SharedWindows = State(WindowNotice.Ok, sending: false, new SharedWindow(7, _laptop, "Notepad", string.Empty));
        await sharing.RefreshAsync();
        SharedWindowItem window = Assert.Single(sharing.Windows);
        Assert.Equal("Notepad", window.Name);
        Assert.Equal(LocalizedText.Format(Localization.Strings.WindowsShownOn, "Laptop"), window.ShownOn);
        Assert.True(sharing.IsShown);

        await sharing.BringBackCommand.ExecuteAsync(window);
        Assert.Equal([7U], engine.WindowsBroughtBack);
    }

    [Fact]
    public async Task ANoticeNamesTheComputerUntilDismissed()
    {
        (FakeEngine engine, _, WindowSharingViewModel sharing) = await MakeAsync();
        engine.SharedWindows = State(WindowNotice.Disconnected);
        await sharing.RefreshAsync();
        Assert.Equal(LocalizedText.Format(Localization.Strings.WindowsNoticeDisconnected, "Laptop"), sharing.Notice);
        Assert.True(sharing.IsShown);

        await sharing.DismissNoticeCommand.ExecuteAsync(null);
        Assert.False(sharing.HasNotice);
        Assert.Equal(1, engine.WindowNoticeDismissals);
    }
}
