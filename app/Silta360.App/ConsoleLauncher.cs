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
    // The app updates itself from the project's releases on GitHub with the kit's updater (docs/UPDATER.md): the
    // newest release's zip is downloaded and checked, unpacked in a folder inside the app's, and its files put in
    // place by a job the kit plans. What the running app cannot move, the kit's updater.xex moves once the app has
    // ended; the app starts again either way, as the new version.
    // A fork names its own repository here and in SILTA_UPDATE_URL (src/update.h).
    const string Repository = "Digiex/Silta360";
    const string ZipPrefix = "Silta360-", OtherPrefix = "Silta360-Silverdash-", ZipSuffix = ".zip";
    const string Staged = "_update", Zip = "_update.zip";
    // For trying an update without publishing one: a file of this name beside the app, holding the address to ask
    // in place of https://api.github.com. tools/package.py lets no package carry it.
    const string AddressFile = "update.txt";
    // "Restart now" was answered while updater.xex still had files to move: the next start restarts the console.
    const string RestartMark = "update-restart.txt";
    // Without these a zip is another package, or none of this app's.
    static readonly string[] Needed = { "default.xex", "silta360.xex", "files.txt" };
    static readonly string Home = AppContext.BaseDirectory;
    static UpdateStart start;

    // The player's answer, given before the app was started again as the new version.
    public static bool Answered;

    public override string UpdateFolder => Home;
    public override bool RestartAnswered => Answered;

    static void Log(string line) => Console.Error.WriteLine("update: " + line);

    // At the start, before the page. False when the app is about to end: the console restarts.
    public static bool StartUpdate()
    {
        try
        {
            start = AppUpdater.OnStart();
            string mark = Path.Combine(Home, RestartMark);
            bool restart = File.Exists(mark);
            if (restart)
                File.Delete(mark);
            if (start.Log != null && start.State != UpdateState.Finished)
                Log(start.Log.TrimEnd());
            // The first start after an update, not after a version only settling in: the question was asked then.
            if (start.State == UpdateState.Finished && !start.Settled)
            {
                Answered = true;
                if (restart)
                {
                    Thread.Sleep(3000); // What was written last is on the drive before the console goes.
                    Silta.RestartConsole();
                    return false;
                }
            }
        }
        catch (Exception e) { Log(e.Message); }
        return true;
    }

    // Once the page is on screen, on a thread of its own: goes on with an update that was cut short, or has a
    // version that arrived by other means than the updater (copied by hand, say) settle in. True when the app has
    // to start again for it (AppUpdater.Restart, on the page's thread).
    public static bool SettleIn()
    {
        try
        {
            if (start == null)
                return false;
            if (start.State is UpdateState.Interrupted or UpdateState.Failed)
            {
                UpdateRun again = AppUpdater.Continue();
                // One that failed is handed to updater.xex once only: it failed there before.
                if (again.Finished || (start.State == UpdateState.Interrupted && AppUpdater.HandsOver))
                    return true;
                Log($"given up at step {again.DoneBefore + again.DoneNow + 1} of {again.Steps}: {again.Error}");
                AppUpdater.Forget();
                return false;
            }
            UpdateRun settle = AppUpdater.Settle();
            return settle != null && ((!settle.Finished && AppUpdater.HandsOver) || AppUpdater.RestartAdvised);
        }
        catch (Exception e) { Log(e.Message); }
        return false;
    }

    static ReleaseDownloader Releases()
    {
        var releases = new ReleaseDownloader(Repository, name => name.StartsWith(ZipPrefix, StringComparison.Ordinal)
            && !name.StartsWith(OtherPrefix, StringComparison.Ordinal) && name.EndsWith(ZipSuffix, StringComparison.Ordinal));
        try
        {
            string named = File.ReadAllLines(Path.Combine(Home, AddressFile)).FirstOrDefault()?.Trim().TrimEnd('/');
            if (!string.IsNullOrEmpty(named))
                releases.Api = named;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        return releases;
    }

    public override async Task<UpdateRelease> CheckUpdate(Version own)
    {
        AppRelease latest;
        try { latest = await Releases().Latest(); }
        catch (System.Text.Json.JsonException e) { throw new UpdateException(UpdateProblem.Release, e.Message, e); }
        catch (Exception e) when (e is System.Net.Http.HttpRequestException or OperationCanceledException or IOException)
        {
            throw new UpdateException(UpdateProblem.Network, e.Message, e);
        }
        // No release, or none with the app's zip.
        if (latest == null || latest.Prerelease || Updater.ParseVersion(latest.Tag) is not { } version || version <= own)
            return null;
        // The download is checked against what the release says of it.
        if (latest.Sha256 == null || latest.Size <= 0)
            throw new UpdateException(UpdateProblem.Release, "the release gives no size or SHA-256 for " + latest.AssetName);
        return new UpdateRelease(version, latest.Notes, latest.Size, latest);
    }

    // The console's "disk full" and "not enough space".
    static UpdateProblem OfFiles(Exception e) => (e.HResult & 0xFFFF) is 0x70 or 0x27 ? UpdateProblem.Space : UpdateProblem.Files;

    public override async Task InstallUpdate(UpdateRelease offer, Action<double> progress)
    {
        var release = (AppRelease)offer.Source;
        string zip = Path.Combine(Home, Zip), staged = Path.Combine(Home, Staged);
        // The download is the first half of the way, unpacking the third quarter, the files' moves the last.
        try
        {
            try { await Releases().Download(release, zip, (got, size) => progress?.Invoke(size > 0 ? 0.5 * got / size : 0)); }
            catch (Exception e) when (e is InvalidDataException or System.Net.Http.HttpRequestException or OperationCanceledException)
            {
                throw new UpdateException(UpdateProblem.Download, e.Message, e);
            }
            try
            {
                ReleaseDownloader.Unpack(zip, staged, (done, files) => progress?.Invoke(0.5 + 0.25 * done / Math.Max(1, files)));
                if (Needed.FirstOrDefault(name => !File.Exists(Path.Combine(staged, name))) is { } missing)
                {
                    Directory.Delete(staged, true);
                    throw new UpdateException(UpdateProblem.Package, "the zip has no " + missing);
                }
            }
            catch (InvalidDataException e) { throw new UpdateException(UpdateProblem.Package, e.Message, e); }
            finally { File.Delete(zip); }
            UpdateRun run = AppUpdater.Apply(Staged, step => progress?.Invoke(0.75 + 0.25 * step.Done / Math.Max(1, step.Steps)));
            // What is left with updater.xex to do it is done when the app starts again.
            if (!run.Finished && !AppUpdater.HandsOver)
                throw new UpdateException(UpdateProblem.Files, run.Error ?? "the update's job stopped");
            progress?.Invoke(1);
        }
        catch (UpdateException e)
        {
            Log(e.Message);
            throw;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or FormatException or InvalidOperationException)
        {
            Log(e.Message);
            throw new UpdateException(OfFiles(e), e.Message, e);
        }
    }

    // On the page's thread.
    public override void AfterUpdate(bool restart, bool updated)
    {
        // The console's restart loads the new version of everything, once every file is in place.
        if (!updated || (restart && !AppUpdater.HandsOver))
        {
            base.AfterUpdate(restart, updated);
            return;
        }
        if (restart)
            try { File.WriteAllText(Path.Combine(Home, RestartMark), ""); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        AppUpdater.Restart();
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
