// The configuration page, the same in the standalone app and in a dashboard plugin: what the plugin is doing, and
// rows that change it.
using System;
using System.Collections.Generic;
using System.Linq;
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

    // Told once, before automatic lobbies do anything; not asked.
    const string NoticeTitle = "Public lobbies are automatic";
    const string Notice = "Host or look for players in a System Link game, and Silta360 does the rest. You only join "
        + "private rooms yourself. You can turn this off here.\n\n"
        + "Your gamertag is sent to the players you connect to. Your public IP address can be seen by anyone who "
        + "joins or watches a public lobby of the game, not only by those players. In a private room, only people "
        + "who know the room's name can see it.\n\n";
    const string NoticeListed = "You're asked each time you host. Name the lobby, and its name, the game and the number "
        + "of players are public. Say no, and nothing is.";
    const string NoticeUnwatched = "On this console hosting can't be told apart, so it also joins when anyone else looks "
        + "for players of the game you are running, even if you are playing alone.";
    bool noticeUp;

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
        AttachedToVisualTree += (_, _) => { ReadSlot(); Refresh(); timer.Start(); FocusHelper.Focus(list); };
        DetachedFromVisualTree += (_, _) => timer.Stop();
    }

    // Loads the plugin if it isn't, and shows the result. For the host to call once at start.
    public void EnsureLoaded()
    {
        if (!Silta.IsLoaded)
            message = Silta.Load(pluginPath) ?? "";
        Refresh();
    }

    // Read when the page opens and after a change: it reads a file.
    int slot = -1;

    void ReadSlot()
    {
        try { slot = Silta.SlotState(pluginPath); }
        catch (Exception) { slot = -1; }
    }

    const string SlotNotice = "Silta360 will be loaded by the console's launcher every time the console starts, from "
        + "the place it is in now, so do not move or delete this app afterwards without turning this off first. A "
        + "plugin loaded this early can, if something is wrong with it, keep the console from starting; the launcher's "
        + "settings file as it is now is kept beside it as launch.ini.before-silta360. Without this, Silta360 starts "
        + "when you open this app. Turn it on?";

    async Task ToggleSlot(bool on)
    {
        if (!on)
        {
            int? answer = await Guide.ShowMessageBoxAsync("Start with the console", SlotNotice, new[] { "Turn on", "Cancel" });
            if (answer != 0)
                return;
        }
        message = Silta.SetSlot(!on, pluginPath) ?? "";
        ReadSlot();
    }

    void Refresh()
    {
        SiltaState state;
        try { state = Silta.State(); }
        catch (Exception e) { status.Text = "The plugin's library could not be used: " + e.Message; return; }
        status.Text = Describe(state) + (message.Length > 0 ? "\n" + message : "");
        if (state.Loaded && !state.NoticeSeen && !noticeUp)
            _ = ShowNotice(state.HostWatch);
        var rows = new List<object>();
        if (!state.Loaded)
            rows.Add(new Row { Title = "Start Silta360", Detail = "until the console restarts", Run = () => { message = Silta.Load(pluginPath) ?? ""; return Task.CompletedTask; } });
        else
        {
            rows.Add(new Row { Title = "Room", Detail = state.Room.Length > 0 ? state.Room : "none", Run = EnterRoom });
            rows.Add(new Row { Title = "New private room", Detail = "makes a name to share with friends", Run = NewRoom });
            if (state.Room.Length > 0)
                rows.Add(new Row { Title = "Leave the room", Detail = "", Run = () => { Silta.Leave(); return Task.CompletedTask; } });
            if (state.LobbyCode.Length > 0)
                rows.Add(new Row { Title = state.LobbyOwn ? "Your lobby" : "Lobby", Detail = (Clean(state.LobbyLabel) + " " + state.LobbyCode).Trim()
                    + (state.LobbyOwn ? ", tell friends the code" : ""), Run = () => Task.CompletedTask });
            rows.Add(new Row { Title = "Automatic lobbies", Detail = state.Automatic ? "on" : "off", Run = () => ToggleAutomatic(state.Automatic) });
            if (state.HasNotifications)
                rows.Add(new Row { Title = "Notifications", Detail = state.Notifications ? "on" : "off", Run = () => { Silta.SetNotifications(!state.Notifications); return Task.CompletedTask; } });
            if (slot == Silta.SlotOn || slot == Silta.SlotOff)
                rows.Add(new Row { Title = "Start with the console", Detail = slot == Silta.SlotOn ? "on" : "off", Run = () => ToggleSlot(slot == Silta.SlotOn) });
            bool builtIn = state.RelayList.Count == 0 || state.RelayList[0] == BuiltInFirst;
            rows.Add(new Row { Title = "Add a relay", Detail = builtIn ? "the built-in relays are in use" : string.Join(", ", state.RelayList.Select(Host)), Run = AddRelay });
            if (!builtIn)
                rows.Add(new Row { Title = "Use the built-in relays", Detail = "", Run = () => { Silta.BuiltInRelays(); return Task.CompletedTask; } });
            // The public directory: asked for again while the page is shown, so the plugin stops reading it after.
            if (state.HasGames && browseTick++ % 30 == 0)
                Silta.Browse();
            foreach (SiltaGame game in state.Games)
                rows.Add(new Row { Title = GameName(game), Detail = GameDetail(game), Run = () => JoinLobby(game) });
            if (state.HasGames && state.Games.Count == 0)
                rows.Add(new Row { Title = "Games being hosted", Detail = state.Browsing ? "none in the last three days" : "looking", Run = () => Task.CompletedTask });
            if (state.Unreachable > 0)
                rows.Add(new Row
                {
                    Title = state.Unreachable == 1 ? "1 player could not be reached" : $"{state.Unreachable} players could not be reached",
                    Detail = "no direct connection; it is tried again every half minute",
                    Run = () => Guide.ShowMessageBoxAsync("No connection", "Silta360 connects consoles to each other directly, and "
                        + "with this player that did not work. It is usually a router or a mobile network, on one side or both, "
                        + "that gives every connection a different outside port. It is tried again every half minute while both "
                        + "are in the room. Other players are not affected, but a game needs every player connected to the host.",
                        new[] { "OK" }),
                });
            foreach (SiltaPeer peer in state.PeerList)
            {
                // A name is what that player sent, not proof: two with the same one are told apart by their ids.
                string id = peer.Id.Substring(0, 4);
                bool shared = peer.Name.Length > 0 && state.PeerList.Count(other => other.Name == peer.Name) > 1;
                string title = peer.Name.Length == 0 ? "Player " + id : shared ? $"{peer.Name} ({id})" : peer.Name;
                rows.Add(new Row { Title = title, Detail = peer.How, Run = () => Task.CompletedTask });
            }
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

    int browseTick;

    // A stranger published the name: what is shown is short and on one line.
    static string Clean(string text) => new string(text.Where(c => !char.IsControl(c)).ToArray()).Trim();

    static string GameName(SiltaGame game)
    {
        string name = Clean(game.Name);
        return name.Length > 0 ? name : $"Game {game.TitleId:X8}";
    }

    static string GameDetail(SiltaGame game)
    {
        // Counted in the lobby by this console, or the hosts' own word where it is not counted.
        string players = game.Players == 1 ? "1 player" : $"{game.Players} players";
        // One host's own lobby: its name and the code friends are told.
        if (game.Hosting && game.Code.Length > 0)
            return $"{(Clean(game.Label) + " " + game.Code).Trim()}, {players}" + (game.Counted ? " in the lobby" : "");
        if (game.Hosting)
            return game.Counted ? $"hosted now, {players} in the lobby" : $"hosted now, {players}";
        if (game.Counted && game.Players > 0)
            return $"{players} in the lobby";
        uint minutes = game.AgeSeconds / 60;
        return minutes < 1 ? "hosted a moment ago" : minutes < 60 ? $"hosted {minutes} min ago"
            : minutes < 48 * 60 ? $"hosted {minutes / 60} h ago" : $"hosted {minutes / (24 * 60)} days ago";
    }

    async Task JoinLobby(SiltaGame game)
    {
        int? answer = await Guide.ShowMessageBoxAsync(GameName(game), (game.Code.Length > 0 ? $"Join lobby {game.Code}?" : "Join this game's public lobby?") + " Then start the game "
            + "and look for System Link games in it. You leave the lobby when the game ends or the console restarts. "
            + "Anyone who joins or watches this lobby can see your public IP address, and its players are sent your gamertag.", new[] { "Join", "Cancel" });
        if (answer == 0)
            message = Silta.Visit(game.Lobby) ? "" : "The plugin did not take the request.";
    }

    static string Describe(SiltaState state)
    {
        if (!state.Loaded)
            return "Silta360 is not running on this console.";
        string where = !state.InRoom ? (!state.Automatic ? "Not in a room." : state.Hosting ? "A game here hosts; waiting for someone to look for players." : "Waiting for a game to use System Link.")
            : state.InLobby ? $"In the automatic lobby{(state.LobbyNumber > 1 ? " " + state.LobbyNumber : "")} of game {state.TitleId:X8}." : $"In the room \"{state.Room}\".";
        string net = state.InRoom ? $" Relays {state.RelaysUp} of {state.Relays}, players connected: {state.Peers}{(state.Unreachable > 0 ? $", not reached: {state.Unreachable}" : "")}." : "";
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

    // The first of the plugin's built-in relays: a list that starts with it is the built-in one.
    const string BuiltInFirst = "wss://nos.lol";

    static string Host(string url) => url.StartsWith("wss://") ? url.Substring(6) : url;

    async Task AddRelay()
    {
        string url = await Guide.ShowKeyboardAsync("Silta360", "A relay's address, like wss://relay.example. Everyone in a room must use at least one relay the others use too.",
            "wss://", Silta.RelayMax);
        if (url == null)
            return;
        url = url.Trim();
        if (url.Length <= 6)
            return;
        message = !url.StartsWith("wss://") ? "A relay's address starts with wss://."
            : Silta.AddRelay(url) ? "" : "The plugin did not take the request.";
    }

    Task NewRoom()
    {
        string name = Silta.NewRoomName();
        message = Silta.Join(name) ? "Share the room's name with the people you want to play with." : "The plugin did not take the request.";
        return Task.CompletedTask;
    }

    Task ToggleAutomatic(bool on)
    {
        Silta.SetAutomatic(!on);
        return Task.CompletedTask;
    }

    // The first time the page is open with the plugin running: the notice, closed with either button or B. Until
    // the plugin hears that it was closed, automatic lobbies do nothing.
    async Task ShowNotice(bool hostWatch)
    {
        noticeUp = true;
        try
        {
            await Guide.ShowMessageBoxAsync(NoticeTitle, Notice + (hostWatch ? NoticeListed : NoticeUnwatched), new[] { "Got it", "Settings" });
            if (!Silta.CloseNotice())
                message = "The plugin did not take the request.";
        }
        catch (Exception e) { message = e.Message; }
        finally { noticeUp = false; }
    }
}
