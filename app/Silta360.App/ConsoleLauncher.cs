// Finds and starts games for the standalone app: the disc in the drive, the packages the console lists, and the
// Games folders at the root of the drives. The calls are those the console's own dashboard makes, by ordinal.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Adk360.Platform;

namespace Silta360;

public sealed class ConsoleLauncher : Launcher
{
    // The app updates itself from its own folder. Its own program file is the one thing it cannot replace while it
    // runs: the runtime holds default.xex open. update.xex, a small program in the package, moves that file once
    // the app has ended, and starts the app again; that start finishes the update (docs/UPDATER.md).
    const string Finisher = "update.xex", Program = "default.xex";
    static readonly string Home = AppContext.BaseDirectory;
    static string Marker(bool restart) => Path.Combine(Home, Updater.StageFolder, restart ? "restart" : "later");

    // The player's answer, given before the app was started again by update.xex.
    public static bool Answered;

    public override string UpdateFolder => Home;
    public override bool RestartAnswered => Answered;

    // At the start, before anything else reads the folder. False when the app is about to end: the console restarts.
    public static bool StartUpdate()
    {
        Updater.Deferred = new[] { Program };
        // The runtime's rename refuses a file in use, which the running program's other files are.
        Updater.Rename = (from, to, replace) => Silta.MoveInAppFolder(Path.GetRelativePath(Home, from), Path.GetRelativePath(Home, to), replace);
        Updater.Log = line => Console.Error.WriteLine(line);
        try
        {
            bool restart = File.Exists(Marker(true));
            Answered = restart || File.Exists(Marker(false));
            // Finishes what a swap left, as far as it can: all of it once update.xex has moved the program file.
            if (Updater.Recover(Home) && restart)
            {
                Thread.Sleep(3000); // What was written last is on the drive before the console goes.
                Silta.RestartConsole();
                return false;
            }
        }
        catch (Exception e) { Console.Error.WriteLine("update: " + e.Message); }
        return true;
    }

    // An update waits for the program file to be moved, and the program that moves it is there.
    public static bool Waiting => Updater.Pending(Home) && File.Exists(Path.Combine(Home, Finisher));

    // Ends the app and starts update.xex, which starts the app again. For the page's thread.
    public static void Finish()
    {
        try { XboxApp.Launch(Path.Combine(Home, Finisher)); }
        catch (Exception e) { Console.Error.WriteLine("update: " + e.Message); }
    }

    public override void AfterUpdate(bool restart)
    {
        if (!Waiting)
        {
            base.AfterUpdate(restart);
            return;
        }
        try { File.WriteAllText(Marker(restart), ""); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        Finish();
    }

    const string Executable = "default.xex", Disc = @"\Device\Cdrom0";
    static readonly string[] Drives =
    {
        @"\Device\Harddisk0\Partition1", @"\Device\Mass0", @"\Device\Mass1", @"\Device\Mass2",
        @"\Device\BuiltInMuUsb\Storage", @"\Device\BuiltInMuMmc\Storage",
    };

    public override async Task<Func<string>> Find(uint titleId)
    {
        // Reading the drives can take seconds.
        (string folder, byte[] package) = await Task.Run(() => Look(titleId));
        if (package != null)
            return () =>
            {
                uint status = XamContentLaunchImageInternalEx(package, Executable, 0);
                return Strings.Format("Message.StartFailedCode", status);
            };
        if (folder != null)
            return () =>
            {
                XamLoaderLaunchTitleEx(folder + "\\" + Executable, folder, null, 0);
                return Strings.Get("Message.StartFailed");
            };
        return null;
    }

    static (string Folder, byte[] Package) Look(uint titleId)
    {
        const uint TrayReady = 0; // closed, and the disc read
        if (titleId == 0)
            return (null, null);
        if (XamLoaderGetDvdTrayState() == TrayReady && TitleOf(Disc) == titleId)
            return (Disc, null);
        if (Package(titleId) is { } package)
            return (null, package);
        foreach (string drive in Drives)
            try
            {
                foreach (string found in Directory.GetDirectories(Net(drive + @"\Games")))
                {
                    string folder = drive + @"\Games\" + Path.GetFileName(found);
                    if (TitleOf(folder) == titleId)
                        return (folder, null);
                }
            }
            catch (Exception) { } // No such drive, or no such folder on it.
        return (null, null);
    }

    // The runtime takes the kernel's paths with its own separator.
    static string Net(string device) => device.Replace('\\', '/');

    // The title id in the folder's executable, 0 when there is none: one of the header's key and value pairs has the
    // offset of the execution info, and the id is 12 bytes into that.
    static uint TitleOf(string folder)
    {
        const uint ExecutionInfo = 0x40006;
        try
        {
            string path = Net(folder + "\\" + Executable);
            if (!File.Exists(path))
                return 0;
            using FileStream file = File.OpenRead(path);
            var header = new byte[0x1000];
            int read = file.ReadAtLeast(header, header.Length, false);
            if (read < 0x18 || Word(header, 0) != 0x58455832) // "XEX2"
                return 0;
            uint count = Word(header, 0x14);
            for (int i = 0; i < count && 0x18 + i * 8 + 8 <= read; i++)
            {
                if (Word(header, 0x18 + i * 8) != ExecutionInfo)
                    continue;
                file.Position = Word(header, 0x1C + i * 8);
                file.ReadExactly(header, 0, 16);
                return Word(header, 12);
            }
        }
        catch (Exception) { }
        return 0;
    }

    // A package that starts the title, as the console's own record of it. A game installed from its disc is not one: it
    // needs the disc.
    static byte[] Package(uint titleId)
    {
        const uint Any = 0xFFFFFFFF, NoError = 0;
        const int RecordBytes = 0x200, AtOnce = 16, EmptyCalls = 200, EmptyWaitMs = 25;
        // Games on demand, arcade, title, community, demo: the first kind there is.
        uint[] kinds = { 0x7000, 0xD0000, 0xA0000, 0x2000000, 0x80000 };
        if (XamContentAggregateCreateEnumerator(0, 0, Any, titleId, out uint list) != NoError)
            return null;
        var found = new List<byte[]>();
        try
        {
            var records = new byte[RecordBytes * AtOnce];
            // The console gathers the packages as it goes: a call can give none before the last one.
            for (int empty = 0; empty < EmptyCalls && XamEnumerate(list, 0, records, (uint)records.Length, out uint count, 0) == NoError;)
            {
                if (count == 0)
                {
                    empty++;
                    Thread.Sleep(EmptyWaitMs);
                    continue;
                }
                empty = 0;
                for (int i = 0; i < count; i++)
                    found.Add(records.AsSpan(i * RecordBytes, RecordBytes).ToArray());
            }
        }
        finally { NtClose(list); }
        found.RemoveAll(record => Array.IndexOf(kinds, Word(record, 4)) < 0 || Word(record, 0x140) != titleId);
        if (found.Count == 0)
            return null;
        List<byte[]> best = found.GroupBy(record => Array.IndexOf(kinds, Word(record, 4))).OrderBy(kind => kind.Key).First().ToList();
        // Of a game on several discs, the first.
        return best.Count == 1 ? best[0] : best.OrderBy(DiscNumber).First();
    }

    static int DiscNumber(byte[] record)
    {
        var details = new byte[0x93D8]; // the package's header from its offset 0x344
        return XamContentGetMetaDataInternal(record, details, 0) == 0 ? details[0x366 - 0x344] : int.MaxValue;
    }

    static uint Word(byte[] raw, int at) => (uint)(raw[at] << 24 | raw[at + 1] << 16 | raw[at + 2] << 8 | raw[at + 3]);

    // The console's own dashboard, from the flash, even where another is set to start in its place: a launcher lets a
    // start through that is made as the system makes one, with the folder linked as XSYSLAUNCH: and given as its drive.
    public override string Dashboard()
    {
        const string Flash = @"\Device\Flash", Drive = @"XSYSLAUNCH:\";
        var link = new KernelString(@"\System??\XSYSLAUNCH:");
        var target = new KernelString(Flash);
        // One left by an earlier start could point elsewhere.
        ObDeleteSymbolicLink(ref link);
        bool linked = ObCreateSymbolicLink(ref link, ref target) >= 0;
        XamLoaderLaunchTitleEx(Flash + @"\dash.xex", linked ? Drive : Flash, null, 0);
        return base.Dashboard();
    }

    // The kernel's ANSI_STRING. Its text is not freed: the app ends with the call it is for.
    [StructLayout(LayoutKind.Sequential)]
    struct KernelString
    {
        public ushort Length, Room;
        public IntPtr Text;

        public KernelString(string text)
        {
            Length = (ushort)Encoding.ASCII.GetByteCount(text);
            Room = (ushort)(Length + 1);
            Text = Marshal.StringToHGlobalAnsi(text);
        }
    }

    [DllImport("xam.xex", EntryPoint = "#421", CharSet = CharSet.Ansi)]
    static extern void XamLoaderLaunchTitleEx(string path, string drive, string commandLine, uint flags);
    [DllImport("xam.xex", EntryPoint = "#426")]
    static extern uint XamLoaderGetDvdTrayState();
    [DllImport("xam.xex", EntryPoint = "#592")]
    static extern uint XamEnumerate(uint list, uint flags, byte[] records, uint bytes, out uint count, uint overlapped);
    [DllImport("xam.xex", EntryPoint = "#622")]
    static extern uint XamContentGetMetaDataInternal(byte[] record, byte[] details, uint overlapped);
    [DllImport("xam.xex", EntryPoint = "#633")]
    static extern uint XamContentAggregateCreateEnumerator(ulong xuid, uint device, uint type, uint titleId, out uint list);
    [DllImport("xam.xex", EntryPoint = "#660", CharSet = CharSet.Ansi)]
    static extern uint XamContentLaunchImageInternalEx(byte[] record, string executable, uint flags);
    [DllImport("xboxkrnl.exe", EntryPoint = "#207")]
    static extern int NtClose(uint handle);
    [DllImport("xboxkrnl.exe", EntryPoint = "#259")]
    static extern int ObCreateSymbolicLink(ref KernelString name, ref KernelString target);
    [DllImport("xboxkrnl.exe", EntryPoint = "#260")]
    static extern int ObDeleteSymbolicLink(ref KernelString name);
}
