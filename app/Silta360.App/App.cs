// The standalone app: the configuration page alone, for consoles without a dashboard that hosts it. It ships with
// the plugin and starts it, so installing the app is all there is to do.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Adk360.Controls;
using Adk360.Platform;
using Avalonia;
using Avalonia.Media;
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
        Languages.Start(AppContext.BaseDirectory);
        if (!Fonts.CanShow(Strings.Language))
            Strings.Use(Strings.BaseLanguage, AppContext.BaseDirectory);
        return XboxApp.Run<App>(() =>
        {
            var view = new SiltaView(Silta.PluginFile, null, new ConsoleLauncher(), new Rooms(Path.Combine(AppContext.BaseDirectory, Rooms.FileName)));
            view.EnsureLoaded();
            Dispatcher.UIThread.Post(SplashScreen.Dismiss, DispatcherPriority.Background);
            return view;
        }, Fonts.Use);
    }

    // For adk360-preview, which asks for this: the fonts as the console gets them, in the language of the previews.
    static AppBuilder BuildAvaloniaApp()
    {
        Previews.UseLanguage();
        AppBuilder builder = AppBuilder.Configure<App>().WithInterFont().With(new FontManagerOptions { DefaultFamilyName = "fonts:Inter#Inter" });
        Fonts.Use(builder);
        return builder;
    }
}

// The kit's default font, Inter, has Latin, Greek and Cyrillic. In Chinese, Japanese or Korean the language's own font
// is added to it, from Fonts beside the app; in any other language none of those is read.
static class Fonts
{
    const string Folder = "Fonts", Collection = "Silta360";
    static readonly Dictionary<string, string> Suffixes = new() { ["ja"] = "JP", ["ko"] = "KR", ["zh-hans"] = "SC", ["zh-hant"] = "TC" };

    static string FileOf(string suffix) => $"NotoSans{suffix}-Avalonia.ttf";

    public static bool CanShow(string language) =>
        !Suffixes.TryGetValue(language, out string suffix) || File.Exists(Path.Combine(AppContext.BaseDirectory, Folder, FileOf(suffix)));

    public static void Use(AppBuilder builder)
    {
        if (!Suffixes.TryGetValue(Strings.Language, out string suffix))
            return;
        string family = "Noto Sans " + suffix;
        // Every font in the folder is one read when it is needed, so the other languages' are not read at all.
        Dictionary<string, string> later = Suffixes.Values.ToDictionary(other => "Noto Sans " + other, FileOf);
        builder.ConfigureFonts(fonts => fonts.AddFontCollection(new AppFonts(Collection, Folder, later)))
            .With(new FontManagerOptions
            {
                DefaultFamilyName = "fonts:Inter#Inter",
                FontFallbacks = new[] { new FontFallback { FontFamily = new FontFamily($"fonts:{Collection}#{family}") } },
            });
        AppFonts.Preload(family);
    }
}
