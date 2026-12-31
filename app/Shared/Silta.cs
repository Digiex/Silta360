// The plugin as an app sees it: loading it, its state, and requests to it, through siltaload.dll.
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

namespace Silta360;

// What the plugin last said about itself (src/control.h).
public sealed class SiltaState
{
    public bool Loaded;
    public bool InRoom;
    public int RelaysUp;
    public int Relays;
    public int Peers;
    public uint FramesOut;
    public uint FramesIn;
    public uint FramesDropped;
    public bool ClockFromNetwork;
    public bool Automatic;
    // Whether the player closed the notice of what automatic lobbies share; until then they do nothing. True for
    // a plugin too old to have the notice.
    public bool NoticeSeen = true;
    // Players in the room a direct connection could not be made with.
    public int Unreachable;
    public bool InLobby;
    public uint TitleId;
    public string Room = "";
    public bool HostWatch;
    public bool Hosting;
    public int LobbyNumber;
    public int PeerCount;
    public List<SiltaPeer> PeerList = new();
    public List<string> RelayList = new();
    public bool Notifications = true;
    public bool HasNotifications; // false with a plugin older than the setting
    public bool HasLanguage; // the same
    // The plugin's own menu, opened with the Guide button pressed twice.
    public bool GuideMenu = true;
    public bool HasGuideMenu; // false with a plugin older than the menu
    public bool HasGames; // false with a plugin older than the directory
    public bool Browsing;
    public List<SiltaGame> Games = new();
    // The host's own lobby the plugin is in: its code, the name its host typed, whether the game here opened it.
    public string LobbyCode = "", LobbyLabel = "";
    public bool LobbyOwn;
    // The loaded plugin's version, and the newer release's when its check at start found one; "" from a plugin
    // older than these.
    public string Version = "", UpdateVersion = "";
}

// A title from the public directory of hosted games. The name is text a stranger published.
public sealed class SiltaGame
{
    public uint TitleId;
    public int Players;
    public bool Hosting;
    public uint AgeSeconds;
    public int LobbyNumber = 1;
    public bool Counted; // Players was counted in the lobby by this console, not taken from the hosts
    public string Name = "";
    // One host's own lobby: the code its host tells friends, and the name the host typed (a stranger's text).
    // Both empty for a row of the game's shared lobbies.
    public string Code = "", Label = "";

    // The name of the lobby as a room: joining it is joining a room of that name.
    public string Lobby => $"Silta360 lobby {TitleId:X8}" + (Code.Length > 0 ? " " + Code : LobbyNumber > 1 ? " " + LobbyNumber : "");
}

// Another member of the room.
public sealed class SiltaPeer
{
    public string Id = "";
    public bool Connected;
    public string Path = "";
    // The gamertag it sent, "" for none. A stranger's text and no proof of who it is: shown, nothing else.
    public string Name = "";

    // The path in words a player can use. Only two addresses of the consoles' own networks are known to be on one
    // network; any other pair is a direct connection that can be across the internet or not.
    public string How => !Connected ? Strings.Get("Player.Connecting")
        : Path == "host to host" ? Strings.Get("Player.SameNetwork")
        : Strings.Get("Player.Direct");
}

public static class Silta
{
    public const string PluginFile = "silta360.xex";
    public const int RoomNameMax = 79;
    const int PeerSlots = 8, PeerBytes = 32, RelaySlots = 4, RelayBytes = 64;
    const int PeersEnd = 13 * 4 + 80 + 4 * 4 + PeerSlots * PeerBytes + RelaySlots * RelayBytes;
    const int NotifyEnd = PeersEnd + 4;
    const int GameSlots = 8, GameBytes = 60, GameNameBytes = 40;
    const int GamesEnd = NotifyEnd + 8 + GameSlots * GameBytes;
    const int CountedEnd = GamesEnd + GameSlots * 4;
    const int CodeBytes = 8, LabelBytes = 32;
    // Where each plugin generation's fields end: one that has lobby codes fills at least LobbyEnd, one that has the
    // players' names at least NamesEnd, and so on.
    const int LobbyEnd = CountedEnd + GameSlots * (CodeBytes + LabelBytes) + CodeBytes + LabelBytes + 4;
    const int PeerNameBytes = 16;
    const int NamesEnd = LobbyEnd + PeerSlots * PeerNameBytes;
    const int NoticeEnd = NamesEnd + 4;
    const int UnreachableEnd = NoticeEnd + 4;
    // Then this build's version, the newer release's and the language picked.
    const int LanguageEnd = UnreachableEnd + 16 + 16 + 12;
    const int StateBytes = LanguageEnd + 8;
    const int LoadedAlready = 1;

    // SILTA_NATIVE names the DLL where the host looks for it: beside the app, or in a dashboard plugin's folder.
#if SILTA_IN_PLUGIN
    const string Native = "/game:/Plugins/silta360/siltaload.dll";
#else
    const string Native = "siltaload.dll";
#endif

    [DllImport(Native, EntryPoint = "#2", CharSet = CharSet.Ansi)]
    static extern int silta_is_loaded(string name);
    [DllImport(Native, EntryPoint = "#3", CharSet = CharSet.Ansi)]
    static extern int silta_request(string command);
    [DllImport(Native, EntryPoint = "#4")]
    static extern int silta_state(byte[] state, uint bytes);
    [DllImport(Native, EntryPoint = "#5", CharSet = CharSet.Ansi)]
    static extern int silta_load_near(string relative);
    [DllImport(Native, EntryPoint = "#6", CharSet = CharSet.Ansi)]
    static extern int silta_slot_state(string relative);
    [DllImport(Native, EntryPoint = "#7", CharSet = CharSet.Ansi)]
    static extern int silta_slot_set(string relative, int on);

    // Starting with the console, on consoles whose launcher has plugin slots (src/slot.h).
    public const int SlotNoFile = 0, SlotOff = 1, SlotOn = 2;
    public static int SlotState(string relative = PluginFile) => silta_slot_state(relative);

    [DllImport(Native, EntryPoint = "#8", CharSet = CharSet.Ansi)]
    static extern int silta_move(string from, string to, int replace);

    // Renames a file within the app's folder, both paths from that folder; a file in use too, which the runtime's
    // own rename refuses. Throws IOException with the console's status.
    public static void MoveInAppFolder(string from, string to, bool replace)
    {
        int status = silta_move(from.Replace('/', '\\'), to.Replace('/', '\\'), replace ? 1 : 0);
        if (status != 0)
            throw new System.IO.IOException($"{from} to {to}: status {status:X8}");
    }

    // The kernel's own restart, by ordinal: 1 restarts the console.
    [DllImport("xboxkrnl.exe", EntryPoint = "#40")]
    static extern void HalReturnToFirmware(uint routine);

    // Restarts the console, which loads a newer plugin file. Does not return.
    public static void RestartConsole() => HalReturnToFirmware(1);
    // Null when done, else why not.
    public static string SetSlot(bool on, string relative = PluginFile)
    {
        int status = silta_slot_set(relative, on ? 1 : 0);
        return status switch
        {
            SlotOn or SlotOff => null,
            SlotNoFile => Strings.Get("Slot.NoFile"),
            -20 => Strings.Get("Slot.Taken"),
            -22 => Strings.Get("Slot.WrongDrive"),
            -23 => Strings.Get("Slot.TooLarge"),
            _ => Strings.Get("Slot.NotWritten"),
        };
    }

    public static bool IsLoaded => silta_is_loaded(PluginFile) != 0;

    // Loads the plugin that ships with the app, from relative to the app's folder. It stays loaded until the
    // console restarts. Null when it is loaded (now or before), else why not.
    public static string Load(string relative = PluginFile)
    {
        int status = silta_load_near(relative);
        if (status == 0 || status == LoadedAlready)
            return null;
        return status switch
        {
            -1 => Strings.Get("Load.Busy"),
            -2 => Strings.Get("Load.NoLoader"),
            -3 => Strings.Get("Load.NoThread"),
            -4 => Strings.Get("Load.Late"),
            -5 => Strings.Get("Load.PathTooLong"),
            _ => Strings.Format("Load.Refused", status.ToString("X8")),
        };
    }

    public static SiltaState State()
    {
        var state = new SiltaState();
        var raw = new byte[StateBytes];
        if (silta_state(raw, (uint)raw.Length) != 0)
            return state;
        state.Loaded = true;
        state.InRoom = Word(raw, 1) != 0;
        state.RelaysUp = (int)Word(raw, 2);
        state.Relays = (int)Word(raw, 3);
        state.Peers = (int)Word(raw, 4);
        state.FramesOut = Word(raw, 5);
        state.FramesIn = Word(raw, 6);
        state.FramesDropped = Word(raw, 7);
        state.ClockFromNetwork = Word(raw, 8) != 0;
        state.Automatic = Word(raw, 10) != 0;
        if (Word(raw, 0) >= NoticeEnd)
            state.NoticeSeen = Word(raw, NamesEnd / 4) != 0;
        state.HasLanguage = Word(raw, 0) >= LanguageEnd;
        if (state.HasLanguage)
        {
            state.Version = Text(raw, UnreachableEnd, 16);
            state.UpdateVersion = Text(raw, UnreachableEnd + 16, 16);
        }
        if (Word(raw, 0) >= StateBytes)
        {
            state.GuideMenu = Word(raw, LanguageEnd / 4) != 0;
            state.HasGuideMenu = Word(raw, LanguageEnd / 4 + 1) != 0;
        }
        if (Word(raw, 0) >= UnreachableEnd)
            state.Unreachable = (int)Math.Min(Word(raw, NoticeEnd / 4), 16u);
        state.InLobby = Word(raw, 11) != 0;
        state.TitleId = Word(raw, 12);
        const int RoomAt = 13 * 4, RoomBytes = 80;
        int length = Array.IndexOf<byte>(raw, 0, RoomAt, RoomBytes);
        state.Room = Encoding.UTF8.GetString(raw, RoomAt, (length < 0 ? RoomAt + RoomBytes : length) - RoomAt);
        // Fields a plugin older than this page does not have read as zero.
        if (Word(raw, 0) >= RoomAt + RoomBytes + 8)
        {
            state.HostWatch = Word(raw, (RoomAt + RoomBytes) / 4) != 0;
            state.Hosting = Word(raw, (RoomAt + RoomBytes) / 4 + 1) != 0;
        }
        if (Word(raw, 0) >= GamesEnd)
        {
            state.HasGames = true;
            state.Browsing = Word(raw, NotifyEnd / 4) != 0;
            int count = (int)Math.Min(Word(raw, NotifyEnd / 4 + 1), (uint)GameSlots);
            for (int i = 0, at = NotifyEnd + 8; i < count; i++, at += GameBytes)
                state.Games.Add(new SiltaGame
                {
                    TitleId = Word(raw, at / 4),
                    Players = (int)Word(raw, at / 4 + 1),
                    Hosting = Word(raw, at / 4 + 2) != 0,
                    AgeSeconds = Word(raw, at / 4 + 3),
                    LobbyNumber = (int)Math.Clamp(Word(raw, at / 4 + 4), 1u, 8u),
                    Name = Text(raw, at + 20, GameNameBytes),
                    Counted = Word(raw, 0) >= CountedEnd && Word(raw, GamesEnd / 4 + i) != 0,
                    Code = Word(raw, 0) >= LobbyEnd ? Text(raw, CountedEnd + i * CodeBytes, CodeBytes) : "",
                    Label = Word(raw, 0) >= LobbyEnd ? Text(raw, CountedEnd + GameSlots * CodeBytes + i * LabelBytes, LabelBytes) : "",
                });
            if (Word(raw, 0) >= LobbyEnd)
            {
                int own = CountedEnd + GameSlots * (CodeBytes + LabelBytes);
                state.LobbyCode = Text(raw, own, CodeBytes);
                state.LobbyLabel = Text(raw, own + CodeBytes, LabelBytes);
                state.LobbyOwn = Word(raw, (own + CodeBytes + LabelBytes) / 4) != 0;
            }
        }
        if (Word(raw, 0) >= NotifyEnd)
        {
            state.HasNotifications = true;
            state.Notifications = Word(raw, PeersEnd / 4) != 0;
        }
        if (Word(raw, 0) >= PeersEnd)
        {
            int at = RoomAt + RoomBytes + 8;
            state.LobbyNumber = (int)Word(raw, at / 4);
            state.PeerCount = (int)Word(raw, at / 4 + 1);
            at += 8;
            for (int i = 0; i < PeerSlots && i < state.PeerCount; i++, at += PeerBytes)
                state.PeerList.Add(new SiltaPeer
                {
                    Id = $"{Word(raw, at / 4):X8}{Word(raw, at / 4 + 1):X8}",
                    Connected = Word(raw, at / 4 + 2) != 0,
                    Path = Text(raw, at + 12, PeerBytes - 12),
                    Name = Word(raw, 0) >= NamesEnd ? Printable(Text(raw, LobbyEnd + i * PeerNameBytes, PeerNameBytes)) : "",
                });
            at = RoomAt + RoomBytes + 16 + PeerSlots * PeerBytes;
            for (int i = 0; i < RelaySlots; i++, at += RelayBytes)
            {
                string relay = Text(raw, at, RelayBytes);
                if (relay.Length > 0)
                    state.RelayList.Add(relay);
            }
        }
        return state;
    }

    static string Text(byte[] raw, int at, int bytes)
    {
        int end = Array.IndexOf<byte>(raw, 0, at, bytes);
        return Encoding.UTF8.GetString(raw, at, (end < 0 ? at + bytes : end) - at);
    }

    // A stranger's text for showing: printable ASCII only.
    static string Printable(string text)
    {
        var kept = new StringBuilder();
        foreach (char c in text)
            if (c >= 0x20 && c < 0x7F)
                kept.Append(c);
        return kept.ToString();
    }

    // The console's byte order, whatever the runtime's.
    static uint Word(byte[] raw, int index) =>
        (uint)(raw[index * 4] << 24 | raw[index * 4 + 1] << 16 | raw[index * 4 + 2] << 8 | raw[index * 4 + 3]);

    // False when the plugin isn't loaded or hasn't taken the request before this one yet.
    public static bool Join(string room) => Request("j " + room);
    public static bool Leave() => Request("l");
    public static bool SetAutomatic(bool on) => Request(on ? "a 1" : "a 0");
    public static bool CloseNotice() => Request("i 1");
    // Relays to use in place of the built-in ones: up to four, each "wss://host".
    public const int RelayMax = 63;
    public static bool AddRelay(string url) => Request("r " + url);
    public static bool SetNotifications(bool on) => Request(on ? "n 1" : "n 0");
    public static bool SetGuideMenu(bool on) => Request(on ? "m 1" : "m 0");
    // The language of the plugin's texts, kept for the page's too; "" goes back to the console's.
    public static bool SetLanguage(string code) => Request(code.Length > 0 ? "g " + code : "g");
    // Has the plugin read the public directory of hosted games for the next minute and a half.
    public static bool Browse() => Request("b");
    // Joins a room for one game: not kept over a restart, and a game's lobby is left when that game ends.
    public static bool Visit(string room) => Request("v " + room);
    public static bool BuiltInRelays() => Request("r");

    static bool Request(string command)
    {
        for (int tries = 0; tries < 10; tries++)
        {
            int status = silta_request(command);
            if (status == 0)
                return true;
            if (status != -11) // busy: the plugin takes requests about five times a second
                return false;
            System.Threading.Thread.Sleep(100);
        }
        return false;
    }

    // A room name others are unlikely to guess, short enough to read out.
    public static string NewRoomName()
    {
        const string letters = "abcdefghjkmnpqrstuvwxyz23456789";
        var bytes = new byte[12];
        System.Security.Cryptography.RandomNumberGenerator.Fill(bytes);
        var name = new StringBuilder("silta-");
        for (int i = 0; i < bytes.Length; i++)
        {
            if (i > 0 && i % 4 == 0)
                name.Append('-');
            name.Append(letters[bytes[i] % letters.Length]);
        }
        return name.ToString();
    }
}
