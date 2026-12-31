// The standalone app: the configuration page alone, for consoles without a dashboard that hosts it. It ships with
// the plugin and starts it, so installing the app is all there is to do.
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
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
        SplashScreen.FadeOutMs = 700;
        SplashScreen.Hold(maxSeconds: 60);
        // What became of an update: the console may be restarting for it.
        if (!ConsoleLauncher.StartUpdate())
            return 0;
        Languages.CanShow = Fonts.CanShow;
        Languages.Start(AppContext.BaseDirectory);
        return XboxApp.Run<App>(() =>
        {
            var view = new SiltaView(Silta.PluginFile, null, new ConsoleLauncher(), new Rooms(Path.Combine(AppContext.BaseDirectory, Rooms.FileName)));
            view.EnsureLoaded();
            // The splash stays until the page shows the plugin's own state, and fades over it then.
            view.Shown += () => Dispatcher.UIThread.Post(SplashScreen.Dismiss, DispatcherPriority.Background);
            // An update that was cut short, or a version that is new to this folder: the app may start again for it.
            XboxApp.FirstPresented += () => Task.Run(() =>
            {
                if (ConsoleLauncher.SettleIn())
                    Dispatcher.UIThread.Post(AppUpdater.Restart);
            });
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

// The kit's default font, Inter, has Latin, Greek and Cyrillic. The Chinese, Japanese and Korean ones are added to it from
// Fonts beside the app, each read when a text first needs it: in those languages, and in the list of languages.
static class Fonts
{
    const string Folder = "Fonts", Collection = "Silta360";
    // Punctuation, full-width forms and Chinese characters, which each of the four has, drawn its own language's way.
    const string Shared = "U+3000-303F, U+3400-4DBF, U+4E00-9FFF, U+F900-FAFF, U+FF00-FFEF";
    static readonly (string Language, string Suffix, string Characters)[] All =
    {
        ("ja", "JP", "U+3040-30FF, U+31F0-31FF, " + Shared), ("ko", "KR", "U+1100-11FF, U+3130-318F, U+AC00-D7AF, " + Shared),
        ("zh-hans", "SC", Shared), ("zh-hant", "TC", Shared),
    };

    static string FileOf(string suffix) => $"NotoSans{suffix}-Avalonia.ttf";
    static string FamilyOf(string suffix) => "Noto Sans " + suffix;
    static bool IsThere(string suffix) => File.Exists(Path.Combine(AppContext.BaseDirectory, Folder, FileOf(suffix)));

    public static bool CanShow(string language) => All.All(font => font.Language != language || IsThere(font.Suffix));

    public static void Use(AppBuilder builder)
    {
        // The shown language's own first. After another is picked that takes a restart, and until then the few characters
        // the languages draw differently are the first one's.
        var fonts = All.Where(font => IsThere(font.Suffix)).OrderBy(font => font.Language == Strings.Language ? 0 : 1).ToArray();
        if (fonts.Length == 0)
            return;
        Dictionary<string, string> later = fonts.ToDictionary(font => FamilyOf(font.Suffix), font => FileOf(font.Suffix));
        builder.ConfigureFonts(manager => manager.AddFontCollection(new AppFonts(Collection, Folder, later)))
            .With(new FontManagerOptions
            {
                DefaultFamilyName = "fonts:Inter#Inter",
                FontFallbacks = new Fallbacks(() => fonts.Select(font => new FontFallback
                {
                    FontFamily = new FontFamily($"fonts:{Collection}#{FamilyOf(font.Suffix)}"),
                    UnicodeRange = UnicodeRange.Parse(font.Characters),
                }).ToArray()),
            });
        if (fonts[0].Language == Strings.Language)
            AppFonts.Preload(FamilyOf(fonts[0].Suffix));
    }

    // Made when a character first needs one: making font families holds the start up.
    sealed class Fallbacks : IReadOnlyList<FontFallback>
    {
        readonly Lazy<FontFallback[]> made;

        public Fallbacks(Func<FontFallback[]> make) => made = new(make);

        public FontFallback this[int index] => made.Value[index];
        public int Count => made.Value.Length;
        public IEnumerator<FontFallback> GetEnumerator() => ((IEnumerable<FontFallback>)made.Value).GetEnumerator();
        IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
    }
}
