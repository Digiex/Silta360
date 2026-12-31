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
    enum Screen { None, Off, Notice, Bridge, Settings, Guide }

    readonly SiltaSource silta;
    readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromSeconds(1) };
    bool stateRead;
    // The dashboard's covers, or x360db's.
    readonly Action<uint, Action<IImage>> covers;
    readonly Launcher launcher;
    readonly Rooms rooms;
    readonly List<GameItem> games = new();
    List<PylonItem> pylons = new();
    CancellationTokenSource sparking;
    double sparkUntil;

    Screen screen;
    bool settingsOpen, languagesOpen, noticeClosed, busy;
    // The guide's pictures, in the order of its steps: what the console shows, kept in English.
    static readonly string[] GuidePictures = { "game-host", "notice", "name", "game-find", "choose", "nobody" };
    static readonly string[] GuideTitles = { "Guide.Host.Title", "Guide.Notice.Title", "Guide.Name.Title", "Guide.Find.Title", "Guide.Choose.Title", "Guide.Nobody.Title" };
    static readonly string[] GuideTexts = { "Guide.Host.Text", "Guide.Notice.Text", "Guide.Name.Text", "Guide.Find.Text", "Guide.Choose.Text", "Guide.Nobody.Text" };
    readonly IImage[] guideLoaded = new IImage[GuidePictures.Length];
    bool guideOpen;
    int guideStep;
    long shownAt;
    string message = "", settingsShown = "";
    // A message stands where the page says what is going on, so it goes again after a while.
    const int MessageMs = 12000;
    string timedMessage = "";
    long messageAt;
    Control lastFocus;
    int slot = -1, browseTick;
    // Updating (docs/UPDATER.md): the release found, the version this run put in place, and whether the question
    // about restarting was asked.
    static readonly Version Packaged = typeof(SiltaView).Assembly.GetName().Version ?? new Version(0, 0);
    UpdateRelease offered;
    string installed = "", skipped = "";
    bool restartAsked;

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
        SetTexts();
        On(EnterButton, EnterRoom);
        On(NewButton, NewRoom);
        On(LeaveButton, () => { Take(silta.Leave()); return Task.CompletedTask; });
        On(UnreachableButton, ExplainUnreachable);
        On(SettingsButton, () => { settingsOpen = true; return Task.CompletedTask; });
        On(GuideButton, () => { guideOpen = true; guideStep = 0; return Task.CompletedTask; });
        On(GuideNextButton, () => GuideGo(1));
        On(GuidePreviousButton, () => GuideGo(-1));
        On(GuideCloseButton, () => { guideOpen = false; return Task.CompletedTask; });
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
        try
        {
            skipped = Updater.ReadSkipped(SkipFolder);
            restartAsked = this.launcher.RestartAnswered;
        }
        catch (Exception) { }
        timer.Tick += (_, _) => Refresh();
        AttachedToVisualTree += (_, _) => { ReadSlot(); Refresh(); timer.Start(); FocusDefault(); AwaitFirstState(); };
        DetachedFromVisualTree += (_, _) => { timer.Stop(); firstState?.Stop(); StopSpark(); };
    }

    // Raised once, when the page shows what the plugin says: a plugin loaded a moment ago answers with an empty
    // state until it has read its settings, and the page would show the bridge before the notice. A host that
    // covers the page while it starts uncovers it then.
    public event Action Shown;
    const int FirstStateMs = 3000;
    DispatcherTimer firstState;
    bool shownRaised;

    void AwaitFirstState()
    {
        if (shownRaised || firstState != null)
            return;
        long since = Environment.TickCount64;
        firstState = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(50) };
        firstState.Tick += (_, _) =>
        {
            Refresh();
            // A plugin older than its version in the state never says: the wait ends by the clock.
            if (!stateRead && Environment.TickCount64 - since < FirstStateMs)
                return;
            firstState.Stop();
            shownRaised = true;
            Shown?.Invoke();
        };
        firstState.Start();
    }

    // The texts that stay as they are, once and again when another language is picked. Refresh has the others.
    void SetTexts()
    {
        static void Name(ActionButton button, string text, string legend)
        {
            button.Content = Strings.Get(text);
            ButtonLegend.SetAButtonText(button, Strings.Get(legend));
        }
        Name(EnterButton, "Bridge.EnterRoom", "Bridge.EnterRoom.Legend");
        Name(NewButton, "Bridge.NewRoom", "Bridge.NewRoom.Legend");
        Name(LeaveButton, "Bridge.Leave", "Bridge.Leave");
        ButtonLegend.SetAButtonText(UnreachableButton, Strings.Get("Bridge.NotReached.Legend"));
        Name(SettingsButton, "Bridge.Settings", "Bridge.Settings.Legend");
        Name(GuideButton, "Guide.Open", "Guide.Open");
        Name(GuidePreviousButton, "Guide.Previous", "Guide.Previous");
        Name(GuideCloseButton, "Guide.Close", "Guide.Close");
        Name(NoticeSettingsButton, "Bridge.Settings", "Bridge.Settings.Legend");
        Name(GotItButton, "Notice.GotIt", "Notice.GotIt");
        Name(StartButton, "Off.Start", "Off.Start");
        ButtonLegend.SetAButtonText(Settings, Strings.Get("Settings.Change.Legend"));
        NoticeSeenTitle.Text = Strings.Get("Notice.SeenTitle");
        NoticeSeen.Text = Strings.Get("Notice.Seen");
    }

    // Loads the plugin if it isn't, and shows the result. For the host to call once at start.
    public void EnsureLoaded()
    {
        if (!silta.IsLoaded)
            message = silta.Load() ?? "";
        Refresh();
    }

    // For the previews.
    internal SiltaView WithSettingsOpen()
    {
        settingsOpen = true;
        return this;
    }

    internal SiltaView WithGuideOpen(int step)
    {
        guideOpen = true;
        guideStep = step;
        return this;
    }

    internal SiltaView WithLanguagesOpen()
    {
        languagesOpen = true;
        return WithSettingsOpen();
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
            message = Strings.Get("Message.NotTaken");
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
                message = Strings.Format("Message.Library", e.Message);
        }
        stateRead = !state.Loaded || state.Version.Length > 0;
        // Until the plugin hears that the notice was closed, automatic lobbies do nothing.
        Screen now = !state.Loaded ? Screen.Off : !state.NoticeSeen && !noticeClosed ? Screen.Notice : guideOpen ? Screen.Guide
            : settingsOpen ? Screen.Settings : Screen.Bridge;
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
            UnreachableButton.Content = Strings.Format("Bridge.NotReached", state.Unreachable);
        }
        if (now == Screen.Settings)
            ShowSettings(state);
        // Asked once, where the newer plugin file waits for the console's restart: after an update by the dashboard's
        // store, or by this app before it was started again.
        // Not under a host's splash: the question waits for the page to be seen.
        if (now == Screen.Bridge && shownRaised && !restartAsked && !busy && RestartOwed(state) && TopLevel.GetTopLevel(this) != null)
        {
            restartAsked = true;
            Dispatcher.UIThread.Post(() => _ = Invoke(AskRestart));
        }
        if (now == Screen.Notice)
        {
            NoticeListedTitle.Text = Strings.Get(state.HostWatch ? "Notice.ListedTitle" : "Notice.JoinsTitle");
            NoticeListed.Text = Strings.Get(state.HostWatch ? "Notice.Listed" : "Notice.Joins");
        }
        if (now == Screen.Off)
            OffText.Text = message.Length > 0 ? message : Strings.Get("Off.Text");
        if (now == Screen.Guide)
            ShowGuide();
        // The public directory: asked for again while the page is shown, so the plugin stops reading it after.
        if (state.Loaded && state.HasGames && browseTick++ % 30 == 0)
            silta.Browse();

        OffPanel.IsVisible = now == Screen.Off;
        NoticePanel.IsVisible = now == Screen.Notice;
        BridgePanel.IsVisible = now == Screen.Bridge;
        Settings.IsVisible = now == Screen.Settings;
        GuidePanel.IsVisible = now == Screen.Guide;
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
            title = Strings.Get("Off.Title");
            sub = Strings.Get("Off.Sub");
        }
        else if (now == Screen.Notice)
        {
            haze = Haze.Lobby;
            title = Strings.Get("Notice.Title");
            sub = Strings.Get("Notice.Lead");
        }
        else if (now == Screen.Settings)
        {
            haze = Haze.Settings;
            title = Strings.Get(languagesOpen ? "Settings.Language" : "Bridge.Settings");
            sub = Strings.Get("Settings.Sub")
                + (state.FramesOut + state.FramesIn > 0 ? "\n" + Strings.Format("Settings.Frames", state.FramesOut, state.FramesIn) : "");
        }
        else if (now == Screen.Guide)
        {
            haze = Haze.Settings;
            title = Strings.Get("Guide.Open");
            sub = Strings.Get("Guide.Sub");
        }
        else if (LobbyOf(state) is { } lobby)
        {
            haze = Haze.Lobby;
            title = lobby.Name.Length > 0 ? Strings.Format("Lobby.Title", lobby.Name) : Strings.Get("Lobby.TitleUnnamed");
            string which = lobby.Code.Length == 0 ? lobby.Label : lobby.Label.Length == 0 ? Strings.Format("Lobby.Code", lobby.Code)
                : Strings.Format("Lobby.NameAndCode", lobby.Label, lobby.Code);
            sub = Strings.Sentences(which.Length > 0 ? Strings.Format(state.LobbyOwn ? "Lobby.Own" : "Lobby.Other", which) : "", OnBridge(state))
                + "\n" + Strings.Get(state.LobbyOwn ? "Lobby.TellFriends" : "Lobby.StartGame");
        }
        else if (state.Room.Length > 0)
        {
            haze = Haze.Private;
            lead = Strings.Get("Room.Lead");
            title = state.Room;
            sub = "";
        }
        else
        {
            title = Strings.Get("Idle.Title");
            sub = Strings.Get(!state.Automatic ? "Idle.Off" : state.Hosting ? "Idle.Hosting" : "Idle.Waiting");
            string newer = Newer(state);
            if (now == Screen.Bridge && newer.Length > 0 && newer != skipped && !RestartOwed(state))
                sub = Strings.Sentences(sub, Strings.Format("Idle.Update", newer));
        }
        if (now is Screen.Bridge or Screen.Settings && !state.ClockFromNetwork && haze != Haze.Private && haze != Haze.Lobby)
            sub = Strings.Sentences(sub.Split('\n')[0], Strings.Get("Idle.Clock"));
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
        Relays.Text = relays ? Strings.Format("Relays.Up", state.RelaysUp, state.Relays) : Strings.Get("Relays.None");
    }

    static string OnBridge(SiltaState state)
    {
        int players = state.PeerList.Count(peer => peer.Connected) + 1;
        return players == 1 ? Strings.Get("Lobby.OnlyYou") : Strings.Count("Lobby.Players", players);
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
        pylons[0].Name = named ? Strings.Get("Player.You") : "";
        pylons[0].How = peers.Count > 0 || state.InRoom ? "" : Strings.Get("Player.Waiting");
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
        return peer.Name.Length == 0 ? Strings.Format("Player.Unnamed", id) : shared ? $"{peer.Name} ({id})" : peer.Name;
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
            item.Detail = Strings.Get(item.Live ? "List.PrivateRoomHere" : "List.PrivateRoom");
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
        NoGamesTitle.Text = Strings.Get(state.Browsing ? "List.EmptyTitle" : "List.LoadingTitle");
        NoGamesText.Text = Strings.Get(state.Browsing ? "List.Empty" : "List.Loading");
    }

    // What A does with the selected one.
    void ShowAction() => ButtonLegend.SetAButtonText(Games, Strings.Get(
        Games.SelectedItem is GameItem { Room: not null } room ? room.Live ? "Bridge.Leave" : "Bridge.Join.Legend" : "Bridge.StartGame.Legend"));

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
        return name.Length > 0 ? name : Strings.Format("Game.Unnamed", game.TitleId.ToString("X8"));
    }

    static string GameDetail(SiltaGame game)
    {
        // Counted in the lobby by this console, or the hosts' own word where it is not counted.
        // One host's own lobby has its name and code above this.
        if (game.Hosting)
            return Strings.Count(game.Code.Length > 0 ? "Game.Players" : game.Counted ? "Game.InLobbyNow" : "Game.HostedNow", game.Players);
        if (game.Counted && game.Players > 0)
            return Strings.Count("Game.InLobby", game.Players);
        uint minutes = game.AgeSeconds / 60;
        return minutes < 1 ? Strings.Get("Game.HostedMoment") : minutes < 60 ? Strings.Format("Game.HostedMinutes", minutes)
            : minutes < 48 * 60 ? Strings.Format("Game.HostedHours", minutes / 60) : Strings.Count("Game.HostedDays", minutes / (24 * 60));
    }

    void ShowSettings(SiltaState state)
    {
        ButtonLegend.SetBButtonText(Settings, Strings.Get(languagesOpen ? "Bridge.Settings" : "Settings.Back.Legend"));
        if (languagesOpen)
        {
            ShowLanguages();
            return;
        }
        var rows = new List<object>();
        void Row(string title, string detail, string value, Func<Task> run) =>
            rows.Add(new SettingItem { Title = title, Detail = detail, Value = value, Run = run });
        static string OnOff(bool on) => Strings.Get(on ? "Settings.On" : "Settings.Off");
        Row(Strings.Get("Settings.Automatic"), Strings.Get(state.HostWatch ? "Settings.Automatic.Asks" : "Settings.Automatic.Joins"), OnOff(state.Automatic),
            () => { Take(silta.SetAutomatic(!state.Automatic)); return Task.CompletedTask; });
        if (state.HasNotifications)
            Row(Strings.Get("Settings.Notifications"), Strings.Get("Settings.Notifications.Text"), OnOff(state.Notifications),
                () => { Take(silta.SetNotifications(!state.Notifications)); return Task.CompletedTask; });
        if (state.HasGuideMenu)
            Row(Strings.Get("Settings.GuideMenu"), Strings.Get("Settings.GuideMenu.Text"), OnOff(state.GuideMenu),
                () => { Take(silta.SetGuideMenu(!state.GuideMenu)); return Task.CompletedTask; });
        if (slot == Silta.SlotOn || slot == Silta.SlotOff)
            Row(Strings.Get("Settings.Slot"), Strings.Get("Settings.Slot.Text"), OnOff(slot == Silta.SlotOn), () => ToggleSlot(slot == Silta.SlotOn));
        if (state.HasLanguage)
            Row(Strings.Get("Settings.Language"), Languages.Picked.Length > 0 ? Languages.NameOf(Strings.Language) : Strings.Get("Settings.Language.Console"), "",
                () => { (languagesOpen, languageRow) = (true, Settings.SelectedIndex); return Task.CompletedTask; });
        {
            string newer = Newer(state);
            Row(Strings.Get("Settings.Update"), RestartOwed(state) ? Strings.Get("Settings.Update.Restart")
                : newer.Length > 0 ? Strings.Format("Settings.Update.Available", newer) : Strings.Format("Settings.Update.Current", Updater.Show(Packaged)), "",
                () => Update(state));
        }
        bool builtIn = state.RelayList.Count == 0 || state.RelayList[0] == BuiltInFirst;
        Row(Strings.Get("Settings.AddRelay"), Strings.Get("Settings.AddRelay.Text"), "+", AddRelay);
        if (!builtIn)
            Row(Strings.Get("Settings.BuiltIn"), Strings.Format("Settings.BuiltIn.Text", string.Join(", ", state.RelayList.Select(Host))), "",
                () => { Take(silta.BuiltInRelays()); return Task.CompletedTask; });
        ShowRows(rows, backTo >= 0 ? backTo : Settings.SelectedIndex);
        backTo = -1;
    }

    // The settings' tiles, with the languages in their place. The one in use is marked and selected.
    int languageRow, backTo = -1;
    // Read when the list opens: it looks for every language's file.
    List<(string Code, string Name)> languages;

    void ShowLanguages()
    {
        languages ??= Languages.List().Prepend(("", Strings.Get("Settings.Language.Console"))).ToList();
        int now = Math.Max(0, languages.FindIndex(one => one.Code == (Languages.Picked.Length > 0 ? Strings.Language : "")));
        ShowRows(languages.Select((one, i) => (object)new SettingItem
        {
            Title = one.Name, Value = i == now ? "\u2022" : "", Run = () => { PickLanguage(one.Code); return Task.CompletedTask; },
        }).ToList(), now);
    }

    void PickLanguage(string code)
    {
        if (!silta.SetLanguage(code))
        {
            Take(false);
            return;
        }
        Languages.Use(code);
        SetTexts();
        CloseLanguages();
    }

    void CloseLanguages()
    {
        languagesOpen = false;
        languages = null;
        backTo = languageRow;
    }

    void ShowRows(List<object> rows, int select)
    {
        // Made again only when what it shows changed, so the selection stays put.
        string key = string.Join("\u0002", rows.Cast<SettingItem>().Select(row => row.Title + "\u0001" + row.Detail + "\u0001" + row.Value));
        if (key == settingsShown)
            return;
        settingsShown = key;
        Settings.ShowItems(rows, Math.Clamp(select, 0, rows.Count - 1), 0);
    }

    // ---- The gamepad ----

    void FocusDefault()
    {
        Control first = screen switch
        {
            Screen.Off => StartButton,
            Screen.Notice => GotItButton,
            Screen.Settings => Settings,
            Screen.Guide => GuideNextButton,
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
                if (languagesOpen)
                    CloseLanguages();
                else
                    settingsOpen = false;
                message = "";
                Refresh();
                break;
            case GamePadButton.B when screen == Screen.Guide && !busy:
                e.Handled = true;
                guideOpen = false;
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

    async Task ToggleSlot(bool on)
    {
        if (!on)
        {
            int? answer = await Ask(Strings.Get("Settings.Slot"), "Box.Slot", "Button.TurnOn", "Button.Cancel");
            if (answer != 0)
                return;
        }
        message = silta.SetSlot(!on) ?? "";
        ReadSlot();
    }

    Task ExplainUnreachable() => Ask(Strings.Get("Box.UnreachableTitle"), "Box.Unreachable", "Button.OK");

    // ---- Updating ----

    string SkipFolder => launcher.UpdateFolder ?? AppContext.BaseDirectory;

    // The newer version there is to have, "" for none: the release looked up here, or what the plugin's own check
    // at its start found.
    string Newer(SiltaState state)
    {
        if (offered != null)
            return Updater.Show(offered.Version);
        Version found = Updater.ParseVersion(state.UpdateVersion);
        return found != null && found > Packaged ? Updater.Show(found) : "";
    }

    // The plugin file in place is newer than the one loaded, which stays until the console restarts.
    bool RestartOwed(SiltaState state) => installed.Length > 0
        || (state.Loaded && Updater.ParseVersion(state.Version) is { } loaded && loaded < Packaged);

    static string Problem(UpdateException e) => e.Problem switch
    {
        UpdateProblem.Network => Strings.Get("Message.Update.Network"),
        UpdateProblem.Release => Strings.Get("Message.Update.Release"),
        UpdateProblem.Download => Strings.Get("Message.Update.Download"),
        UpdateProblem.Package => Strings.Get("Message.Update.Package"),
        UpdateProblem.Space => Strings.Get("Message.Update.Space"),
        UpdateProblem.Files => Strings.Get("Message.Update.Files"),
        _ => "",
    };

    async Task Update(SiltaState state)
    {
        if (RestartOwed(state))
        {
            await AskRestart();
            return;
        }
        // Where the dashboard's store updates the package, that is where a newer version is looked for and got.
        if (launcher.UpdateFolder == null)
        {
            message = launcher.OpenUpdate() ?? "";
            return;
        }
        message = Strings.Get("Message.Update.Checking");
        Refresh();
        try { offered = await Task.Run(() => launcher.CheckUpdate(Packaged)); }
        catch (UpdateException e)
        {
            message = Problem(e);
            return;
        }
        if (offered == null)
        {
            message = Strings.Format("Message.Update.Newest", Updater.Show(Packaged));
            return;
        }
        UpdateRelease release = offered;
        string version = Updater.Show(release.Version);
        string lead = Strings.Format("Box.Update", version, Math.Max(1, (release.ZipSize + (1 << 19)) >> 20));
        const int BoxMost = 383;
        string notes = Updater.PlainNotes(release.Notes, BoxMost - lead.Length - 2);
        message = "";
        int? answer = await Guide.ShowMessageBoxAsync(Strings.ForConsole("Silta360 " + version), Strings.ForConsole(notes.Length > 0 ? lead + "\n\n" + notes : lead),
            new[] { "Button.Update", "Button.Later", "Button.Skip" }.Select(button => Strings.ForConsole(Strings.Get(button))).ToArray());
        if (answer == 2)
            Updater.WriteSkipped(SkipFolder, skipped = version);
        if (answer != 0)
            return;
        int shown = -1;
        void Progress(double done)
        {
            int percent = (int)(done * 100);
            if (percent == shown)
                return;
            shown = percent;
            Dispatcher.UIThread.Post(() =>
            {
                message = Strings.Format(done < 0.5 ? "Message.Update.Downloading" : "Message.Update.Installing", version, Math.Min(100, done < 0.5 ? percent * 2 : (percent - 50) * 2));
                Refresh();
            });
        }
        try { await Task.Run(() => launcher.InstallUpdate(release, Progress)); }
        catch (UpdateException e)
        {
            // Posted, so that it comes after the last of the progress.
            string problem = Problem(e);
            await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
            message = problem;
            return;
        }
        await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
        installed = version;
        offered = null;
        message = "";
        Refresh();
        await AskRestart();
    }

    // "Restart now" or "Later": the files are in place either way.
    async Task AskRestart()
    {
        restartAsked = true;
        string version = installed.Length > 0 ? installed : Updater.Show(Packaged);
        int? answer = await Guide.ShowMessageBoxAsync("Silta360", Strings.ForConsole(Strings.Format("Box.Restart", version)),
            new[] { "Button.RestartNow", "Button.Later" }.Select(button => Strings.ForConsole(Strings.Get(button))).ToArray());
        // What was written last is on the drive before the console goes.
        if (answer == 0)
            await Task.Delay(3000);
        launcher.AfterUpdate(answer == 0, installed.Length > 0);
    }

    // A message box of the console, which shows up to 383 characters of text (tools/strings.py checks it).
    static Task<int?> Ask(string title, string text, params string[] buttons) => Guide.ShowMessageBoxAsync(Strings.ForConsole(title),
        Strings.ForConsole(Strings.Get(text)), buttons.Select(button => Strings.ForConsole(Strings.Get(button))).ToArray());

    Task Choose(GameItem item)
    {
        if (item.Room == null)
            return StartGame(item.Game);
        Take(item.Live ? silta.Leave() : silta.Join(item.Room));
        return Task.CompletedTask;
    }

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
            int? answer = await Ask(name, "Box.InRoom", "Button.StayInRoom", "Button.PublicLobby", "Button.Cancel");
            if (answer is not (0 or 1))
                return;
            join = answer == 1;
        }
        else if (join && !state.Automatic)
        {
            int? answer = await Ask(name, "Box.AutomaticOff", "Button.JoinAndStart", "Button.OnlyStart", "Button.Cancel");
            if (answer is not (0 or 1))
                return;
            join = answer == 0;
        }
        message = Strings.Format("Message.Starting", name);
        Refresh();
        Func<string> start = await launcher.Find(game.TitleId);
        if (start == null)
        {
            int? answer = await Ask(name, "Box.NotFound", "Button.XboxDashboard", "Button.Cancel");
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
                message = Strings.Get("Message.NotTaken");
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
        string name = await Guide.ShowKeyboardAsync("Silta360", Strings.ForConsole(Strings.Get("Box.RoomName")),
            silta.State().Room, Silta.RoomNameMax);
        name = name?.Trim();
        if (!string.IsNullOrEmpty(name))
            Take(silta.Join(name));
    }

    // ---- The guide ----

    Task GuideGo(int steps)
    {
        guideStep += steps;
        // After the last step the guide is done.
        if (guideStep >= GuidePictures.Length)
            guideOpen = false;
        guideStep = Math.Clamp(guideStep, 0, GuidePictures.Length - 1);
        return Task.CompletedTask;
    }

    void ShowGuide()
    {
        int step = guideStep, last = GuidePictures.Length - 1;
        // The pictures are in the assembly, so that the page has them in a dashboard too.
        if (guideLoaded[step] == null)
        {
            try
            {
                using var file = typeof(SiltaView).Assembly.GetManifestResourceStream("Silta360.Guide." + GuidePictures[step] + ".png");
                if (file != null)
                    guideLoaded[step] = new Avalonia.Media.Imaging.Bitmap(file);
            }
            catch (Exception) { } // The step is shown with its words alone.
        }
        GuideImage.Source = guideLoaded[step];
        GuideCount.Text = Strings.Format("Guide.Count", step + 1, last + 1);
        GuideTitle.Text = Strings.Get(GuideTitles[step]);
        GuideText.Text = Strings.Get(GuideTexts[step]);
        string next = Strings.Get(step == last ? "Guide.Done" : "Guide.Next");
        GuideNextButton.Content = next;
        ButtonLegend.SetAButtonText(GuideNextButton, next);
        GuidePreviousButton.IsVisible = step > 0;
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
        string url = await Guide.ShowKeyboardAsync("Silta360", Strings.ForConsole(Strings.Get("Box.RelayAddress")),
            "wss://", Silta.RelayMax);
        url = url?.Trim();
        if (url == null || url.Length <= 6)
            return;
        if (!url.StartsWith("wss://"))
            message = Strings.Get("Message.RelayAddress");
        else
            Take(silta.AddRelay(url));
    }
}
