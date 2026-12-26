// The Silverdash360 plugin: starts Silta360 when the dashboard starts, and adds its page to Apps and to Settings.
using System;
using System.Collections.Generic;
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
        string problem = null;
        try { problem = Silta.IsLoaded ? null : Silta.Load(PluginPath); }
        catch (Exception e) { problem = e.Message; }
        host.AddPage("main", args => PluginPageContent.Of(new SiltaView(PluginPath, (titleId, done) =>
            host.Picture("cover:" + titleId.ToString("X8"), () => MarketplaceArt.Image(titleId, MarketplaceArt.BoxArt), done))));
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
            return !state.Loaded ? "not running" : state.Room.Length > 0 ? "room " + state.Room
                : state.Automatic ? "automatic lobbies" : "no room";
        }
        catch (Exception e) { return e.Message; }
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
                Description = "System Link games over the internet. Choose a room and share its name, or turn on automatic lobbies.",
                Start = () => host.Navigate("main", null),
            };
        }
    }
}
