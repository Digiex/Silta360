// What the page needs of an update, whoever does it (docs/UPDATER.md): the standalone app updates itself with the
// kit's updater (ConsoleLauncher), a dashboard's plugin is updated by the dashboard's store. Nothing of the kit here:
// this file is also compiled into the plugin, which runs on the kit its dashboard was built with.
using System;
using System.IO;
using System.Linq;
using System.Text;

namespace Silta360;

// What went wrong, for the page to say in the player's language.
public enum UpdateProblem
{
    Network,   // GitHub was not reached, or did not answer as expected
    Release,   // the answer is not a release this app can install
    Download,  // the download ended early or is not what the release says it is
    Package,   // the zip is not this app's package
    Space,     // the drive has no room
    Files,     // a file could not be written or moved
}

public sealed class UpdateException : Exception
{
    public UpdateProblem Problem { get; }

    public UpdateException(UpdateProblem problem, string detail, Exception inner = null) : base(detail, inner) => Problem = problem;
}

// A published release that is newer than this build. Source is the updater's own record of it.
public sealed record UpdateRelease(Version Version, string Notes, long ZipSize, object Source);

public static class Updater
{
    // The version the player chose not to be told of again, in a file of this name beside the app.
    public const string SkipFile = "update-skip.txt";

    public static string ReadSkipped(string folder)
    {
        try { return File.ReadAllText(Path.Combine(folder, SkipFile)).Trim(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return ""; }
    }

    public static void WriteSkipped(string folder, string version)
    {
        try { File.WriteAllText(Path.Combine(folder, SkipFile), version); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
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
}
