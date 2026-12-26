// The standalone app: the configuration page alone, for consoles without a dashboard that hosts it. It ships with
// the plugin and starts it, so installing the app is all there is to do.
using System;
using System.IO;
using Adk360.Controls;
using Adk360.Platform;
using Avalonia;
using Avalonia.Threading;

namespace Silta360;

public class App : Application
{
    public override void Initialize() => Styles.Add(new XboxTheme());
}

public static class Program
{
    public static int Main(string[] args)
    {
        SplashScreen.Hold(maxSeconds: 60);
        return XboxApp.Run<App>(() =>
        {
            var view = new SiltaView(Silta.PluginFile, null, new ConsoleLauncher(), new Rooms(Path.Combine(AppContext.BaseDirectory, Rooms.FileName)));
            view.EnsureLoaded();
            Dispatcher.UIThread.Post(SplashScreen.Dismiss, DispatcherPriority.Background);
            return view;
        });
    }
}
