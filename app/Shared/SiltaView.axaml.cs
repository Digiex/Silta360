// The configuration page's behaviour: which of its screens shows, what each says, and what its buttons do.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Adk360.Controls;
using Adk360.Input;
using Adk360.Platform;
using Avalonia;
using Avalonia.Animation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Styling;
using Avalonia.Threading;

namespace Silta360;

public sealed partial class SiltaView : UserControl
{
    enum Screen { None, Off, Notice, Bridge, Settings }

    const string NoticeTitle = "Public lobbies are automatic";
    const string NoticeLead = "Host or look for players in a System Link game, and Silta360 does the rest. You only join "
        + "private rooms yourself. You can turn this off in Settings.";
    const string NoticeSees = "Your gamertag is sent to the players you connect to. Your public IP address can be seen by anyone who "
        + "joins or watches a public lobby of the game, not only by those players. In a private room, only people "
        + "who know the room's name can see it.";
    const string NoticeLists = "You're asked each time you host. Name the lobby, and its name, the game and the number "
        + "of players are public. Say no, and nothing is.";
    const string NoticeUnwatched = "On this console hosting can't be told apart, so it also joins when anyone else looks "
        + "for players of the game you are running, even if you are playing alone.";
    const string NotTaken = "The plugin did not take the request.";

    readonly SiltaSource silta;
    readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromSeconds(1) };
    // The dashboard's covers, or x360db's.
    readonly Action<uint, Action<IImage>> covers;
    readonly Launcher launcher;
    readonly Rooms rooms;
    readonly List<GameItem> games = new();
    List<PylonItem> pylons = new();
    CancellationTokenSource sparking;
    double sparkUntil;

    Screen screen;
    bool settingsOpen, noticeClosed, busy;
    long shownAt;
    string message = "", settingsShown = "";
    // A message stands where the page says what is going on, so it goes again after a while.
    const int MessageMs = 12000;
    string timedMessage = "";
    long messageAt;
    Control lastFocus;
    int slot = -1, browseTick;

    public SiltaView() : this(Silta.PluginFile) { }

    // pluginPath: the console plugin's file, from the folder of the running app or dashboard.
    public SiltaView(string pluginPath, Action<uint, Action<IImage>> covers = null, Launcher launcher = null, Rooms rooms = null)
        : this(new SiltaSource(pluginPath), covers, launcher, rooms) { }

    public SiltaView(SiltaSource silta, Action<uint, Action<IImage>> covers = null, Launcher launcher = null, Rooms rooms = null)
    {
        this.launcher = launcher ?? new Launcher();
        this.rooms = rooms ?? new Rooms();
        this.silta = silta;
        this.covers = covers ?? Covers.Get;
        InitializeComponent();
        NoticeSeen.Text = NoticeSees;
        On(EnterButton, EnterRoom);
        On(NewButton, NewRoom);
        On(LeaveButton, () => { Take(silta.Leave()); return Task.CompletedTask; });
        On(UnreachableButton, ExplainUnreachable);
        On(SettingsButton, () => { settingsOpen = true; return Task.CompletedTask; });
        On(StartButton, () => { message = silta.Load() ?? ""; return Task.CompletedTask; });
        On(GotItButton, () => CloseNotice(false));
        On(NoticeSettingsButton, () => CloseNotice(true));
        Games.ItemInvoked += (_, e) => _ = Invoke(() => Choose((GameItem)e.Item));
        Games.SelectionChanged += (_, _) => ShowAction();
        Settings.ItemInvoked += (_, e) => _ = Invoke(((SettingItem)e.Item).Run);
        Games.EdgeReached += (_, e) =>
        {
            if (e.Edge == Edge.Bottom)
                e.Handled = FocusFirst(Actions);
        };
        AddHandler(GamePad.ButtonDownEvent, OnButton);
        AddHandler(GamePad.ThumbStickMovedEvent, OnStick);
        AddHandler(GotFocusEvent, (_, e) =>
        {
            // The host gives the page itself the focus: it goes on to what is used first.
            if (ReferenceEquals(e.Source, this))
                Dispatcher.UIThread.Post(FocusDefault);
            else
                lastFocus = e.Source as Control;
        });
        timer.Tick += (_, _) => Refresh();
        AttachedToVisualTree += (_, _) => { ReadSlot(); Refresh(); timer.Start(); FocusDefault(); };
        DetachedFromVisualTree += (_, _) => { timer.Stop(); StopSpark(); };
    }

    // Loads the plugin if it isn't, and shows the result. For the host to call once at start.
    public void EnsureLoaded()
    {
        if (!silta.IsLoaded)
            message = silta.Load() ?? "";
        Refresh();
    }

    void On(ActionButton button, Func<Task> run) => button.Pressed += (_, _) => _ = Invoke(run);

    async Task Invoke(Func<Task> run)
    {
        // A button still held from opening the page doesn't close the notice before it is seen.
        if (busy || (screen == Screen.Notice && Environment.TickCount64 - shownAt < 500))
            return;
        busy = true;
        message = "";
        Control had = lastFocus;
        try { await run(); }
        catch (Exception e) { message = e.Message; }
        busy = false;
        Screen before = screen;
        Refresh();
        // The console's own dialogs may have taken the focus.
        if (screen == before && had != null && had.IsEffectivelyVisible)
            FocusHelper.Focus(had);
        else
            FocusDefault();
    }

    void Take(bool taken)
    {
        if (!taken)
            message = NotTaken;
    }

    // Read when the page opens and after a change: it reads a file.
    void ReadSlot()
    {
        try { slot = silta.SlotState(); }
        catch (Exception) { slot = -1; }
    }

    // ---- What shows ----

    void Refresh()
    {
        SiltaState state;
        try { state = silta.State(); }
        catch (Exception e)
        {
            state = new SiltaState();
            if (message.Length == 0)
                message = "The plugin's library could not be used: " + e.Message;
        }
        // Until the plugin hears that the notice was closed, automatic lobbies do nothing.
        Screen now = !state.Loaded ? Screen.Off : !state.NoticeSeen && !noticeClosed ? Screen.Notice : settingsOpen ? Screen.Settings : Screen.Bridge;
        if (message != timedMessage)
            (timedMessage, messageAt) = (message, Environment.TickCount64);
        else if (message.Length > 0 && now != Screen.Off && Environment.TickCount64 - messageAt > MessageMs)
            message = timedMessage = "";
        ShowHeading(now, state);
        ShowPlayers(now, state);
        if (now == Screen.Bridge)
        {
            ShowGames(state);
            LeaveButton.IsVisible = state.Room.Length > 0;
            UnreachableButton.IsVisible = state.Unreachable > 0;
            UnreachableButton.Content = $"{state.Unreachable} not reached";
        }
        if (now == Screen.Settings)
            ShowSettings(state);
        if (now == Screen.Notice)
        {
            NoticeListedTitle.Text = state.HostWatch ? "What gets listed" : "When it joins";
            NoticeListed.Text = state.HostWatch ? NoticeLists : NoticeUnwatched;
        }
        if (now == Screen.Off)
            OffText.Text = message.Length > 0 ? message : "It stays on until the console restarts. You can make it start with the console in Settings.";
        // The public directory: asked for again while the page is shown, so the plugin stops reading it after.
        if (state.Loaded && state.HasGames && browseTick++ % 30 == 0)
            silta.Browse();

        OffPanel.IsVisible = now == Screen.Off;
        NoticePanel.IsVisible = now == Screen.Notice;
        BridgePanel.IsVisible = now == Screen.Bridge;
        Settings.IsVisible = now == Screen.Settings;
        bool changed = now != screen;
        if (changed)
            shownAt = Environment.TickCount64;
        screen = now;
        // What had the focus may have gone: the button to leave, once left.
        if (changed || (!busy && lastFocus != null && !lastFocus.IsEffectivelyVisible))
            FocusDefault();
    }

    void ShowHeading(Screen now, SiltaState state)
    {
        Haze haze = Haze.Idle;
        string lead = "", title, sub;
        if (now == Screen.Off)
        {
            haze = Haze.Off;
            title = "The bridge is down";
            sub = "Silta360 is not running on this console.";
        }
        else if (now == Screen.Notice)
        {
            haze = Haze.Lobby;
            title = NoticeTitle;
            sub = NoticeLead;
        }
        else if (now == Screen.Settings)
        {
            haze = Haze.Settings;
            title = "Settings";
            sub = "The bridge stays up while you change things."
                + (state.FramesOut + state.FramesIn > 0 ? $"\nFrames sent {state.FramesOut}, received {state.FramesIn}." : "");
        }
        else if (LobbyOf(state) is { } lobby)
        {
            haze = Haze.Lobby;
            title = lobby.Name.Length > 0 ? $"You\u2019re in the {lobby.Name} lobby" : "You\u2019re in a game\u2019s lobby";
            string which = string.Join(", ", new[] { lobby.Label, lobby.Code.Length > 0 ? "code " + lobby.Code : "" }.Where(part => part.Length > 0));
            sub = (state.LobbyOwn ? "Your lobby: " : "") + (which.Length > 0 ? which + ". " : "") + OnBridge(state)
                + (state.LobbyOwn ? "\nTell your friends the code." : "\nStart the game, then look for System Link games in it.");
        }
        else if (state.Room.Length > 0)
        {
            haze = Haze.Private;
            lead = "Your private room. Share this name with your friends:";
            title = state.Room;
            sub = "";
        }
        else
        {
            title = "Nobody on the bridge yet";
            sub = !state.Automatic ? "Automatic lobbies are off. Make a private room, or turn them on in Settings."
                : state.Hosting ? "A game here hosts. Waiting for someone to look for players." : "Waiting for a game to use System Link.";
        }
        if (now is Screen.Bridge or Screen.Settings && !state.ClockFromNetwork && haze != Haze.Private && haze != Haze.Lobby)
            sub = sub.Split('\n')[0] + " The time could not be had from the network, so check that the console\u2019s clock is right.";
        bool room = lead.Length > 0;
        if (message.Length > 0 && now != Screen.Off)
        {
            if (room)
                lead = message;
            else
                sub = message;
        }
        Lead.IsVisible = room;
        Lead.Text = lead;
        Title.Text = title;
        // A long room name takes two lines.
        bool wrapped = room && title.Length > 36;
        Title.TextWrapping = wrapped ? TextWrapping.Wrap : TextWrapping.NoWrap;
        Title.MaxWidth = wrapped ? TitleBox.MaxWidth : double.PositiveInfinity;
        Title.FontSize = wrapped ? 30 : room ? 60 : 42;
        TitleBox.Height = room ? 72 : 50;
        Canvas.SetTop(TitleBox, room ? 60 : 32);
        Sub.Text = sub;
        Scene.Haze = LeftRib.Haze = RightRib.Haze = haze;

        bool relays = state.Loaded && state.Relays > 0;
        Bars.Count = relays ? Math.Min(state.Relays, 4) : 3;
        Bars.Up = relays ? state.RelaysUp : 0;
        Relays.Text = relays ? $"{state.RelaysUp} of {state.Relays} relays up" : "Relays not in use";
    }

    static string OnBridge(SiltaState state)
    {
        int players = state.PeerList.Count(peer => peer.Connected) + 1;
        return players == 1 ? "Only you on the bridge so far." : $"{players} players on the bridge.";
    }

    // The game's lobby the console is in: joined by itself, or picked from the list, which is a room with the lobby's
    // name. Null in a private room and in none.
    static (string Name, string Label, string Code)? LobbyOf(SiltaState state)
    {
        const string prefix = "Silta360 lobby ";
        SiltaGame listed = null;
        uint title = 0;
        string code = state.LobbyCode;
        if (state.Room.Length > 0)
        {
            string[] parts = state.Room.StartsWith(prefix) ? state.Room.Substring(prefix.Length).Split(' ') : Array.Empty<string>();
            if (parts.Length == 0 || parts[0].Length != 8 || !uint.TryParse(parts[0], System.Globalization.NumberStyles.HexNumber, null, out title))
                return null;
            // A code has letters; a number counts the game's shared lobbies.
            code = parts.Length > 1 && parts[1].Length > 1 ? parts[1] : "";
            listed = state.Games.FirstOrDefault(game => game.Lobby == state.Room);
        }
        else if (!state.InLobby)
            return null;
        else
            title = state.TitleId;
        listed ??= code.Length > 0 ? state.Games.FirstOrDefault(game => game.Code == code) : null;
        SiltaGame named = listed ?? state.Games.FirstOrDefault(game => game.TitleId == title);
        string label = Clean(state.LobbyLabel);
        return (named != null ? GameName(named) : "", label.Length > 0 ? label : listed != null ? Clean(listed.Label) : "", code);
    }

    void ShowPlayers(Screen now, SiltaState state)
    {
        bool named = now is Screen.Bridge or Screen.Settings;
        // Players still being connected stand at the far end, so the lit part of the deck has no holes.
        List<SiltaPeer> peers = named ? state.PeerList.OrderBy(peer => peer.Connected ? 0 : 1).ToList() : new();
        int count = Math.Max(Bridge.LeastPylons, peers.Count + 1);
        if (pylons.Count != count)
        {
            pylons = MakePylons(count);
            Pylons.ItemsSource = pylons;
            Scene.Pylons = count;
        }
        pylons[0].Lit = state.Loaded;
        pylons[0].Name = named ? "You" : "";
        pylons[0].How = peers.Count > 0 || state.InRoom ? "" : "waiting";
        double until = 0;
        for (int i = 1; i < count; i++)
        {
            SiltaPeer peer = i <= peers.Count ? peers[i - 1] : null;
            pylons[i].Lit = peer is { Connected: true };
            pylons[i].Waiting = peer is { Connected: false };
            pylons[i].Name = peer == null ? "" : PlayerName(peer, state.PeerList);
            // With many players there is only room for the names.
            pylons[i].How = peer == null || count > Bridge.LeastPylons ? "" : peer.How;
            if (pylons[i].Lit)
                until = pylons[i].X;
        }
        Deck.Until = until;
        RunSpark(until);
    }

    static List<PylonItem> MakePylons(int count)
    {
        double[] at = Bridge.Pylons(count);
        var made = new List<PylonItem>();
        double before = 0;
        for (int i = 0; i < count; i++)
        {
            double x = at[i], left = Math.Round(x + 17 * Bridge.Scale(x)), top = Math.Round(Bridge.Tower(x) - 4);
            // Close together, every other name stands above the ones beside it.
            bool crowded = count > Bridge.LeastPylons, raised = crowded && i >= 3 && i % 2 == 1;
            if (raised)
                top = Math.Min(top, before - 32);
            else
                before = top;
            int next = crowded && i >= 2 ? i + 2 : i + 1;
            made.Add(new PylonItem { X = x, CaptionLeft = left, CaptionTop = top, CaptionWidth = (next < count ? at[next] - 8 : 1210) - left });
        }
        return made;
    }

    static string PlayerName(SiltaPeer peer, List<SiltaPeer> all)
    {
        // A name is what that player sent, not proof: two with the same one are told apart by their ids.
        string id = peer.Id.Substring(0, 4);
        bool shared = peer.Name.Length > 0 && all.Count(other => other.Name == peer.Name) > 1;
        return peer.Name.Length == 0 ? "Player " + id : shared ? $"{peer.Name} ({id})" : peer.Name;
    }

    // A bright dash runs along the lit deck, there and back, while players are connected.
    void RunSpark(double until)
    {
        if (until == sparkUntil && (until == 0 || sparking != null))
            return;
        StopSpark();
        sparkUntil = until;
        if (until == 0 || TopLevel.GetTopLevel(this) == null)
            return;
        const double from = 150;
        var run = new Animation { Duration = TimeSpan.FromSeconds(7) };
        const int steps = 6;
        void Key(double cue, double x, double opacity) => run.Children.Add(new KeyFrame
        {
            Cue = new Cue(cue),
            Setters =
            {
                new Setter(TranslateTransform.XProperty, x - 17),
                new Setter(TranslateTransform.YProperty, Bridge.Deck(x) - 2.5),
                new Setter(OpacityProperty, opacity),
            },
        });
        for (int i = 0; i <= steps; i++)
            Key(.44 * i / steps, from + (until - from) * i / steps, i == 0 || i == steps ? 0 : 1);
        for (int i = 0; i <= steps; i++)
            Key(.5 + .44 * i / steps, until + (from - until) * i / steps, i == 0 || i == steps ? 0 : 1);
        Key(1, from, 0);
        Spark.RenderTransform = new TranslateTransform();
        sparking = new CancellationTokenSource();
        _ = run.RunLoopingAsync(Spark, sparking.Token);
    }

    void StopSpark()
    {
        sparking?.Cancel();
        sparking = null;
        sparkUntil = 0;
    }

    void ShowGames(SiltaState state)
    {
        var now = new List<GameItem>();
        // Games hosted now, the private rooms this console was last in, games hosted before.
        foreach (SiltaGame game in state.Games.Where(game => game.Hosting))
            Add(game);
        if (state.Room.Length > 0 && LobbyOf(state) == null)
            rooms.Add(state.Room);
        foreach (string room in rooms.Names)
        {
            string key = "room " + room;
            GameItem item = games.Find(had => had.Key == key) ?? new GameItem(key, 0) { Room = room, Name = room };
            item.Live = room == state.Room;
            item.Detail = item.Live ? "private room, you\u2019re in it" : "private room";
            now.Add(item);
        }
        foreach (SiltaGame game in state.Games.Where(game => !game.Hosting))
            Add(game);
        void Add(SiltaGame game)
        {
            // The item stays with its lobby, so that the row and its covers aren't made again when a time changes.
            GameItem item = games.Find(had => had.Key == game.Lobby) ?? NewItem(game);
            if (now.Contains(item))
                return;
            item.Game = game;
            item.Name = GameName(game);
            item.Label = game.Hosting ? Clean(game.Label) : "";
            item.Detail = GameDetail(game);
            item.Live = game.Hosting;
            now.Add(item);
        }
        if (!now.SequenceEqual(games))
        {
            object selected = Games.SelectedItem;
            double place = Games.SelectedIndex >= 0 ? Games.PlaceOf(Games.SelectedIndex) : 0;
            games.Clear();
            games.AddRange(now);
            Games.ShowItems(now.Cast<object>().ToList(), Math.Max(0, now.IndexOf(selected as GameItem)), place);
        }
        ShowAction();
        Games.IsVisible = games.Count > 0;
        NoGames.IsVisible = games.Count == 0 && state.HasGames;
        NoGamesTitle.Text = state.Browsing ? "Open water" : "Scanning the water";
        NoGamesText.Text = state.Browsing ? "No games hosted in the last three days. Host one, name your lobby, and it shows up here for everyone."
            : "Looking for games being hosted.";
    }

    // What A does with the selected one.
    void ShowAction() => ButtonLegend.SetAButtonText(Games,
        Games.SelectedItem is GameItem { Room: not null } room ? room.Live ? "Leave" : "Join" : "Start the game");

    GameItem NewItem(SiltaGame game)
    {
        var item = new GameItem(game.Lobby, game.TitleId);
        covers(game.TitleId, picture => item.Cover = picture);
        return item;
    }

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
        // One host's own lobby has its name and code above this.
        if (game.Hosting)
            return game.Code.Length > 0 ? players : game.Counted ? $"{players} in the lobby now" : $"hosted now, {players}";
        if (game.Counted && game.Players > 0)
            return $"{players} in the lobby";
        uint minutes = game.AgeSeconds / 60;
        return minutes < 1 ? "hosted a moment ago" : minutes < 60 ? $"hosted {minutes} min ago"
            : minutes < 48 * 60 ? $"hosted {minutes / 60} h ago" : $"hosted {minutes / (24 * 60)} days ago";
    }

    void ShowSettings(SiltaState state)
    {
        var rows = new List<object>();
        void Row(string title, string detail, string value, Func<Task> run) =>
            rows.Add(new SettingItem { Title = title, Detail = detail, Value = value, Run = run });
        static string OnOff(bool on) => on ? "on" : "off";
        Row("Automatic lobbies", state.HostWatch ? "Joins lobbies for you, asks before opening yours" : "Joins lobbies for you", OnOff(state.Automatic),
            () => { Take(silta.SetAutomatic(!state.Automatic)); return Task.CompletedTask; });
        if (state.HasNotifications)
            Row("Notifications", "Pop-ups for lobbies, rooms and players", OnOff(state.Notifications),
                () => { Take(silta.SetNotifications(!state.Notifications)); return Task.CompletedTask; });
        if (slot == Silta.SlotOn || slot == Silta.SlotOff)
            Row("Start with the console", "Otherwise it starts when you open this", OnOff(slot == Silta.SlotOn), () => ToggleSlot(slot == Silta.SlotOn));
        bool builtIn = state.RelayList.Count == 0 || state.RelayList[0] == BuiltInFirst;
        Row("Add a relay", "Your friends must share at least one", "+", AddRelay);
        if (!builtIn)
            Row("Use the built-in relays", "Now: " + string.Join(", ", state.RelayList.Select(Host)), "",
                () => { Take(silta.BuiltInRelays()); return Task.CompletedTask; });
        // Made again only when what it shows changed, so the selection stays put.
        string key = string.Join("\u0002", rows.Cast<SettingItem>().Select(row => row.Title + "\u0001" + row.Detail + "\u0001" + row.Value));
        if (key == settingsShown)
            return;
        settingsShown = key;
        Settings.ShowItems(rows, Math.Clamp(Settings.SelectedIndex, 0, rows.Count - 1), 0);
    }

    // ---- The gamepad ----

    void FocusDefault()
    {
        Control first = screen switch
        {
            Screen.Off => StartButton,
            Screen.Notice => GotItButton,
            Screen.Settings => Settings,
            Screen.Bridge => games.Count > 0 ? Games : NewButton,
            _ => null,
        };
        FocusHelper.Focus(first);
    }

    static bool FocusFirst(Panel row)
    {
        Control first = row.Children.FirstOrDefault(button => button.IsVisible);
        return first != null && first.Focus();
    }

    void OnButton(object sender, GamePadButtonEventArgs e)
    {
        switch (e.Button)
        {
            case GamePadButton.DPadLeft: e.Handled = Step(-1, 0); break;
            case GamePadButton.DPadRight: e.Handled = Step(1, 0); break;
            case GamePadButton.DPadUp: e.Handled = Step(0, -1); break;
            case GamePadButton.DPadDown: e.Handled = Step(0, 1); break;
            // On the bridge B is the host's: it leaves the page.
            case GamePadButton.B when screen == Screen.Settings && !busy:
                e.Handled = true;
                settingsOpen = false;
                message = "";
                Refresh();
                break;
            case GamePadButton.B when screen == Screen.Notice:
                e.Handled = true;
                if (!e.IsRepeat)
                    _ = Invoke(() => CloseNotice(false));
                break;
        }
    }

    // One step a push of the left stick; the grids have their own.
    bool stickHeld;

    void OnStick(object sender, GamePadThumbStickMovedEventArgs e)
    {
        if (e.Side != GamePadSide.Left)
            return;
        double x = e.XPosition, y = e.YPosition, far = Math.Max(Math.Abs(x), Math.Abs(y));
        if (far < .3)
            stickHeld = false;
        if (far < .55 || stickHeld)
            return;
        stickHeld = true;
        e.Handled = Math.Abs(x) >= Math.Abs(y) ? Step(Math.Sign(x), 0) : Step(0, -Math.Sign(y));
    }

    // From one button to the next, and up to the games. False where there is nothing that way.
    bool Step(int across, int down)
    {
        if (lastFocus is not ActionButton { IsFocused: true } from || from.Parent is not StackPanel row)
            return false;
        if (down < 0 && screen == Screen.Bridge && games.Count > 0)
            return Games.Focus();
        if (across == 0)
            return false;
        List<Control> buttons = row.Children.Where(button => button.IsVisible).ToList();
        int to = buttons.IndexOf(from) + across;
        return to >= 0 && to < buttons.Count && buttons[to].Focus();
    }

    // ---- What the buttons do ----

    Task CloseNotice(bool settings)
    {
        noticeClosed = silta.CloseNotice();
        Take(noticeClosed);
        settingsOpen = noticeClosed && settings;
        return Task.CompletedTask;
    }

    // The console shows 383 characters of a message box's text.
    const string SlotNotice = "The console's launcher will load Silta360 from where it is now at every start. Don't move or delete "
        + "this app without turning this off first. If something is wrong with a plugin loaded this early, the console may "
        + "not start; the launcher's settings as they are now are kept as launch.ini.before-silta360. Without this, Silta360 "
        + "starts when you open this app. Turn it on?";

    async Task ToggleSlot(bool on)
    {
        if (!on)
        {
            int? answer = await Guide.ShowMessageBoxAsync("Start with the console", SlotNotice, new[] { "Turn on", "Cancel" });
            if (answer != 0)
                return;
        }
        message = silta.SetSlot(!on) ?? "";
        ReadSlot();
    }

    Task ExplainUnreachable() => Guide.ShowMessageBoxAsync("No connection", "Silta360 connects consoles to each other directly, and "
        + "with this player that did not work. It is usually a router or a mobile network, on one side or both, "
        + "that gives every connection a different outside port. It is tried again every half minute while both "
        + "are in the room. Other players are not affected, but a game needs every player connected to the host.",
        new[] { "OK" });

    Task Choose(GameItem item)
    {
        if (item.Room == null)
            return StartGame(item.Game);
        Take(item.Live ? silta.Leave() : silta.Join(item.Room));
        return Task.CompletedTask;
    }

    const string SeesAddress = " Anyone who joins or watches the lobby can see your public IP address, and its players are sent your gamertag.";

    // Automatic lobbies are joined as the game looks for System Link games, so it only has to be started. One is joined
    // before that where that would not happen, or could end in another: it is one host's own, or automatic lobbies are
    // off, or the console is in another room.
    async Task StartGame(SiltaGame game)
    {
        string name = GameName(game);
        SiltaState state = silta.State();
        bool there = state.Room == game.Lobby, elsewhere = state.Room.Length > 0 && !there;
        bool join = !there && (elsewhere || !state.Automatic || (game.Hosting && game.Code.Length > 0));
        if (elsewhere && LobbyOf(state) == null)
        {
            int? answer = await Guide.ShowMessageBoxAsync(name, "You\u2019re in a private room. Stay in it and play with your friends there, or go to "
                + "the game\u2019s public lobby?" + SeesAddress, new[] { "Stay in my room", "Public lobby", "Cancel" });
            if (answer is not (0 or 1))
                return;
            join = answer == 1;
        }
        else if (join && !state.Automatic)
        {
            int? answer = await Guide.ShowMessageBoxAsync(name, "Automatic lobbies are off. Join this public lobby for as long as the game runs?"
                + SeesAddress, new[] { "Join and start", "Only start", "Cancel" });
            if (answer is not (0 or 1))
                return;
            join = answer == 0;
        }
        message = $"Starting {name}\u2026";
        Refresh();
        Func<string> start = await launcher.Find(game.TitleId);
        if (start == null)
        {
            int? answer = await Guide.ShowMessageBoxAsync(name, "The game wasn\u2019t found on this console. If you have it somewhere else, or on a disc, "
                + "start it from the Xbox dashboard. Then look for System Link games in it.", new[] { "Xbox dashboard", "Cancel" });
            if (answer != 0)
            {
                message = "";
                return;
            }
            start = launcher.Dashboard;
        }
        if (join)
        {
            if (!silta.Visit(game.Lobby))
            {
                message = NotTaken;
                return;
            }
            // The plugin takes the request in its own time; the title that asked shouldn't end during it.
            for (int waited = 0; waited < 3000 && silta.State().Room != game.Lobby; waited += 100)
                await Task.Delay(100);
        }
        // The message is on screen before the app stands still and ends.
        await Task.Delay(300);
        // The player may have left the page meanwhile.
        if (TopLevel.GetTopLevel(this) != null)
            message = start() ?? "";
    }

    async Task EnterRoom()
    {
        string name = await Guide.ShowKeyboardAsync("Silta360", "The room's name. Everyone who enters the same name plays together.",
            silta.State().Room, Silta.RoomNameMax);
        name = name?.Trim();
        if (!string.IsNullOrEmpty(name))
            Take(silta.Join(name));
    }

    Task NewRoom()
    {
        Take(silta.Join(Silta.NewRoomName()));
        return Task.CompletedTask;
    }

    // The first of the plugin's built-in relays: a list that starts with it is the built-in one.
    const string BuiltInFirst = "wss://nos.lol";

    static string Host(string url) => url.StartsWith("wss://") ? url.Substring(6) : url;

    async Task AddRelay()
    {
        string url = await Guide.ShowKeyboardAsync("Silta360", "A relay's address, like wss://relay.example. Everyone in a room must use at least one relay the others use too.",
            "wss://", Silta.RelayMax);
        url = url?.Trim();
        if (url == null || url.Length <= 6)
            return;
        if (!url.StartsWith("wss://"))
            message = "A relay's address starts with wss://.";
        else
            Take(silta.AddRelay(url));
    }
}
