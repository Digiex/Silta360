// The page in each of its states, for adk360-preview, which has no console plugin to ask:
//     adk360-preview app/Silta360.App --view Previews.Lobby
// The players, rooms and relays are made up. SILTA_LANG=fi in the environment shows them in that language.
using System;
using System.Collections.Generic;
using System.Linq;
using Avalonia.Controls;

namespace Silta360;

public static class Previews
{
    public sealed class Sample : SiltaSource
    {
        public readonly SiltaState Now;
        public int Slot = Silta.SlotOff;

        public Sample(SiltaState now) : base("") => Now = now;

        public override bool IsLoaded => Now.Loaded;
        public override SiltaState State() => Now;
        public override string Load() { Now.Loaded = true; return null; }
        public override int SlotState() => Slot;
        public override string SetSlot(bool on) { Slot = on ? Silta.SlotOn : Silta.SlotOff; return null; }
        public override bool Join(string room) { Now.Room = room; return Now.InRoom = true; }
        public override bool Visit(string lobby) => Join(lobby);
        public override bool Leave() { Now.Room = ""; Now.InRoom = false; Now.PeerList.Clear(); return true; }
        public override bool SetAutomatic(bool on) { Now.Automatic = on; return true; }
        public override bool SetNotifications(bool on) { Now.Notifications = on; return true; }
        public override bool SetGuideMenu(bool on) { Now.GuideMenu = on; return true; }
        public override bool SetLanguage(string code) => true;
        public override bool AddRelay(string url) { Now.RelayList.Add(url); return true; }
        public override bool BuiltInRelays() { Now.RelayList.Clear(); return true; }
        public override bool Browse() => Now.Browsing = true;
        public override bool CloseNotice() => Now.NoticeSeen = true;
    }

    static SiltaPeer Peer(string id, string name, string path) => new() { Id = id + "00000000", Name = name, Connected = path != null, Path = path ?? "" };

    static SiltaState State(params SiltaPeer[] peers) => new()
    {
        Loaded = true, Automatic = true, HostWatch = true, HasNotifications = true, HasGuideMenu = true, HasLanguage = true, HasGames = true, Browsing = true, ClockFromNetwork = true,
        Relays = 3, RelaysUp = 3, InRoom = peers.Length > 0, PeerList = peers.ToList(), Peers = peers.Length,
    };

    static SiltaPeer[] Four => new[] { Peer("7F3A", "Moss Kestrel", "host to host"), Peer("C21E", "TinyAnvil42", "direct"), Peer("09BD", "", "direct"), Peer("E4D8", "", null) };

    static List<SiltaGame> Games => new()
    {
        new() { TitleId = 0x4D5307E6, Name = "Halo 3", Hosting = true, Players = 5, Code = "QKTRB", Label = "TinyAnvil42's lobby" },
        new() { TitleId = 0x4D53082D, Name = "Gears of War 2", Hosting = true, Players = 2 },
        new() { TitleId = 0x4F2E07E6, Name = "Tin Harbour", Hosting = true, Players = 1, Code = "HJMPV", Label = "Open water" },
        new() { TitleId = 0x4D5307E6, Name = "Halo 3", Hosting = true, Players = 2, Code = "WNDFH", Label = "Sunday crew" },
        new() { TitleId = 0x45410830, Name = "Left 4 Dead", AgeSeconds = 720 },
        new() { TitleId = 0x415607E6, Name = "Call of Duty 4: Modern Warfare", AgeSeconds = 10800 },
        new() { TitleId = 0x4D53085B, AgeSeconds = 172800 },
    };

    public static SiltaState LobbyState()
    {
        SiltaState state = State(Four);
        state.Games = Games;
        state.Room = state.Games[0].Lobby;
        return state;
    }

    public static void UseLanguage()
    {
        if (Environment.GetEnvironmentVariable("SILTA_LANG") is { Length: > 0 } language)
        {
            Languages.Start(AppContext.BaseDirectory);
            Languages.Use(language);
        }
    }

    static SiltaView View(SiltaState state, params string[] rooms)
    {
        var kept = new Rooms();
        foreach (string room in rooms)
            kept.Add(room);
        return new SiltaView(new Sample(state), rooms: kept);
    }

    public static Control Lobby() => View(LobbyState());

    static SiltaState PrivateState()
    {
        SiltaState state = State(Peer("C21E", "TinyAnvil42", "direct"));
        state.Games = Games.GetRange(2, 5);
        state.Room = "silta-k7mp-3xwd-9fhe";
        return state;
    }

    public static Control Private() => View(PrivateState(), "friday night");

    // The row of buttons at its fullest.
    public static Control PrivateUnreached()
    {
        SiltaState state = PrivateState();
        state.Unreachable = 2;
        return View(state, "friday night");
    }

    public static Control Empty()
    {
        SiltaState state = State();
        state.RelaysUp = 2;
        state.ClockFromNetwork = false;
        return View(state);
    }

    public static Control Notice()
    {
        SiltaState state = State();
        state.NoticeSeen = false;
        return View(state);
    }

    public static Control NoticeUnwatched()
    {
        SiltaState state = State();
        state.NoticeSeen = state.HostWatch = false;
        return View(state);
    }

    public static Control Off() => View(new SiltaState());

    public static Control Guide() => View(LobbyState()).WithGuideOpen(0);
    public static Control GuideName() => View(LobbyState()).WithGuideOpen(2);
    public static Control GuideLast() => View(PrivateState()).WithGuideOpen(5);

    public static Control Settings()
    {
        SiltaState state = LobbyState();
        state.RelayList.Add("wss://relay.example");
        state.FramesOut = 1234567;
        state.FramesIn = 7654321;
        return View(state).WithSettingsOpen();
    }

    public static Control LanguageList() => View(LobbyState()).WithLanguagesOpen();

    // As full as it gets: every player, the longest names, and one that can't be reached.
    public static Control Crowded()
    {
        SiltaState state = State(new[] { "7F3A", "C21E", "09BD", "E4D8", "1B77", "A0C4", "55E2" }
            .Select((id, i) => Peer(id, i % 3 == 2 ? "" : "WWWWWWWWWWWWWWW", i < 6 ? "direct" : null)).Append(Peer("90AB", "Moss Kestrel", null)).ToArray());
        state.Room = new string('W', Silta.RoomNameMax);
        state.Unreachable = 3;
        state.RelaysUp = state.Relays = 4;
        state.Games = Enumerable.Range(0, 8).Select(i => new SiltaGame
        {
            TitleId = 0xFFFF0000 + (uint)i, Name = "WWWWWWWWWWWWW WWWWWWWWWWWW WWWWWWWWWWWW", Players = 16, Hosting = i < 6, Counted = true,
            Code = i % 2 == 0 ? "WWWWW" : "", Label = i % 2 == 0 ? "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW" : "",
        }).ToList();
        return View(state);
    }

    // A plugin from before the list of games, the notifications and the players' names.
    public static Control OldPlugin()
    {
        SiltaState state = State();
        state.HasGames = state.HasNotifications = state.HasGuideMenu = state.HasLanguage = state.Browsing = false;
        state.Relays = state.RelaysUp = 0;
        return View(state);
    }
}
