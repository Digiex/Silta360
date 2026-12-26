// The plugin as an app sees it: loading it, its state, and requests to it, through siltaload.dll.
using System;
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
    public bool InLobby;
    public uint TitleId;
    public string Room = "";
    public bool HostWatch;
    public bool Hosting;
}

public static class Silta
{
    public const string PluginFile = "silta360.xex";
    public const int RoomNameMax = 79;
    const int StateBytes = 13 * 4 + 80 + 2 * 4;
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
            -1 => "Another load is under way.",
            -2 => "This console's system software has no loader call.",
            -3 => "The system thread could not be started.",
            -4 => "The load did not finish in time.",
            -5 => "The plugin's path is too long.",
            _ => $"The console refused the plugin (0x{status:X8}).",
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
        return state;
    }

    // The console's byte order, whatever the runtime's.
    static uint Word(byte[] raw, int index) =>
        (uint)(raw[index * 4] << 24 | raw[index * 4 + 1] << 16 | raw[index * 4 + 2] << 8 | raw[index * 4 + 3]);

    // False when the plugin isn't loaded or hasn't taken the request before this one yet.
    public static bool Join(string room) => Request("j " + room);
    public static bool Leave() => Request("l");
    public static bool SetAutomatic(bool on) => Request(on ? "a 1" : "a 0");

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
