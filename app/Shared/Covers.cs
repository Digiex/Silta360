// Games' covers from x360db (github.com/xenia-manager/x360db), for the standalone app; in a dashboard the dashboard's
// own copies are used. A cover is fetched once and kept in the covers folder beside the app. Without one the page
// shows its ship, so nothing here is ever an error.
using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Threading.Tasks;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;

namespace Silta360;

public static class Covers
{
    const string Address = "https://xenia-manager.github.io/x360db/titles/{0:X8}/artwork/boxart.jpg";
    // As it is drawn; x360db's are twice that.
    public const int Width = 110;
    const int LargestBytes = 1 << 20;

    static readonly HttpClient http = new() { Timeout = TimeSpan.FromSeconds(20), MaxResponseContentBufferSize = LargestBytes };
    static readonly Dictionary<uint, Task<byte[]>> asked = new();
    // After a request that got no answer (no network, a wrong clock) none is made for a while.
    static long quietUntil;
    const int QuietMs = 120000;

    // Homebrew and system titles have no cover: they are not asked about.
    public static bool Has(uint titleId) => titleId != 0 && titleId >> 16 is not (0xFFFF or 0xFFFE or 0xC0DE);

    // Call on the UI thread; done is called there, and only when there is a cover.
    public static async void Get(uint titleId, Action<IImage> done)
    {
        if (!Has(titleId))
            return;
        if (!asked.TryGetValue(titleId, out Task<byte[]> reading))
            asked[titleId] = reading = Task.Run(() => Read(titleId));
        try
        {
            byte[] file = await reading;
            if (file == null)
            {
                asked.Remove(titleId);
                return;
            }
            if (file.Length == 0)
                return;
            Bitmap picture = await Task.Run(() => Bitmap.DecodeToWidth(new MemoryStream(file), Width, BitmapInterpolationMode.HighQuality));
            Dispatcher.UIThread.Post(() => done(picture));
        }
        catch (Exception) { }
    }

    // Null when it could not be asked for now, empty when there is none.
    static async Task<byte[]> Read(uint titleId)
    {
        string kept = Path.Combine(AppContext.BaseDirectory, "covers", $"{titleId:X8}.jpg");
        try
        {
            if (File.Exists(kept))
                return File.ReadAllBytes(kept);
        }
        catch (Exception) { }
        if (Environment.TickCount64 < quietUntil)
            return null;
        byte[] file;
        try
        {
            using HttpResponseMessage answer = await http.GetAsync(string.Format(Address, titleId));
            if (answer.StatusCode == HttpStatusCode.NotFound)
                return Array.Empty<byte>();
            answer.EnsureSuccessStatusCode();
            file = await answer.Content.ReadAsByteArrayAsync();
        }
        catch (Exception)
        {
            quietUntil = Environment.TickCount64 + QuietMs;
            return null;
        }
        if (file.Length < 4 || file[0] != 0xFF || file[1] != 0xD8)
            return Array.Empty<byte>();
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(kept));
            File.WriteAllBytes(kept, file);
        }
        catch (Exception) { }
        return file;
    }
}
