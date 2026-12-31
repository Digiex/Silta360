// What the page's part of updating does by itself (app/Shared/Updater.cs): versions, a release's notes cut to fit
// a message box, and the version the player chose to skip. The files' part is the kit's and has the kit's tests.
// Prints one line a test; exit code 1 when any failed.
using System;
using System.IO;
using Silta360;

static class Tests
{
    static int failed;

    static void Check(string name, bool ok, string detail = "")
    {
        Console.WriteLine((ok ? "ok    " : "FAIL  ") + name + (ok || detail.Length == 0 ? "" : ": " + detail));
        if (!ok)
            failed++;
    }

    static int Main()
    {
        Check("versions", Updater.ParseVersion("v1.2") == new Version(1, 2, 0, 0) && Updater.ParseVersion("1.2.3.4") == new Version(1, 2, 3, 4)
            && Updater.ParseVersion("v1.2.3-beta") == null && Updater.ParseVersion("") == null && Updater.ParseVersion("v1..2") == null
            && Updater.ParseVersion("v1.2.3.4.5") == null && Updater.Show(new Version(1, 2, 0, 0)) == "1.2.0" && Updater.Show(new Version(1, 2, 3, 4)) == "1.2.3.4");
        Check("a release's own version is not newer than itself", !(Updater.ParseVersion("v1.0.1") > new Version(1, 0, 1, 0)));

        string notes = Updater.PlainNotes("## What's new\r\n\r\n- **Faster** `joins`\n- Fixes\n\n## Downloads\n\n| File | SHA-256 |", 200);
        Check("notes lose their Markdown and the list of downloads", !notes.Contains('*') && !notes.Contains('`') && !notes.Contains("SHA-256")
            && notes.Contains("Faster joins") && notes.Contains("Fixes"), notes);
        string cut = Updater.PlainNotes(new string('a', 500), 100);
        Check("long notes are cut to fit", cut.Length == 100 && cut.EndsWith("..."), cut.Length.ToString());
        Check("no notes are no text", Updater.PlainNotes(null, 100) == "" && Updater.PlainNotes("x", 2) == "x");

        string folder = Path.Combine(Path.GetTempPath(), "silta-updater-test-" + Environment.ProcessId);
        Directory.CreateDirectory(folder);
        try
        {
            Check("nothing skipped at first", Updater.ReadSkipped(folder) == "");
            Updater.WriteSkipped(folder, "1.2.0");
            Check("the skipped version is kept", Updater.ReadSkipped(folder) == "1.2.0" && File.Exists(Path.Combine(folder, Updater.SkipFile)));
            Updater.WriteSkipped(Path.Combine(folder, "none"), "1.2.0");
            Check("a folder that cannot be written is no failure", Updater.ReadSkipped(Path.Combine(folder, "none")) == "");
        }
        finally
        {
            try { Directory.Delete(folder, true); } catch (Exception) { }
        }
        Console.WriteLine(failed == 0 ? "PASS" : $"{failed} FAILED");
        return failed == 0 ? 0 : 1;
    }
}
