// Updating the standalone app from the project's releases on GitHub (docs/UPDATER.md): the newest release is looked
// up, its zip downloaded and checked against the size and SHA-256 the release gives, unpacked beside the app and its
// files put in place by renames. No user interface here, and nothing of the console: it works on a folder, so a PC
// can try it (tests/updater).
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace Silta360;

// What went wrong, for the page to say in the player's language.
public enum UpdateProblem
{
    Network,   // GitHub was not reached, or did not answer as expected
    Release,   // the answer is not a release this app can install
    Download,  // the download ended early or is not what the release says it is
    Package,   // the zip is not this app's package
    Space,     // the drive has no room
    Files,     // a file could not be written or moved; the files are as they were
    Cancelled,
}

public sealed class UpdateException : Exception
{
    public UpdateProblem Problem { get; }

    public UpdateException(UpdateProblem problem, string detail, Exception inner = null) : base(detail, inner) => Problem = problem;
}

// A published release that is newer than this build.
public sealed class UpdateRelease
{
    public Version Version;
    public string Tag = "", Name = "", Notes = "";
    public string ZipUrl = "";
    public long ZipSize;
    public string Sha256 = "";
}

public sealed class Updater
{
    // A fork names its own repository here and in SILTA_UPDATE_URL (src/update.h).
    public const string Latest = "https://api.github.com/repos/Digiex/Silta360/releases/latest";
    // For trying an update without publishing one: a file of this name beside the app, holding another address for
    // the release's description. tools/package.py lets no package carry it.
    public const string AddressFile = "update.txt";
    // The version the player chose not to be told of again.
    public const string SkipFile = "update-skip.txt";
    public const string StageFolder = "_update", RetiredFolder = "bak", Journal = "updating.txt";
    // Every file the last update put in place, a path a line: what the next one retires when it no longer has it.
    public const string Installed = "installed.txt";
    const string ZipName = "release.zip", Unpacked = "files", JournalEnd = "#end", FileList = "files.txt";
    const string ZipPrefix = "Silta360-", ZipSuffix = ".zip";
    const int MostFiles = 400;
    const long MostBytes = 96L << 20, MostZipBytes = 64L << 20;
    // Without these a zip is another package, or none of this app's.
    static readonly string[] Needed = { "default.xex", "silta360.xex", FileList };
    // Placed last, once everything they load is there: a swap cut short before them starts as the old version.
    static readonly string[] Last = { "silta360.xex", "default.xex" };
    // The player's own, which no package may bring or take away.
    static readonly string[] Kept = { "silta360.ini", "rooms.txt", AddressFile, SkipFile, Journal, Installed };
    static readonly string[] KeptFolders = { "covers/", "shaders/", "tmp/", StageFolder + "/", RetiredFolder + "/" };

    readonly string folder;
    readonly HttpClient http;

    // folder: where the app runs from.
    public Updater(string folder, HttpMessageHandler handler = null)
    {
        this.folder = folder;
        http = handler == null ? new HttpClient() : new HttpClient(handler);
        http.Timeout = Timeout.InfiniteTimeSpan; // each request has its own limit
        // GitHub's API refuses a request without one. Nothing of the console or the player is in it.
        http.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("Silta360-Updater", "1"));
    }

    // Where the release's description is read from.
    public string Address
    {
        get
        {
            try
            {
                string named = File.ReadAllLines(Path.Combine(folder, AddressFile)).FirstOrDefault()?.Trim();
                if (!string.IsNullOrEmpty(named))
                    return named;
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            return Latest;
        }
    }

    // How a file is renamed: (from, to, replace what is there). A console app sets its own, which also renames the
    // files the running program has open.
    public static Action<string, string, bool> Rename = (from, to, replace) => File.Move(from, to, replace);

    // Files the running program cannot rename: its own program file, where the runtime holds it open. They are left
    // for last, staged, with the journal kept; something else moves them once the program has ended, and the next
    // start finishes (Pending, Recover).
    public static string[] Deferred = Array.Empty<string>();

    // A swap waits for the deferred files to be moved.
    public static bool Pending(string folder) => File.Exists(Path.Combine(folder, Journal));

    // Told what went wrong, for a log.
    public static Action<string> Log = _ => { };

    public string Skipped
    {
        get
        {
            try { return File.ReadAllText(Path.Combine(folder, SkipFile)).Trim(); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return ""; }
        }
        set
        {
            try { File.WriteAllText(Path.Combine(folder, SkipFile), value); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
    }

    // A release's notes as a message box can show them: no Markdown, nothing after the list of downloads.
    public static string PlainNotes(string notes, int most)
    {
        var plain = new StringBuilder();
        foreach (string raw in (notes ?? "").Replace("\r", "").Split('\n'))
        {
            string line = raw.Trim();
            if (line.StartsWith("## Downloads", StringComparison.OrdinalIgnoreCase))
                break;
            if (line.Length == 0 || line.StartsWith("#"))
                continue;
            // [text](address) is its text.
            for (int open = line.IndexOf('['); open >= 0; open = line.IndexOf('[', open + 1))
            {
                int close = line.IndexOf("](", open, StringComparison.Ordinal), end = close < 0 ? -1 : line.IndexOf(')', close);
                if (end < 0)
                    break;
                line = line.Substring(0, open) + line.Substring(open + 1, close - open - 1) + line.Substring(end + 1);
            }
            line = line.Replace("**", "").Replace("`", "");
            if (plain.Length > 0)
                plain.Append('\n');
            plain.Append(line);
        }
        string text = plain.ToString();
        return text.Length <= most ? text : most < 4 ? "" : text.Substring(0, most - 3).TrimEnd() + "...";
    }

    // "v1.2.3" or "1.2.3", up to four numbers; null for anything else.
    public static Version ParseVersion(string text)
    {
        if (string.IsNullOrEmpty(text))
            return null;
        if (text[0] == 'v')
            text = text.Substring(1);
        string[] parts = text.Split('.');
        if (parts.Length < 1 || parts.Length > 4)
            return null;
        var numbers = new int[4];
        for (int i = 0; i < parts.Length; i++)
            if (parts[i].Length == 0 || parts[i].Length > 6 || !parts[i].All(c => c >= '0' && c <= '9') || !int.TryParse(parts[i], out numbers[i]))
                return null;
        return new Version(numbers[0], numbers[1], numbers[2], numbers[3]);
    }

    public static string Show(Version version) =>
        version == null ? "" : version.Revision > 0 ? version.ToString(4) : version.ToString(3);

    // The newest release when it is newer than |own| and this app can install it, else null.
    public async Task<UpdateRelease> Check(Version own, CancellationToken cancel = default)
    {
        string json;
        try
        {
            using var limit = CancellationTokenSource.CreateLinkedTokenSource(cancel);
            limit.CancelAfter(TimeSpan.FromSeconds(30));
            using var request = new HttpRequestMessage(HttpMethod.Get, Address);
            request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
            using HttpResponseMessage answer = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, limit.Token).ConfigureAwait(false);
            if (answer.StatusCode == HttpStatusCode.NotFound)
                return null; // no release yet
            if (!answer.IsSuccessStatusCode)
                throw new UpdateException(UpdateProblem.Network, "status " + (int)answer.StatusCode);
            if (answer.Content.Headers.ContentLength > (1 << 20))
                throw new UpdateException(UpdateProblem.Release, "too long an answer");
            json = await answer.Content.ReadAsStringAsync(limit.Token).ConfigureAwait(false);
        }
        catch (OperationCanceledException) when (cancel.IsCancellationRequested) { throw new UpdateException(UpdateProblem.Cancelled, "cancelled"); }
        catch (Exception e) when (e is HttpRequestException or IOException or OperationCanceledException)
        {
            throw new UpdateException(UpdateProblem.Network, e.Message, e);
        }
        UpdateRelease release = Parse(json);
        return release != null && own != null && release.Version > own ? release : null;
    }

    // The release in GitHub's answer, or null when it names no version or is a draft or pre-release.
    public static UpdateRelease Parse(string json)
    {
        try
        {
            using JsonDocument document = JsonDocument.Parse(json);
            JsonElement root = document.RootElement;
            static string Text(JsonElement from, string name) =>
                from.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String ? value.GetString() : "";
            static bool Flag(JsonElement from, string name) => from.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.True;
            var release = new UpdateRelease { Tag = Text(root, "tag_name"), Name = Text(root, "name"), Notes = Text(root, "body") };
            release.Version = ParseVersion(release.Tag);
            if (release.Version == null || !release.Tag.StartsWith("v", StringComparison.Ordinal) || Flag(root, "draft") || Flag(root, "prerelease"))
                return null;
            string wanted = ZipPrefix + release.Tag.Substring(1) + ZipSuffix;
            if (!root.TryGetProperty("assets", out JsonElement assets) || assets.ValueKind != JsonValueKind.Array)
                throw new UpdateException(UpdateProblem.Release, "no files");
            foreach (JsonElement asset in assets.EnumerateArray())
            {
                if (Text(asset, "name") != wanted)
                    continue;
                release.ZipUrl = Text(asset, "url");
                release.ZipSize = asset.TryGetProperty("size", out JsonElement size) && size.TryGetInt64(out long bytes) ? bytes : 0;
                string digest = Text(asset, "digest");
                const string Kind = "sha256:";
                if (digest.StartsWith(Kind, StringComparison.OrdinalIgnoreCase))
                    release.Sha256 = digest.Substring(Kind.Length).ToLowerInvariant();
            }
            if (release.ZipUrl.Length == 0)
                throw new UpdateException(UpdateProblem.Release, "no " + wanted);
            if (release.Sha256.Length != 64 || !release.Sha256.All(Uri.IsHexDigit) || release.ZipSize <= 0 || release.ZipSize > MostZipBytes)
                throw new UpdateException(UpdateProblem.Release, "no size or SHA-256 for " + wanted);
            if (!Uri.TryCreate(release.ZipUrl, UriKind.Absolute, out Uri address) || (address.Scheme != "https" && address.Scheme != "http"))
                throw new UpdateException(UpdateProblem.Release, "no address for " + wanted);
            return release;
        }
        catch (JsonException e) { throw new UpdateException(UpdateProblem.Release, e.Message, e); }
    }

    // Downloads the release and puts its files in place. progress: 0 to 1, the download its first half. When it
    // returns, the new version is what the next start runs; when it throws, the files are as they were (or, where
    // even that failed, a journal is left for Recover at the next start).
    public async Task Install(UpdateRelease release, Action<double> progress = null, CancellationToken cancel = default)
    {
        string stage = Path.Combine(folder, StageFolder), zip = Path.Combine(stage, ZipName), unpacked = Path.Combine(stage, Unpacked);
        try
        {
            Recover(folder);
            DeleteTree(stage);
            Directory.CreateDirectory(stage);
            CheckRoom(release.ZipSize * 3);
            await Download(release, zip, value => progress?.Invoke(value / 2), cancel).ConfigureAwait(false);
            List<string> files = Unpack(zip, unpacked, value => progress?.Invoke(0.5 + value / 2), cancel);
            File.Delete(zip);
            cancel.ThrowIfCancellationRequested();
            Swap(folder, files, null);
            progress?.Invoke(1);
        }
        catch (OperationCanceledException) { DeleteTree(stage, false); throw new UpdateException(UpdateProblem.Cancelled, "cancelled"); }
        catch (UpdateException) { if (!File.Exists(Path.Combine(folder, Journal))) DeleteTree(stage, false); throw; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            Log("update: " + e.Message);
            if (!File.Exists(Path.Combine(folder, Journal)))
                DeleteTree(stage, false);
            throw new UpdateException(IsFull(e) ? UpdateProblem.Space : UpdateProblem.Files, e.Message, e);
        }
    }

    void CheckRoom(long needed)
    {
        long free;
        try { free = new DriveInfo(Path.GetPathRoot(Path.GetFullPath(folder))).AvailableFreeSpace; }
        catch (Exception) { return; } // a drive that does not say: the writes tell
        if (free < needed)
            throw new UpdateException(UpdateProblem.Space, $"{free} bytes free, {needed} needed");
    }

    static bool IsFull(Exception e) => (e.HResult & 0xFFFF) is 0x70 or 0x27;

    async Task Download(UpdateRelease release, string zip, Action<double> progress, CancellationToken cancel)
    {
        try
        {
            using var request = new HttpRequestMessage(HttpMethod.Get, release.ZipUrl);
            // GitHub's API answers an asset's address with the file when asked for this.
            request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/octet-stream"));
            using HttpResponseMessage answer = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancel).ConfigureAwait(false);
            if (!answer.IsSuccessStatusCode)
                throw new UpdateException(UpdateProblem.Download, "status " + (int)answer.StatusCode);
            if (answer.Content.Headers.ContentLength is long said && said != release.ZipSize)
                throw new UpdateException(UpdateProblem.Download, $"{said} bytes offered, {release.ZipSize} expected");
            using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            long got = 0;
            using (Stream from = await answer.Content.ReadAsStreamAsync(cancel).ConfigureAwait(false))
            using (var to = new FileStream(zip, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 16))
            {
                var buffer = new byte[1 << 16];
                while (true)
                {
                    // A server that stops sending ends the download instead of holding the page.
                    using var limit = CancellationTokenSource.CreateLinkedTokenSource(cancel);
                    limit.CancelAfter(TimeSpan.FromSeconds(60));
                    int read = await from.ReadAsync(buffer.AsMemory(), limit.Token).ConfigureAwait(false);
                    if (read == 0)
                        break;
                    got += read;
                    if (got > release.ZipSize)
                        throw new UpdateException(UpdateProblem.Download, "more than the release's size");
                    hash.AppendData(buffer, 0, read);
                    to.Write(buffer, 0, read);
                    progress(Math.Min(1.0, (double)got / release.ZipSize));
                }
            }
            if (got != release.ZipSize)
                throw new UpdateException(UpdateProblem.Download, $"{got} bytes of {release.ZipSize}");
            string sha = Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
            if (sha != release.Sha256)
                throw new UpdateException(UpdateProblem.Download, "the SHA-256 is not the release's");
        }
        catch (OperationCanceledException) when (cancel.IsCancellationRequested) { throw; }
        catch (Exception e) when (e is HttpRequestException or OperationCanceledException)
        {
            throw new UpdateException(UpdateProblem.Download, e.Message, e);
        }
    }

    // A path as a package may have it: forward slashes, no drive, no way out of the folder, nothing of the player's.
    static bool Allowed(string path)
    {
        if (path.Length == 0 || path.Length > 200 || path[0] == '/' || path.Contains('\\') || path.Contains(':'))
            return false;
        if (path.Split('/').Any(part => part.Length == 0 || part == "." || part == ".." || part.Length > 42 || part.EndsWith(".") || part.EndsWith(" ")))
            return false;
        if (path.Any(c => c < 0x20 || "<>\"|?*".Contains(c)))
            return false;
        return !Kept.Contains(path, StringComparer.OrdinalIgnoreCase)
            && !KeptFolders.Any(kept => path.StartsWith(kept, StringComparison.OrdinalIgnoreCase));
    }

    static string At(string root, string path) => Path.Combine(root, path.Replace('/', Path.DirectorySeparatorChar));

    // The zip's files into |unpacked|; their paths. Nothing is taken from a zip with one thing wrong.
    static List<string> Unpack(string zip, string unpacked, Action<double> progress, CancellationToken cancel)
    {
        var files = new List<string>();
        try
        {
            using ZipArchive archive = ZipFile.OpenRead(zip);
            List<ZipArchiveEntry> entries = archive.Entries.Where(entry => !entry.FullName.EndsWith("/")).ToList();
            long total = entries.Sum(entry => entry.Length);
            if (entries.Count == 0 || entries.Count > MostFiles || total > MostBytes)
                throw new UpdateException(UpdateProblem.Package, $"{entries.Count} files, {total} bytes");
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (ZipArchiveEntry entry in entries)
                if (!Allowed(entry.FullName) || !seen.Add(entry.FullName))
                    throw new UpdateException(UpdateProblem.Package, "a file it may not have: " + entry.FullName);
            foreach (string needed in Needed)
                if (!seen.Contains(needed))
                    throw new UpdateException(UpdateProblem.Package, "no " + needed);
            long done = 0;
            var buffer = new byte[1 << 16];
            foreach (ZipArchiveEntry entry in entries)
            {
                cancel.ThrowIfCancellationRequested();
                string to = At(unpacked, entry.FullName);
                Directory.CreateDirectory(Path.GetDirectoryName(to));
                long written = 0;
                using (Stream from = entry.Open())
                using (var file = new FileStream(to, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 16))
                {
                    int read;
                    while ((read = from.Read(buffer, 0, buffer.Length)) > 0)
                    {
                        written += read;
                        if (written > entry.Length)
                            throw new UpdateException(UpdateProblem.Package, "longer than it says: " + entry.FullName);
                        file.Write(buffer, 0, read);
                        progress(total > 0 ? (double)(done + written) / total : 1);
                    }
                }
                if (written != entry.Length)
                    throw new UpdateException(UpdateProblem.Package, "shorter than it says: " + entry.FullName);
                done += written;
                files.Add(entry.FullName);
            }
        }
        catch (InvalidDataException e) { throw new UpdateException(UpdateProblem.Package, e.Message, e); }
        return files;
    }

    // ---- The swap ----
    //
    // The journal names every path placed ("+ path") and every old file retired ("- path"), then says it is whole.
    // From before the first rename until after the last, no file of either version is deleted, only moved between
    // the staging folder, its place and the retired folder. So a swap cut short is finished at the next start.

    static IEnumerable<string> Lines(string file)
    {
        try { return File.ReadAllLines(file).Select(line => line.Trim()).Where(line => line.Length > 0).ToList(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return Array.Empty<string>(); }
    }

    // stopAfter: for tests, the number of renames after which the power goes.
    public static void Swap(string folder, List<string> files, int? stopAfter)
    {
        string stage = Path.Combine(folder, StageFolder), unpacked = Path.Combine(stage, Unpacked), retired = Path.Combine(folder, RetiredFolder);
        var placing = new HashSet<string>(files, StringComparer.OrdinalIgnoreCase);
        // What the version in place has that the new one does not.
        List<string> retiring = Lines(Path.Combine(folder, Installed)).Concat(Lines(Path.Combine(folder, FileList)))
            .Select(path => path.Replace('\\', '/')).Distinct(StringComparer.OrdinalIgnoreCase)
            .Where(path => Allowed(path) && !placing.Contains(path) && File.Exists(At(folder, path))).ToList();
        List<string> ordered = files.Where(path => !Last.Contains(path, StringComparer.OrdinalIgnoreCase))
            .Concat(Last.Where(placing.Contains)).ToList();
        DeleteTree(retired);
        File.WriteAllLines(Path.Combine(unpacked, Installed + ".new"), files);
        var journal = new List<string>();
        journal.AddRange(ordered.Select(path => "+ " + path));
        journal.AddRange(retiring.Select(path => "- " + path));
        journal.Add(JournalEnd);
        string journalFile = Path.Combine(folder, Journal);
        File.WriteAllLines(journalFile + ".tmp", journal);
        Rename(journalFile + ".tmp", journalFile, true);
        var moves = new Moves { StopAfter = stopAfter };
        try
        {
            Finish(folder, journal, moves);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            // Back as it was; where that fails too the journal stays, for the next start to finish with.
            if (moves.Undo())
            {
                File.Delete(journalFile);
                DeleteTree(retired, false);
            }
            throw;
        }
    }

    sealed class Moves
    {
        public int? StopAfter;
        readonly List<(string From, string To)> done = new();

        public void Move(string from, string to)
        {
            if (StopAfter is int left)
            {
                if (left <= 0)
                    throw new PowerCut();
                StopAfter = left - 1;
            }
            Directory.CreateDirectory(Path.GetDirectoryName(to));
            Rename(from, to, false);
            done.Add((from, to));
        }

        public bool Undo()
        {
            try
            {
                for (int i = done.Count - 1; i >= 0; i--)
                {
                    Directory.CreateDirectory(Path.GetDirectoryName(done[i].From));
                    Rename(done[i].To, done[i].From, false);
                }
                return true;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
        }
    }

    // What a test throws where the power would go: nothing is undone.
    public sealed class PowerCut : Exception { }

    // Each step looks at what is there, so it can be run again from any point it was cut at.
    // False when deferred files still wait.
    static bool Finish(string folder, List<string> journal, Moves moves)
    {
        bool waiting = false;
        string stage = Path.Combine(folder, StageFolder), unpacked = Path.Combine(stage, Unpacked), retired = Path.Combine(folder, RetiredFolder);
        foreach (string line in journal)
        {
            if (line == JournalEnd || line.Length < 3)
                continue;
            string path = line.Substring(2), place = At(folder, path), old = At(retired, path), next = At(unpacked, path);
            if (line[0] == '+')
            {
                if (!File.Exists(next))
                    continue; // placed already
                if (Deferred.Contains(path, StringComparer.OrdinalIgnoreCase))
                {
                    waiting = true;
                    continue;
                }
                if (File.Exists(place))
                {
                    if (File.Exists(old))
                        throw new IOException("two old copies of " + path);
                    moves.Move(place, old);
                }
                moves.Move(next, place);
            }
            else if (line[0] == '-' && File.Exists(place) && !File.Exists(old))
                moves.Move(place, old);
        }
        if (waiting)
            return false;
        string list = Path.Combine(unpacked, Installed + ".new");
        if (File.Exists(list))
            Rename(list, Path.Combine(folder, Installed), true);
        File.Delete(Path.Combine(folder, Journal));
        DeleteTree(stage, false);
        return true;
    }

    // At the app's start, before anything else: finishes a swap that was cut short. True when it did, so the
    // version in place is newer than the one running.
    public static bool Recover(string folder)
    {
        string journalFile = Path.Combine(folder, Journal);
        try
        {
            if (File.Exists(journalFile + ".tmp"))
                File.Delete(journalFile + ".tmp");
            if (!File.Exists(journalFile))
                return false;
            List<string> journal = Lines(journalFile).ToList();
            if (journal.Count == 0 || journal[^1] != JournalEnd)
            {
                // Not whole: nothing was moved yet.
                File.Delete(journalFile);
                DeleteTree(Path.Combine(folder, StageFolder), false);
                return false;
            }
            return Finish(folder, journal, new Moves());
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }

    static void DeleteTree(string path, bool must = true)
    {
        try
        {
            if (Directory.Exists(path))
                Directory.Delete(path, true);
        }
        catch (Exception e) when (!must && (e is IOException or UnauthorizedAccessException)) { }
    }
}
