// The updater against a folder and a local server: a good update, every refusal, and a swap stopped after each
// single rename and then recovered. Prints one line a test; exit code 1 when any failed.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;
using Silta360;

static class Tests
{
    static int failed;
    static string root;
    static HttpListener server;
    static string address;
    static readonly Dictionary<string, Func<byte[]>> served = new();

    static void Check(string name, bool ok, string detail = "")
    {
        Console.WriteLine((ok ? "ok    " : "FAIL  ") + name + (ok || detail.Length == 0 ? "" : ": " + detail));
        if (!ok)
            failed++;
    }

    static byte[] Zip(Dictionary<string, string> files)
    {
        using var memory = new MemoryStream();
        using (var archive = new ZipArchive(memory, ZipArchiveMode.Create, true))
            foreach (var file in files)
            {
                using Stream to = archive.CreateEntry(file.Key).Open();
                to.Write(Encoding.UTF8.GetBytes(file.Value));
            }
        return memory.ToArray();
    }

    static Dictionary<string, string> Package(string version, params (string Path, string Text)[] more)
    {
        var files = new Dictionary<string, string>
        {
            ["default.xex"] = "app " + version, ["silta360.xex"] = "plugin " + version, ["siltaload.dll"] = "loader " + version,
            ["lang/silta360.fi.txt"] = "fi " + version, ["GUIDE.md"] = "guide " + version,
        };
        foreach (var (path, text) in more)
            files[path] = text;
        files["files.txt"] = string.Join("\n", files.Keys.Where(k => k != "GUIDE.md"));
        return files;
    }

    static string Folder(string name, Dictionary<string, string> files)
    {
        string folder = Path.Combine(root, name);
        if (Directory.Exists(folder))
            Directory.Delete(folder, true);
        foreach (var file in files)
        {
            string at = Path.Combine(folder, file.Key.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(at));
            File.WriteAllText(at, file.Value);
        }
        File.WriteAllText(Path.Combine(folder, "silta360.ini"), "auto=1");
        File.WriteAllText(Path.Combine(folder, Updater.AddressFile), address + "latest.json\n");
        return folder;
    }

    static string Read(string folder, string path)
    {
        string at = Path.Combine(folder, path.Replace('/', Path.DirectorySeparatorChar));
        return File.Exists(at) ? File.ReadAllText(at) : null;
    }

    static string Sha(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();

    static void Serve(string tag, byte[] zip, string sha = null, long? size = null, string name = null, string extra = "")
    {
        string file = name ?? $"Silta360-{tag.TrimStart('v')}.zip";
        served["/zip"] = () => zip;
        served["/latest.json"] = () => Encoding.UTF8.GetBytes(
            $"{{\"tag_name\":\"{tag}\",\"name\":\"Silta360 {tag}\",\"body\":\"Notes\"{extra},\"assets\":[" +
            $"{{\"name\":\"other.zip\",\"url\":\"{address}nothing\",\"size\":1,\"digest\":\"sha256:{new string('0', 64)}\"}}," +
            $"{{\"name\":\"{file}\",\"url\":\"{address}zip\",\"size\":{size ?? zip.Length},\"digest\":\"sha256:{sha ?? Sha(zip)}\"}}]}}");
    }

    static async Task<UpdateProblem?> Problem(Func<Task> run)
    {
        try { await run(); return null; }
        catch (UpdateException e) { return e.Problem; }
    }

    static async Task<int> Main()
    {
        root = Path.Combine(Path.GetTempPath(), "silta-updater-test-" + Environment.ProcessId);
        Directory.CreateDirectory(root);
        var port = new Random().Next(20000, 40000);
        address = $"http://127.0.0.1:{port}/";
        server = new HttpListener();
        server.Prefixes.Add(address);
        server.Start();
        string agent = null, accept = null;
        _ = Task.Run(async () =>
        {
            while (server.IsListening)
            {
                HttpListenerContext context;
                try { context = await server.GetContextAsync(); } catch (Exception) { break; }
                if (context.Request.Url.AbsolutePath == "/zip")
                    (agent, accept) = (context.Request.UserAgent, context.Request.Headers["Accept"]);
                if (served.TryGetValue(context.Request.Url.AbsolutePath, out var body))
                {
                    byte[] bytes = body();
                    context.Response.ContentLength64 = bytes.Length;
                    try { context.Response.OutputStream.Write(bytes); } catch (Exception) { }
                }
                else
                    context.Response.StatusCode = 404;
                try { context.Response.Close(); } catch (Exception) { }
            }
        });
        var own = new Version(1, 0, 1, 0);
        try
        {
            // Versions.
            Check("versions", Updater.ParseVersion("v1.2") == new Version(1, 2, 0, 0) && Updater.ParseVersion("1.2.3.4") == new Version(1, 2, 3, 4)
                && Updater.ParseVersion("v1.2.3-beta") == null && Updater.ParseVersion("") == null && Updater.ParseVersion("v1..2") == null
                && Updater.ParseVersion("v1.2.3.4.5") == null && Updater.Show(new Version(1, 2, 0, 0)) == "1.2.0" && Updater.Show(new Version(1, 2, 3, 4)) == "1.2.3.4");

            // A good update.
            var old = Package("1.0.1", ("gone.dll", "old only"), ("licenses/old.txt", "old licence"));
            byte[] zip = Zip(Package("1.1.0", ("new.dll", "new only")));
            string folder = Folder("good", old);
            File.WriteAllText(Path.Combine(folder, "rooms.txt"), "my room");
            Directory.CreateDirectory(Path.Combine(folder, "covers"));
            File.WriteAllText(Path.Combine(folder, "covers", "1.jpg"), "cover");
            Serve("v1.1.0", zip);
            var updater = new Updater(folder);
            UpdateRelease release = await updater.Check(own);
            Check("a newer release is found", release != null && release.Version == new Version(1, 1, 0, 0) && release.Notes == "Notes" && release.ZipSize == zip.Length);
            var steps = new List<double>();
            await updater.Install(release, steps.Add);
            Check("the request names the updater and asks for the file", agent != null && agent.StartsWith("Silta360-Updater") && accept == "application/octet-stream", agent + " / " + accept);
            Check("new files are in place", Read(folder, "default.xex") == "app 1.1.0" && Read(folder, "silta360.xex") == "plugin 1.1.0"
                && Read(folder, "lang/silta360.fi.txt") == "fi 1.1.0" && Read(folder, "new.dll") == "new only" && Read(folder, "GUIDE.md") == "guide 1.1.0");
            Check("the replaced version is kept", Read(folder, "bak/default.xex") == "app 1.0.1" && Read(folder, "bak/gone.dll") == "old only" && Read(folder, "gone.dll") == null);
            Check("the player's files stay", Read(folder, "silta360.ini") == "auto=1" && Read(folder, "rooms.txt") == "my room" && Read(folder, "covers/1.jpg") == "cover");
            Check("nothing is left over", !Directory.Exists(Path.Combine(folder, Updater.StageFolder)) && !File.Exists(Path.Combine(folder, Updater.Journal))
                && File.ReadAllLines(Path.Combine(folder, Updater.Installed)).Contains("new.dll"));
            Check("progress goes up to the end", steps.Count > 2 && steps[^1] == 1 && steps.Zip(steps.Skip(1)).All(pair => pair.First <= pair.Second));
            // A file only the list of the last update knows is retired by the next one.
            byte[] next = Zip(Package("1.2.0"));
            Serve("v1.2.0", next);
            await updater.Install(await updater.Check(own));
            Check("the next update retires what the last one alone had", Read(folder, "new.dll") == null && Read(folder, "bak/new.dll") == "new only"
                && Read(folder, "bak/default.xex") == "app 1.1.0" && Read(folder, "bak/gone.dll") == null && Read(folder, "default.xex") == "app 1.2.0");

            // Nothing to offer.
            Serve("v1.0.1", zip);
            Check("the same version is not offered", await new Updater(folder).Check(own) == null);
            Serve("v1.0.0", zip);
            Check("an older version is not offered", await new Updater(folder).Check(own) == null);
            Serve("v1.1.0", zip, extra: ",\"prerelease\":true");
            Check("a pre-release is not offered", await new Updater(folder).Check(own) == null);
            Serve("nightly", zip);
            Check("a tag that is no version is not offered", await new Updater(folder).Check(own) == null);
            served.Remove("/latest.json");
            Check("no release at all is not a failure", await new Updater(folder).Check(own) == null);
            Serve("v1.1.0", zip, name: "Silta360-Silverdash-1.1.0.zip");
            Check("a release without the app's zip is refused", await Problem(() => new Updater(folder).Check(own)) == UpdateProblem.Release);
            Serve("v1.1.0", zip, sha: "");
            Check("a release without a SHA-256 is refused", await Problem(() => new Updater(folder).Check(own)) == UpdateProblem.Release);
            served["/latest.json"] = () => Encoding.UTF8.GetBytes("<html>sign in</html>");
            Check("an answer that is no release is refused", await Problem(() => new Updater(folder).Check(own)) == UpdateProblem.Release);
            File.WriteAllText(Path.Combine(folder, Updater.AddressFile), "http://127.0.0.1:1/latest.json");
            Check("no server is a network problem", await Problem(() => new Updater(folder).Check(own)) == UpdateProblem.Network);

            // Refusals: the folder stays as it was.
            async Task Refused(string name, UpdateProblem problem, byte[] bytes, string sha = null, long? size = null)
            {
                string at = Folder("refused", old);
                Serve("v1.1.0", bytes, sha, size);
                var one = new Updater(at);
                UpdateRelease found = await one.Check(own);
                UpdateProblem? got = await Problem(() => one.Install(found));
                bool same = Read(at, "default.xex") == "app 1.0.1" && Read(at, "silta360.xex") == "plugin 1.0.1" && Read(at, "gone.dll") == "old only"
                    && !Directory.Exists(Path.Combine(at, Updater.StageFolder)) && !File.Exists(Path.Combine(at, Updater.Journal)) && !Directory.Exists(Path.Combine(at, "bak"));
                Check(name, got == problem && same, $"{got}, folder as it was: {same}");
            }
            await Refused("a wrong SHA-256", UpdateProblem.Download, zip, sha: new string('a', 64));
            await Refused("a download shorter than the release says", UpdateProblem.Download, zip, sha: Sha(zip), size: zip.Length + 10);
            await Refused("a download longer than the release says", UpdateProblem.Download, zip, sha: Sha(zip), size: zip.Length - 10);
            await Refused("a zip with a path out of the folder", UpdateProblem.Package, Zip(Package("1.1.0", ("../evil.dll", "x"))));
            await Refused("a zip with a drive in a path", UpdateProblem.Package, Zip(Package("1.1.0", ("C:/evil.dll", "x"))));
            await Refused("a zip with a backslash path", UpdateProblem.Package, Zip(Package("1.1.0", ("..\\evil.dll", "x"))));
            await Refused("a zip that brings settings", UpdateProblem.Package, Zip(Package("1.1.0", ("silta360.ini", "auto=0"))));
            await Refused("a zip that writes into the staging folder", UpdateProblem.Package, Zip(Package("1.1.0", ("_update/x", "x"))));
            await Refused("a zip with too long a name", UpdateProblem.Package, Zip(Package("1.1.0", (new string('n', 43), "x"))));
            var other = Package("1.1.0");
            other.Remove("default.xex");
            await Refused("the other package's zip", UpdateProblem.Package, Zip(other));
            await Refused("a file that is no zip", UpdateProblem.Package, Encoding.UTF8.GetBytes("not a zip at all"));
            var many = Package("1.1.0");
            for (int i = 0; i < 400; i++)
                many["many/" + i] = "x";
            await Refused("a zip with too many files", UpdateProblem.Package, Zip(many));

            // A file that cannot be replaced: everything goes back.
            {
                string at = Folder("locked", old);
                Serve("v1.1.0", zip);
                var one = new Updater(at);
                UpdateRelease found = await one.Check(own);
                UpdateProblem? got;
                using (new FileStream(Path.Combine(at, "siltaload.dll"), FileMode.Open, FileAccess.Read, FileShare.None))
                    got = await Problem(() => one.Install(found));
                Check("a file that cannot be moved undoes the swap", got == UpdateProblem.Files && Read(at, "default.xex") == "app 1.0.1"
                    && Read(at, "lang/silta360.fi.txt") == "fi 1.0.1" && Read(at, "gone.dll") == "old only" && !File.Exists(Path.Combine(at, Updater.Journal))
                    && !Directory.Exists(Path.Combine(at, Updater.StageFolder)), got.ToString());
            }

            // The power going after every single rename, then the next start.
            var newer = Package("1.1.0", ("new.dll", "new only"));
            int renames = 0, cut = 0, gaps = 0;
            for (int stop = 0; ; stop++)
            {
                string at = Folder("cut", old);
                string unpacked = Path.Combine(at, Updater.StageFolder, "files");
                foreach (var file in newer)
                {
                    string to = Path.Combine(unpacked, file.Key.Replace('/', Path.DirectorySeparatorChar));
                    Directory.CreateDirectory(Path.GetDirectoryName(to));
                    File.WriteAllText(to, file.Value);
                }
                bool whole = false;
                try { Updater.Swap(at, newer.Keys.ToList(), stop); whole = true; }
                catch (Updater.PowerCut) { }
                // What starts next is one whole version or the other.
                string app = Read(at, "default.xex");
                bool startsWhole = app == "app 1.0.1" || (app == "app 1.1.0" && Read(at, "silta360.xex") == "plugin 1.1.0" && Read(at, "siltaload.dll") == "loader 1.1.0");
                // The one gap there is: between the old program's rename away and the new one's into its place there
                // is none to start. Everything else is in place by then, and the old one is whole in bak.
                if (app == null && !whole)
                {
                    gaps++;
                    startsWhole = Read(at, "bak/default.xex") == "app 1.0.1" && Read(at, "silta360.xex") == "plugin 1.1.0";
                }
                bool recovered = whole || Updater.Recover(at);
                bool good = startsWhole && recovered && newer.All(file => Read(at, file.Key) == file.Value) && Read(at, "gone.dll") == null
                    && Read(at, "bak/gone.dll") == "old only" && Read(at, "bak/default.xex") == "app 1.0.1" && Read(at, "silta360.ini") == "auto=1"
                    && !File.Exists(Path.Combine(at, Updater.Journal)) && !Directory.Exists(Path.Combine(at, Updater.StageFolder)) && !Updater.Recover(at);
                if (!good)
                    Check($"the power going after {stop} renames", false, $"starts whole: {startsWhole}, recovered: {recovered}, app: {Read(at, "default.xex")}");
                else
                    cut++;
                if (whole)
                {
                    renames = stop;
                    break;
                }
            }
            Check($"the power going after each of {renames} renames is recovered from", cut == renames + 1 && renames > 10);
            Check("only one of those leaves no program to start", gaps == 1, gaps.ToString());
            // A journal that was not written whole: nothing had moved.
            {
                string at = Folder("half", old);
                File.WriteAllText(Path.Combine(at, Updater.Journal), "+ default.xex\n");
                Directory.CreateDirectory(Path.Combine(at, Updater.StageFolder));
                Check("a journal cut short is dropped", !Updater.Recover(at) && !File.Exists(Path.Combine(at, Updater.Journal)) && Read(at, "default.xex") == "app 1.0.1");
            }

            // A console's app cannot move its own running program: that file waits, staged, for another program to
            // move it once the app has ended (update.xex), and the next start finishes.
            {
                string at = Folder("deferred", old);
                Serve("v1.1.0", zip);
                Updater.Deferred = new[] { "default.xex" };
                try
                {
                    var one = new Updater(at);
                    await one.Install(await one.Check(own), null);
                    string staged = Path.Combine(at, Updater.StageFolder, "files", "default.xex");
                    Check("the program file waits and the rest is in place", Updater.Pending(at) && File.Exists(staged)
                        && Read(at, "default.xex") == "app 1.0.1" && Read(at, "silta360.xex") == "plugin 1.1.0");
                    Check("a start before it is moved leaves it waiting", !Updater.Recover(at) && Updater.Pending(at) && File.Exists(staged)
                        && Read(at, "default.xex") == "app 1.0.1");
                    // What update.xex does.
                    Directory.CreateDirectory(Path.Combine(at, Updater.RetiredFolder));
                    File.Move(Path.Combine(at, "default.xex"), Path.Combine(at, Updater.RetiredFolder, "default.xex"));
                    File.Move(staged, Path.Combine(at, "default.xex"));
                    Check("the next start finishes it", Updater.Recover(at) && !Updater.Pending(at) && Read(at, "default.xex") == "app 1.1.0"
                        && !Directory.Exists(Path.Combine(at, Updater.StageFolder)) && File.Exists(Path.Combine(at, Updater.Installed))
                        && Read(Path.Combine(at, Updater.RetiredFolder), "default.xex") == "app 1.0.1");
                }
                finally { Updater.Deferred = Array.Empty<string>(); }
            }
        }
        finally
        {
            server.Stop();
            try { Directory.Delete(root, true); } catch (Exception) { }
        }
        Console.WriteLine(failed == 0 ? "PASS" : $"{failed} FAILED");
        return failed == 0 ? 0 : 1;
    }
}
