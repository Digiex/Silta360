// The configuration page, the same in the standalone app and in a dashboard plugin: what the plugin is doing, and
// rows that change it.
using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Adk360.Controls;
using Adk360.Platform;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Threading;

namespace Silta360;

public sealed class SiltaView : UserControl
{
    sealed class Row
    {
        public string Title;
        public string Detail;
        public Func<Task> Run;
    }

    const string IpNotice = "In a room, the consoles connect to each other directly, so everyone in the room can see "
        + "your public IP address, as in any peer-to-peer game. With automatic lobbies on, this console joins a game's "
        + "lobby when the game hosts or looks for System Link players. On a console where hosting cannot be detected, "
        + "it also joins when anyone else looks for players of the game you are running, even if you are playing alone. "
        + "Turn automatic lobbies on?";

    readonly TextBlock heading = new() { Text = "Silta360", FontSize = 40, Foreground = Brushes.White };
    readonly TextBlock status = new() { FontSize = 22, Foreground = Brushes.Gainsboro, TextWrapping = TextWrapping.Wrap };
    readonly TileGrid list = new()
    {
        TileWidth = 900,
        TileHeight = 76,
        Spacing = 6,
        Lines = 1,
        Height = 420,
        Direction = ScrollDirection.Vertical,
    };
    readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromSeconds(1) };
    string shown = "";
    string message = "";
    bool busy;

    readonly string pluginPath;

    // pluginPath: the console plugin's file, from the folder of the running app or dashboard.
    public SiltaView(string pluginPath = Silta.PluginFile)
    {
        this.pluginPath = pluginPath;
        list.TileTemplate = new RowTemplate(item =>
        {
            var row = (Row)item;
            return new RowData { Title = row.Title, Detail = row.Detail, ArtSeed = (uint)row.Title.GetHashCode() };
        });
        list.ItemInvoked += async (_, e) => await Invoke((Row)e.Item);
        ButtonLegend.SetAButtonText(list, "select");
        Content = new StackPanel
        {
            Margin = new Thickness(80, 50),
            Spacing = 22,
            Children = { heading, status, list },
        };
        timer.Tick += (_, _) => Refresh();
        AttachedToVisualTree += (_, _) => { Refresh(); timer.Start(); FocusHelper.Focus(list); };
        DetachedFromVisualTree += (_, _) => timer.Stop();
    }

    // Loads the plugin if it isn't, and shows the result. For the host to call once at start.
    public void EnsureLoaded()
    {
        if (!Silta.IsLoaded)
            message = Silta.Load(pluginPath) ?? "";
        Refresh();
    }

    void Refresh()
    {
        SiltaState state;
        try { state = Silta.State(); }
        catch (Exception e) { status.Text = "The plugin's library could not be used: " + e.Message; return; }
        status.Text = Describe(state) + (message.Length > 0 ? "\n" + message : "");
        var rows = new List<object>();
        if (!state.Loaded)
            rows.Add(new Row { Title = "Start Silta360", Detail = "until the console restarts", Run = () => { message = Silta.Load(pluginPath) ?? ""; return Task.CompletedTask; } });
        else
        {
            rows.Add(new Row { Title = "Room", Detail = state.Room.Length > 0 ? state.Room : "none", Run = EnterRoom });
            rows.Add(new Row { Title = "New private room", Detail = "makes a name to share with friends", Run = NewRoom });
            if (state.Room.Length > 0)
                rows.Add(new Row { Title = "Leave the room", Detail = "", Run = () => { Silta.Leave(); return Task.CompletedTask; } });
            rows.Add(new Row { Title = "Automatic lobbies", Detail = state.Automatic ? "on" : "off", Run = () => ToggleAutomatic(state.Automatic) });
        }
        // The list is redrawn only when what it shows changed, so the selection stays put.
        string key = "";
        foreach (Row row in rows)
            key += row.Title + "\u0001" + row.Detail + "\u0002";
        if (key == shown)
            return;
        shown = key;
        int at = Math.Clamp(list.SelectedIndex, 0, rows.Count - 1);
        list.ShowItems(rows, at, 0);
    }

    static string Describe(SiltaState state)
    {
        if (!state.Loaded)
            return "Silta360 is not running on this console.";
        string where = !state.InRoom ? (!state.Automatic ? "Not in a room." : state.Hosting ? "A game here hosts; waiting for someone to look for players." : "Waiting for a game to use System Link.")
            : state.InLobby ? $"In the automatic lobby of game {state.TitleId:X8}." : $"In the room \"{state.Room}\".";
        string net = state.InRoom ? $" Relays {state.RelaysUp} of {state.Relays}, players connected: {state.Peers}." : "";
        string frames = state.FramesOut + state.FramesIn > 0 ? $" Frames sent {state.FramesOut}, received {state.FramesIn}." : "";
        string clock = state.ClockFromNetwork ? "" : " The time could not be had from the network; the console's clock must be right.";
        return where + net + frames + clock;
    }

    async Task Invoke(Row row)
    {
        if (busy)
            return;
        busy = true;
        message = "";
        try { await row.Run(); }
        catch (Exception e) { message = e.Message; }
        busy = false;
        Refresh();
        FocusHelper.Focus(list);
    }

    async Task EnterRoom()
    {
        string name = await Guide.ShowKeyboardAsync("Silta360", "The room's name. Everyone who enters the same name plays together.",
            Silta.State().Room, Silta.RoomNameMax);
        if (name == null)
            return;
        name = name.Trim();
        message = name.Length == 0 ? "" : Silta.Join(name) ? "" : "The plugin did not take the request.";
    }

    Task NewRoom()
    {
        string name = Silta.NewRoomName();
        message = Silta.Join(name) ? "Share the room's name with the people you want to play with." : "The plugin did not take the request.";
        return Task.CompletedTask;
    }

    async Task ToggleAutomatic(bool on)
    {
        if (!on)
        {
            int? answer = await Guide.ShowMessageBoxAsync("Automatic lobbies", IpNotice, new[] { "Turn on", "Cancel" });
            if (answer != 0)
                return;
        }
        Silta.SetAutomatic(!on);
    }
}
