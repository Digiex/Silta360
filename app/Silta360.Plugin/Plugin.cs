// The Silverdash360 plugin: starts Silta360 when the dashboard starts, and adds its page to Apps and to Settings.
using System;
using System.Collections.Generic;
using System.IO;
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
        Languages.Start(host.Folder);
        string problem = null;
        try { problem = Silta.IsLoaded ? null : Silta.Load(PluginPath); }
        catch (Exception e) { problem = e.Message; }
        host.AddPage("main", args => PluginPageContent.Of(new SiltaView(PluginPath, (titleId, done) =>
            host.Picture("cover:" + titleId.ToString("X8"), () => MarketplaceArt.Image(titleId, MarketplaceArt.BoxArt), done),
            new DashboardLauncher(), new Rooms(Path.Combine(host.Folder, Rooms.FileName)))));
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
