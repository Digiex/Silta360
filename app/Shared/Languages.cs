// Which language the page is in: the same choice the console plugin makes for its own texts (src/texts.c), so that
// the two agree. The one picked, "lang=CODE" in the plugin's silta360.ini; otherwise the console's.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;

namespace Silta360;

public static class Languages
{
    // The console's numbers for its languages and countries.
    static readonly string[] ConsoleLanguages =
    {
        "", "en", "ja", "de", "fr", "es", "it", "ko", "zh-hant", "pt", "zh-hans", "pl", "ru", "sv", "tr", "nb", "nl", "zh-hans",
    };
    static readonly string[] Countries =
    {
        "", "au", "at", "be", "br", "ca", "cl", "cn", "co", "cz", "dk", "fi", "fr", "de", "gr", "hk", "hu", "in", "ie", "it", "jp",
        "kr", "mx", "nl", "nz", "no", "pl", "pt", "sg", "sk", "za", "es", "se", "ch", "tw", "gb", "us", "ru", "", "tr", "ar", "sa",
        "il", "ae",
    };
    // Countries whose language comes before the console's: Sweden's and Norway's, and those whose language the console
    // has no menus in.
    static readonly Dictionary<uint, string> Own = new()
    {
        [32] = "sv", [25] = "nb", [10] = "da", [11] = "fi", [14] = "el", [16] = "hu", [29] = "sk", [9] = "cs",
    };
    const uint TraditionalChinese = 8, SimplifiedChinese = 17;

    // Picks the language and reads its texts, before the page is made. The folder has the plugin's settings and the
    // Strings.<code>.resources files.
    public static void Start(string folder)
    {
        uint language = 0, country = 0;
        bool console = false;
        try
        {
            (language, country) = (XGetLanguage(), XamGetLocale());
            console = true;
        }
        catch (Exception e) when (e is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException) { } // On a PC.
        foreach (string code in Candidates(Picked(folder), language, country, console))
        {
            if (code == Strings.BaseLanguage)
                break;
            // The console's message boxes have all of a Chinese's characters only when the console is set to it.
            if (console && (code == "zh-hant" && language != TraditionalChinese || code == "zh-hans" && language != SimplifiedChinese))
                continue;
            if (!File.Exists(Path.Combine(folder, Strings.FileOf(code))))
                continue;
            Strings.Use(code, folder);
            return;
        }
        Strings.Use(Strings.BaseLanguage, folder);
    }

    static string Picked(string folder)
    {
        try
        {
            string file = Path.Combine(folder, "silta360.ini");
            if (File.Exists(file))
                return File.ReadAllLines(file).LastOrDefault(line => line.StartsWith("lang="))?.Substring(5).Trim() ?? "";
        }
        catch (Exception) { }
        return "";
    }

    static IEnumerable<string> Candidates(string picked, uint language, uint country, bool console)
    {
        if (picked.Length > 0)
            return WithParent(picked);
        if (!console)
            return WithParent(OfWindows());
        var found = new List<string>();
        if (Own.TryGetValue(country, out string own))
            found.Add(own);
        string code = language < ConsoleLanguages.Length ? ConsoleLanguages[language] : "";
        string place = country < Countries.Length ? Countries[country] : "";
        if (code.Length > 0 && place.Length > 0 && !code.Contains('-'))
            found.Add(code + "-" + place);
        found.Add(code);
        return found.Where(one => one.Length > 0);
    }

    // A country's variant falls back on its language, except Chinese, whose two are different scripts.
    static IEnumerable<string> WithParent(string code)
    {
        yield return code;
        if (code.Contains('-') && !code.StartsWith("zh"))
            yield return code.Split('-')[0];
    }

    static string OfWindows()
    {
        string name = CultureInfo.CurrentUICulture.Name.ToLowerInvariant();
        if (name.StartsWith("zh"))
            return name.Contains("hant") || name.EndsWith("-tw") || name.EndsWith("-hk") || name.EndsWith("-mo") ? "zh-hant" : "zh-hans";
        return name.StartsWith("nn") || name.StartsWith("no") ? "nb" : name.Length > 0 ? name : Strings.BaseLanguage;
    }

    [DllImport("xam.xex", EntryPoint = "#973")]
    static extern uint XGetLanguage();
    [DllImport("xam.xex", EntryPoint = "#1193")]
    static extern uint XamGetLocale();
}
