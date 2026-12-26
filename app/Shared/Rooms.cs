// The private rooms this console was last in, latest first, one name a line in a text file beside the app or in the
// dashboard plugin's folder. A room's name is its secret, as it is in the plugin's silta360.ini.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Silta360;

public sealed class Rooms
{
    public const int Most = 5;
    public const string FileName = "rooms.txt";

    readonly string file;
    readonly List<string> names = new();

    // Without a file they are kept only while the page is.
    public Rooms(string file = null)
    {
        this.file = file;
        try
        {
            if (file != null && File.Exists(file))
                names.AddRange(File.ReadAllLines(file).Where(name => name.Length > 0).Distinct().Take(Most));
        }
        catch (Exception) { }
    }

    public IReadOnlyList<string> Names => names;

    public void Add(string name)
    {
        if (names.Count > 0 && names[0] == name)
            return;
        names.Remove(name);
        names.Insert(0, name);
        if (names.Count > Most)
            names.RemoveRange(Most, names.Count - Most);
        try
        {
            if (file != null)
                File.WriteAllLines(file, names);
        }
        catch (Exception) { } // Remembered while the page is open all the same.
    }
}
