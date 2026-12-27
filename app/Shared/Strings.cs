// The page's texts, in Silverdash360's way (its Core/Strings.cs): English is built into the assembly from
// app/Strings/Strings.resx, a translation is a Strings.<code>.resources file in the app's folder or the dashboard
// plugin's, and a text a translation lacks is shown in English. Which language: Languages.cs.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Resources;
using System.Text;

namespace Silta360;

public static class Strings
{
    public const string BaseLanguage = "en";
    static readonly Dictionary<string, string> english = ReadEnglish();
    static Dictionary<string, string> chosen;

    public static string Language { get; private set; } = BaseLanguage;

    // Shows the language from the folder its file is in. A country's variant has only what it says differently, over
    // its language's file; the two kinds of Chinese are not variants of one.
    public static void Use(string language, string folder)
    {
        Language = language;
        chosen = null;
        if (language == BaseLanguage)
            return;
        int dash = language.IndexOf('-');
        if (dash > 0 && !language.StartsWith("zh"))
            chosen = Read(Path.Combine(folder, FileOf(language.Substring(0, dash))));
        if (Read(Path.Combine(folder, FileOf(language))) is not { } own)
            return;
        chosen ??= new Dictionary<string, string>();
        foreach ((string key, string text) in own)
            chosen[key] = text;
    }

    public static string FileOf(string language) => "Strings." + language + ".resources";

    public static string Get(string key) => chosen != null && chosen.TryGetValue(key, out string text) || english.TryGetValue(key, out text) ? text : key;

    // With its {0}, {1}... filled in.
    public static string Format(string key, params object[] values)
    {
        try { return string.Format(CultureInfo.InvariantCulture, Get(key), values); }
        catch (FormatException) { return string.Format(CultureInfo.InvariantCulture, english[key], values); }
    }

    // A text for a count, its {0}: the key's .One, .Two, .Few, .Many or .Other, as the language has it.
    public static string Count(string key, long count)
    {
        bool translated = chosen != null && chosen.ContainsKey(key + ".Other");
        string form = key + "." + PluralForm(translated ? Language : BaseLanguage, count);
        return Format((translated ? chosen : english).ContainsKey(form) ? form : key + ".Other", count);
    }

    // For the console's own message boxes and keyboard: its fonts lack a few letters, shown as strings/font.subst says.
    public static string ForConsole(string text)
    {
        var shown = new StringBuilder(text);
        shown.Replace('\u0218', '\u015E').Replace('\u0219', '\u015F').Replace('\u021A', '\u0162').Replace('\u021B', '\u0163');
        shown.Replace('\u2011', '-').Replace('\u202F', '\u00A0').Replace("\u1E9E", "SS");
        shown.Replace("\u0132", "IJ").Replace("\u0133", "ij").Replace("\u013F", "L\u00B7").Replace("\u0140", "l\u00B7");
        return shown.ToString();
    }

    // Sentences after each other: with a space, but not after a full stop that has its own.
    public static string Sentences(params string[] parts)
    {
        var whole = new StringBuilder();
        foreach (string part in parts.Where(part => part.Length > 0))
        {
            if (whole.Length > 0 && whole[^1] is not ('\u3002' or '\n'))
                whole.Append(' ');
            whole.Append(part);
        }
        return whole.ToString();
    }

    // CLDR's rules, for whole numbers.
    static string PluralForm(string language, long n)
    {
        long ones = n % 10, tens = n % 100;
        bool few = ones is >= 2 and <= 4 && tens is < 12 or > 14, one = ones == 1 && tens != 11;
        switch (language == "pt-br" ? language : language.Split('-')[0])
        {
            case "ja" or "ko" or "zh" or "tr": return "Other";
            case "fr" or "pt-br": return n <= 1 ? "One" : "Other";
            case "is": return one ? "One" : "Other";
            case "ru": return one ? "One" : few ? "Few" : "Many";
            case "pl": return n == 1 ? "One" : few ? "Few" : "Many";
            case "hr" or "sr": return one ? "One" : few ? "Few" : "Other";
            case "cs" or "sk": return n == 1 ? "One" : n is >= 2 and <= 4 ? "Few" : "Other";
            case "sl": return tens == 1 ? "One" : tens == 2 ? "Two" : tens is 3 or 4 ? "Few" : "Other";
            case "ro": return n == 1 ? "One" : n == 0 || tens is >= 1 and <= 19 ? "Few" : "Other";
            default: return n == 1 ? "One" : "Other";
        }
    }

    static Dictionary<string, string> ReadEnglish()
    {
        using Stream stream = typeof(Strings).Assembly.GetManifestResourceStream("Silta360.Strings.resources");
        return ReadSet(stream);
    }

    static Dictionary<string, string> Read(string file)
    {
        try
        {
            // Read whole first: the resource reader takes a file a few bytes at a time, which is slow on the console.
            return File.Exists(file) ? ReadSet(new MemoryStream(File.ReadAllBytes(file))) : null;
        }
        catch (Exception) { return null; } // English then.
    }

    static Dictionary<string, string> ReadSet(Stream stream)
    {
        var texts = new Dictionary<string, string>();
        using var set = new ResourceSet(stream);
        foreach (DictionaryEntry entry in set)
            if (entry.Value is string text)
                texts[(string)entry.Key] = text;
        return texts;
    }
}

// A text in XAML: {local:Text Bridge.Leave}. Looked up when the page is made, after the language is known.
public sealed class TextExtension
{
    readonly string key;

    public TextExtension(string key) => this.key = key;

    public object ProvideValue(IServiceProvider services) => Strings.Get(key);
}
