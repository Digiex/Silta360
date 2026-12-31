// The Silverdash360 plugin: starts Silta360 when the dashboard starts, and adds its page to Apps and to Settings.
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading.Tasks;
using Silverdash360;
using Silverdash360.Lists;
using Silverdash360.Model;
using Silverdash360.Plugins;
using Silverdash360.Services;

[assembly: SilverdashPlugin("silta360", typeof(Silta360.Plugin), PluginHost.ApiVersion)]

namespace Silta360;

public sealed class Plugin : IPlugin
{
    // Where the console plugin is, from the dashboard's folder.
    const string PluginPath = @"Plugins\silta360\" + Silta.PluginFile;

    public void Start(PluginHost host)
    {
        kept = new Kept(host.Folder);
        kept.Restore();
        Languages.Start(host.Folder);
        string problem = null;
        try { problem = Silta.IsLoaded ? null : Silta.Load(PluginPath); }
        catch (Exception e) { problem = e.Message; }
        kept.Save();
        host.AddPage("main", args =>
        {
            kept.Save();
            return PluginPageContent.Of(new SiltaView(PluginPath, (titleId, done) =>
                host.Picture("cover:" + titleId.ToString("X8"), () => MarketplaceArt.Image(titleId, MarketplaceArt.BoxArt), done),
                new DashboardLauncher(), new Rooms(kept.Rooms)));
        });
        host.AddTitles(new Titles(host));
        host.AddMainSetting(() => new MenuEntry
        {
            Title = host.Name,
            Detail = problem ?? Summary(),
            Run = () => host.Navigate("main", null),
        });
    }

    public void Stop()
    {
        // The console plugin stays: it serves games, which run after the dashboard has ended.
        kept?.Save();
    }

    Kept kept;

    // The dashboard's store replaces this plugin's whole folder when it updates it, and the console plugin keeps
    // its settings there, beside its own file. So a copy of them is kept in a folder the store leaves alone, and put
    // back when the folder comes back without them. The saved rooms are kept only there.
    sealed class Kept
    {
        const string Settings = "silta360.ini";
        readonly string folder, safe;

        public Kept(string folder)
        {
            this.folder = folder;
            // Beside the dashboard's Plugins folder: Data\Plugins\silta360.
            string dashboard = Path.GetDirectoryName(Path.GetDirectoryName(folder.TrimEnd('\\', '/')));
            safe = Path.Combine(dashboard ?? folder, "Data", "Plugins", "silta360");
        }

        public string Rooms => Path.Combine(safe, Silta360.Rooms.FileName);

        // At the dashboard's start, before the console plugin is loaded and reads its settings.
        public void Restore()
        {
            try
            {
                Directory.CreateDirectory(safe);
                string old = Path.Combine(folder, Silta360.Rooms.FileName);
                if (File.Exists(old) && !File.Exists(Rooms))
                    File.Copy(old, Rooms);
                string settings = Path.Combine(folder, Settings), copy = Path.Combine(safe, Settings);
                if (File.Exists(settings))
                    return;
                if (Silta.IsLoaded)
                    // The loaded plugin has them in memory, newer than any copy: it writes its file at a request.
                    Silta.SetAutomatic(Silta.State().Automatic);
                else if (File.Exists(copy))
                    File.Copy(copy, settings);
            }
            catch (Exception) { }
        }

        public void Save()
        {
            try
            {
                string settings = Path.Combine(folder, Settings), copy = Path.Combine(safe, Settings);
                if (!File.Exists(settings))
                    return;
                byte[] now = File.ReadAllBytes(settings);
                if (File.Exists(copy) && now.AsSpan().SequenceEqual(File.ReadAllBytes(copy)))
                    return;
                Directory.CreateDirectory(safe);
                File.WriteAllBytes(copy, now);
            }
            catch (Exception) { }
        }
    }

    static string Summary()
    {
        try
        {
            SiltaState state = Silta.State();
            return !state.Loaded ? Strings.Get("Summary.NotRunning") : state.Room.Length > 0 ? Strings.Format("Summary.Room", state.Room)
                : Strings.Get(state.Automatic ? "Summary.Automatic" : "Summary.NoRoom");
        }
        catch (Exception e) { return e.Message; }
    }

    // The dashboard's library knows where the games are, and starts them.
    sealed class DashboardLauncher : Launcher
    {
        public override Task<Func<string>> Find(uint titleId)
        {
            Func<string> start = null;
            SystemService system = Silverdash360.Dashboard.Context.System;
            TitleEntry title = Silverdash360.Dashboard.Context.Library.Find(titleId);
            DiscService discs = Silverdash360.Dashboard.Context.Discs;
            if (discs != null && discs.Kind == Silverdash360.Services.Media.DiscKind.Game && discs.TitleId == titleId && discs.IsReady)
                start = () => system.Launch(discs.AsTitle(Silverdash360.Dashboard.Context.Library).Executable);
            else if (title is { Plugin: null, LaunchItem: { } package })
                start = () => system.Launch(package);
            else if (title is { Plugin: null, Executable: { } executable })
                start = () => system.Launch(executable);
            return Task.FromResult(start);
        }

        // The dashboard's store updates its plugins: its page for this one. A dashboard without it leaves the text.
        public override string OpenUpdate()
        {
            try
            {
                OpenStore();
                return null;
            }
            catch (Exception) { return base.OpenUpdate(); }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        static void OpenStore() => StorePages.OpenApp(Silverdash360.Dashboard.Context, "Digiex/Silta360");

        public override string Dashboard()
        {
            Silverdash360.Dashboard.Context.System.ExitToDashboard();
            return base.Dashboard();
        }
    }

    sealed class Titles : ITitleSource
    {
        readonly PluginHost host;

        public Titles(PluginHost host) => this.host = host;

        public IEnumerable<PluginTitle> List()
        {
            yield return new PluginTitle
            {
                Key = "silta360",
                Name = host.Name,
                Kind = TitleKind.App,
                Publisher = "Digiex",
                Description = Strings.Get("Summary.Description"),
                Start = () => host.Navigate("main", null),
            };
        }
    }
}
