// The picture behind the page: a cable bridge at night that runs away into the distance, one pylon a player. The still
// parts (BridgeScene, BridgeRib) are many small shapes, so the page keeps them as bitmaps (BitmapCache) and only the
// lights (PylonLight, DeckLight) are drawn over them.
using System;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;

namespace Silta360;

// The haze's colour says what the page is about.
public enum Haze { Lobby, Private, Settings, Idle, Off }

// Where things are on the 1280 by 720 picture, by how far to the right they are: the far end is on the right.
public static class Bridge
{
    public const int LeastPylons = 5;
    public static readonly Color Light = Color.Parse("#A8F02A");
    public static readonly Color Slit = Color.Parse("#E4FFB0");

    // Size at x, 1 at the nearest pylon.
    public static double Scale(double x) => Math.Exp(-(x - 150) * .00107);
    public static double Deck(double x) => 384 - 60 * Scale(x);
    public static double Tower(double x) => Deck(x) - 178 * Scale(x);

    // The pylons' places: the more there are, the closer they stand.
    public static double[] Pylons(int count)
    {
        if (count <= LeastPylons)
            return new double[] { 150, 420, 650, 850, 1030 };
        const double shrink = .9, width = 900;
        var at = new double[count];
        double step = width * (1 - shrink) / (1 - Math.Pow(shrink, count - 1));
        at[0] = 150;
        for (int i = 1; i < count; i++, step *= shrink)
            at[i] = Math.Round(at[i - 1] + step);
        return at;
    }

    internal static IBrush Fill(Color color, double opacity = 1) => new SolidColorBrush(color, opacity).ToImmutable();
    internal static IBrush Fill(string color, double opacity = 1) => Fill(Color.Parse(color), opacity);

    internal static IBrush Down(Color top, Color bottom) => new LinearGradientBrush
    {
        StartPoint = new RelativePoint(0, 0, RelativeUnit.Relative),
        EndPoint = new RelativePoint(0, 1, RelativeUnit.Relative),
        GradientStops = { new GradientStop(top, 0), new GradientStop(bottom, 1) },
    }.ToImmutable();
    internal static IBrush Down(string top, string bottom) => Down(Color.Parse(top), Color.Parse(bottom));

    // A shape of straight sides, its corners as x, y, x, y...
    internal static void Shape(DrawingContext to, IBrush fill, params double[] at) => to.DrawGeometry(fill, null, Path(true, at));

    internal static void Line(DrawingContext to, IBrush brush, double width, params double[] at) =>
        to.DrawGeometry(null, new Pen(brush, width), Path(false, at));

    static StreamGeometry Path(bool closed, double[] at)
    {
        var path = new StreamGeometry();
        using (StreamGeometryContext draw = path.Open())
        {
            draw.BeginFigure(new Point(at[0], at[1]), closed);
            for (int i = 2; i < at.Length; i += 2)
                draw.LineTo(new Point(at[i], at[i + 1]));
            draw.EndFigure(closed);
        }
        return path;
    }
}

// The bridge with every light out, the sky and the water.
public sealed class BridgeScene : Control
{
    // Sky at the top and above the water, water near the horizon and at the bottom, far hills, near hills, glow.
    static readonly string[][] Colours =
    {
        new[] { "#030704", "#1F4A12", "#1A2E16", "#030503", "#16330F", "#0A1A08", "#CFFF7A" },
        new[] { "#080402", "#5A2A08", "#33200F", "#050302", "#3E1D07", "#1E0E04", "#FFC27A" },
        new[] { "#02060B", "#123F63", "#152A3A", "#020406", "#0F3049", "#07192A", "#A6DCFF" },
        new[] { "#050707", "#2F423E", "#202B29", "#030404", "#22312E", "#111A18", "#DDEDE6" },
        new[] { "#060606", "#2B2E2C", "#1C1E1D", "#030303", "#202321", "#111312", "#8E9691" },
    };

    public static readonly StyledProperty<Haze> HazeProperty = AvaloniaProperty.Register<BridgeScene, Haze>(nameof(Haze));
    public static readonly StyledProperty<int> PylonsProperty = AvaloniaProperty.Register<BridgeScene, int>(nameof(Pylons), Bridge.LeastPylons);

    static BridgeScene() => AffectsRender<BridgeScene>(HazeProperty, PylonsProperty);

    public Haze Haze { get => GetValue(HazeProperty); set => SetValue(HazeProperty, value); }
    public int Pylons { get => GetValue(PylonsProperty); set => SetValue(PylonsProperty, value); }

    // The gap in the deck while Silta360 isn't running.
    const double GapFrom = 530, GapTo = 770;

    public override void Render(DrawingContext to)
    {
        string[] colour = Colours[(int)Haze];
        Color glow = Color.Parse(colour[6]);
        bool broken = Haze == Haze.Off;
        double[] pylons = Bridge.Pylons(Pylons);

        to.FillRectangle(Bridge.Down(colour[0], colour[1]), new Rect(0, 0, 1280, 388));
        // Stars, none behind the heading.
        var random = new Random(3);
        for (int i = 0; i < 70; i++)
        {
            double x = random.Next(60, 1220), y = random.Next(6, 250), opacity = .2 + random.Next(3) * .18;
            if (y >= 150 || (x > 900 && x < 1050))
                to.FillRectangle(Bridge.Fill(Colors.White, opacity), new Rect(x, y, 2, 2));
        }
        // The glow on the horizon and its rings.
        if (!broken)
            for (int i = 0; i < 9; i++)
            {
                double r = 250 - i * 25;
                to.DrawEllipse(Bridge.Fill(glow, .045), null, new Point(1010, 380), r * 1.5, r * .8);
            }
        foreach (var (r, width, opacity) in new[] { (168.0, 2.0, .32), (226, 1.5, .2), (300, 1.5, .13) })
            foreach (double from in new[] { 182.0, 274 })
                Arc(to, Bridge.Fill(glow, opacity), width, new Point(1010, 384), r, from, from + 84);
        Hills(to, 21, 388, 34, 84, 74, colour[4]);
        to.FillRectangle(Bridge.Down(Color.FromArgb(0, glow.R, glow.G, glow.B), Color.FromArgb(66, glow.R, glow.G, glow.B)), new Rect(0, 318, 1280, 70));
        Hills(to, 8, 390, 6, 34, 46, colour[5]);
        Water(to, colour, glow, broken);

        // Far to near, so that nearer parts cover farther ones.
        IBrush cable = Bridge.Fill("#DCE8DC", .34);
        for (int i = pylons.Length - 1; i >= 0; i--)
        {
            double x = pylons[i], k = Bridge.Scale(x);
            if (broken && x > GapFrom && x < GapTo)
                continue;
            // Cables reach half way to the next pylon at most.
            double reach = Math.Min(13.5 * (k * .9 + .1), (i + 1 < pylons.Length ? pylons[i + 1] - x : 200) / 18);
            for (int side = -1; side <= 1; side += 2)
                for (int j = 1; j < 10; j++)
                {
                    double end = x + side * j * reach * (side > 0 ? 1 : 1.12);
                    if (!broken || end < GapFrom - 6 || end > GapTo + 6)
                        to.DrawLine(new Pen(cable, .7 + .5 * k), new Point(x, Bridge.Tower(x) + (10 + j * 3.2) * k), new Point(end, Bridge.Deck(end)));
                }
        }
        Deck(to, broken);
        for (int i = pylons.Length - 1; i >= 0; i--)
            if (!broken || pylons[i] <= GapFrom || pylons[i] >= GapTo)
                Pylon(to, pylons[i]);
        if (broken)
            Break(to);
    }

    static void Arc(DrawingContext to, IBrush brush, double width, Point centre, double r, double from, double until)
    {
        Point At(double degrees) => new(centre.X + r * Math.Cos(degrees * Math.PI / 180), centre.Y + r * Math.Sin(degrees * Math.PI / 180));
        var path = new StreamGeometry();
        using (StreamGeometryContext draw = path.Open())
        {
            draw.BeginFigure(At(from), false);
            draw.ArcTo(At(until), new Size(r, r), 0, false, SweepDirection.Clockwise);
            draw.EndFigure(false);
        }
        to.DrawGeometry(null, new Pen(brush, width), path);
    }

    static void Hills(DrawingContext to, int seed, double foot, int low, int high, int step, string colour)
    {
        var random = new Random(seed);
        var at = new System.Collections.Generic.List<double> { -30, foot };
        for (int x = -30; x < 1330; x += random.Next(step / 2, step))
            at.AddRange(new double[] { x, foot - random.Next(low, high) });
        at.AddRange(new double[] { 1330, foot });
        Bridge.Shape(to, Bridge.Fill(colour), at.ToArray());
    }

    static void Water(DrawingContext to, string[] colour, Color glow, bool broken)
    {
        to.FillRectangle(Bridge.Down(colour[2], colour[3]), new Rect(0, 386, 1280, 334));
        to.FillRectangle(Bridge.Fill(glow, .45), new Rect(0, 385, 1280, 1.5));
        var random = new Random(5);
        double Between(double low, double high) => low + random.NextDouble() * (high - low);
        for (int i = 0; i < 22 && !broken; i++)
            to.FillRectangle(Bridge.Fill(glow, .34 - i * .013), new Rect(1010 - (150 - i * 5) * Between(.4, 1), 389 + i * i * .22 + i * 1.4,
                (230 - i * 8) * Between(.5, 1), 1.2 + i * .06));
        for (int i = 0; i < 46; i++)
        {
            double y = 394 + Math.Pow(i / 46.0, 1.6) * 320;
            to.FillRectangle(Bridge.Fill(Colors.White, .055), new Rect(random.Next(-20, 1220), y, 20 + (y - 390) * .7 * Between(.4, 1), 1.4));
        }
    }

    static void Deck(DrawingContext to, bool broken)
    {
        const int step = 16;
        IBrush under = Bridge.Fill("#060906"), side = Bridge.Fill("#29322A"), edge = Bridge.Fill("#7C897E"), seam = Bridge.Fill("#4C584E"),
            road = Bridge.Fill("#3E493F"), joint = Bridge.Fill("#0B0F0B"), post = Bridge.Fill("#8D9A8F", .8);
        foreach (var (from, until) in broken ? new[] { (-32.0, GapFrom), (GapTo, 1296) } : new[] { (-32.0, 1296.0) })
        {
            DeckBand(to, under, from, until, 20, 31);
            DeckBand(to, side, from, until, 3, 20);
            DeckBand(to, edge, from, until, 3, 7);
            DeckBand(to, seam, from, until, 15, 16.5);
            DeckBand(to, road, from, until, -1.5, 2.4);
            for (double x = from; x < until - 8; x += step)
            {
                double y = Bridge.Deck(x), k = Bridge.Scale(x);
                to.FillRectangle(joint, new Rect(x, y + 7 * k, 1, 13 * k));
                to.FillRectangle(post, new Rect(x + 7, y - 7 * k, 1.2, 6 * k));
            }
        }
    }

    // A strip along the deck, from one height to another below the road's line, both at the nearest pylon's scale.
    internal static void DeckBand(DrawingContext to, IBrush fill, double from, double until, double above, double below)
    {
        const int step = 32;
        int pieces = Math.Max(1, (int)Math.Ceiling((until - from) / step));
        var at = new double[(pieces + 1) * 4];
        for (int i = 0; i <= pieces; i++)
        {
            double x = from + (until - from) * i / pieces, y = Bridge.Deck(x), k = Bridge.Scale(x);
            at[i * 2] = at[at.Length - 2 - i * 2] = x;
            at[i * 2 + 1] = y + above * k;
            at[at.Length - 1 - i * 2] = y + below * k;
        }
        Bridge.Shape(to, fill, at);
    }

    static void Pylon(DrawingContext to, double x)
    {
        double k = Bridge.Scale(x), top = Bridge.Tower(x), deck = Bridge.Deck(x), foot = deck + 24 * k, water = 386 + 44 * k, w = 9 * k;
        Bridge.Shape(to, Bridge.Fill("#3B463D"), x - w * 1.5, foot, x, foot, x, water, x - w * 2, water);
        Bridge.Shape(to, Bridge.Fill("#101510"), x, foot, x + w * 1.5, foot, x + w * 2, water, x, water);
        to.FillRectangle(Bridge.Fill("#0A0E0A"), new Rect(x - w * 2.8, water - 1, w * 5.6, 4 * k));
        // The blade: a light and a dark face, and a slit between them for the light.
        Bridge.Shape(to, Bridge.Down("#A9B6AB", "#46524A"), x - w * .55, top, x, top - 7 * k, x, foot, x - w * 1.5, foot);
        Bridge.Shape(to, Bridge.Fill("#161C17"), x, top - 7 * k, x + w * .55, top, x + w * 1.5, foot, x, foot);
        to.FillRectangle(Bridge.Fill("#050805"), new Rect(x - 2.2 * k, top + 8 * k, 4.4 * k, deck - top - 14 * k));
    }

    static void Break(DrawingContext to)
    {
        foreach (var (x, d) in new[] { (GapFrom - 2, 1), (GapTo + 6, -1) })
        {
            double y = Bridge.Deck(x), k = Bridge.Scale(x);
            Bridge.Shape(to, Bridge.Fill("#29322A"), x - 8 * d, y, x + 16 * d, y + 2, x + 7 * d, y + 7 * k, x + 20 * d, y + 12 * k,
                x + 4 * d, y + 18 * k, x + 10 * d, y + 26 * k, x - 8 * d, y + 31 * k);
            foreach (var (u, v, n) in new[] { (14, 46, 0), (6, 30, 1), (20, 22, 2) })
                Bridge.Line(to, Bridge.Fill("#77837A"), 1.4, x + u * .3 * d, y + 4 + n * 4, x + u * .9 * d, y + 2 + v * .5, x + u * d, y + v);
        }
        Bridge.Shape(to, Bridge.Fill("#1E251F"), 590, 398, 648, 386, 655, 391, 602, 404);
        Bridge.Shape(to, Bridge.Fill("#171C18"), 668, 392, 712, 382, 720, 388, 676, 398);
        Bridge.Shape(to, Bridge.Fill("#29322A"), 634, 402, 650, 372, 656, 374, 648, 402);
    }
}

// The metal at the picture's left edge, with a strip in the haze's colour; mirrored for the right one.
public sealed class BridgeRib : Control
{
    static readonly (string Top, string Bottom)[] Strips =
        { ("#A8F02A", "#2E5F0A"), ("#FFA338", "#7A3604"), ("#5CC0FF", "#134A73"), ("#A9BDB4", "#42514A"), ("#555D57", "#272C28") };

    public static readonly StyledProperty<Haze> HazeProperty = AvaloniaProperty.Register<BridgeRib, Haze>(nameof(Haze));
    static BridgeRib() => AffectsRender<BridgeRib>(HazeProperty);
    public Haze Haze { get => GetValue(HazeProperty); set => SetValue(HazeProperty, value); }

    public override void Render(DrawingContext to)
    {
        void Plate(double x, IBrush fill)
        {
            var path = new StreamGeometry();
            using (StreamGeometryContext draw = path.Open())
            {
                draw.BeginFigure(new Point(-10, 0), true);
                draw.LineTo(new Point(x, 0));
                draw.QuadraticBezierTo(new Point(x + 30, 360), new Point(x, 720));
                draw.LineTo(new Point(-10, 720));
                draw.EndFigure(true);
            }
            to.DrawGeometry(fill, null, path);
        }
        Plate(43, Bridge.Fill(Colors.Black, .55));
        Plate(37, Bridge.Fill("#77827A"));
        Plate(35.5, Bridge.Down("#3A423C", "#0B0E0B"));
        var strip = new StreamGeometry();
        using (StreamGeometryContext draw = strip.Open())
        {
            draw.BeginFigure(new Point(33, 190), true);
            draw.QuadraticBezierTo(new Point(46, 350), new Point(35, 520));
            draw.LineTo(new Point(31, 500));
            draw.QuadraticBezierTo(new Point(41, 350), new Point(29, 200));
            draw.EndFigure(true);
        }
        to.DrawGeometry(Bridge.Down(Strips[(int)Haze].Top, Strips[(int)Haze].Bottom), null, strip);
        Plate(15, Bridge.Fill("#59635C"));
        Plate(13.8, Bridge.Fill("#121612"));
        Plate(-6, Bridge.Fill("#3D453F"));
        Plate(-7, Bridge.Fill("#0A0D0A"));
    }
}

// The light in one pylon's slit, drawn about the pylon's place: all of it for a connected player, the foot of it for
// one being connected.
public sealed class PylonLight : Control
{
    public static readonly StyledProperty<double> XProperty = AvaloniaProperty.Register<PylonLight, double>(nameof(X), 150);
    public static readonly StyledProperty<bool> FullProperty = AvaloniaProperty.Register<PylonLight, bool>(nameof(Full));
    static PylonLight() => AffectsRender<PylonLight>(XProperty, FullProperty);
    public double X { get => GetValue(XProperty); set => SetValue(XProperty, value); }
    public bool Full { get => GetValue(FullProperty); set => SetValue(FullProperty, value); }

    public override void Render(DrawingContext to)
    {
        double k = Bridge.Scale(X), deck = Bridge.Deck(X), water = 386 + 44 * k;
        double height = (deck - Bridge.Tower(X) - 14 * k) * (Full ? 1 : .3), y = deck - 6 * k - height;
        foreach (var (m, opacity) in new[] { (15, .07), (9, .12), (5, .2) })
            to.FillRectangle(Bridge.Fill(Bridge.Light, opacity), new Rect(-m * k, y - m * .4 * k, 2 * m * k, height + m * .8 * k));
        to.FillRectangle(Bridge.Fill(Bridge.Slit), new Rect(-1.9 * k, y, 3.8 * k, height));
        for (int i = 0; i < 9 && Full; i++)
        {
            double half = (13 - i * .9) * k * (i % 2 == 1 ? 1 : .6);
            to.FillRectangle(Bridge.Fill(Bridge.Light, .42 - i * .042), new Rect(-half, water + 5 * k + i * 8 * k, 2 * half, 3 * k));
        }
    }
}

// The lit part of the deck, from the first pylon to the last connected player's.
public sealed class DeckLight : Control
{
    public static readonly StyledProperty<double> UntilProperty = AvaloniaProperty.Register<DeckLight, double>(nameof(Until));
    static DeckLight() => AffectsRender<DeckLight>(UntilProperty);
    public double Until { get => GetValue(UntilProperty); set => SetValue(UntilProperty, value); }

    public override void Render(DrawingContext to)
    {
        const double from = 150;
        if (Until <= from)
            return;
        // Not across the pylons themselves: the near one stands in front of the deck.
        BridgeScene.DeckBand(to, Bridge.Fill(Bridge.Light, .16), from + 14, Until, 7, 15);
        BridgeScene.DeckBand(to, Bridge.Fill(Bridge.Light), from + 14, Until, -1.5, 2.4);
    }
}

// How many relays are up, as signal bars.
public sealed class RelayBars : Control
{
    public static readonly StyledProperty<int> UpProperty = AvaloniaProperty.Register<RelayBars, int>(nameof(Up));
    public static readonly StyledProperty<int> CountProperty = AvaloniaProperty.Register<RelayBars, int>(nameof(Count), 3);
    static RelayBars() => AffectsRender<RelayBars>(UpProperty, CountProperty);
    public int Up { get => GetValue(UpProperty); set => SetValue(UpProperty, value); }
    public int Count { get => GetValue(CountProperty); set => SetValue(CountProperty, value); }

    public override void Render(DrawingContext to)
    {
        for (int n = 0; n < Count; n++)
        {
            double x = Bounds.Width - (Count - n) * 28, height = 12 + n * 8, bottom = Bounds.Height;
            Bridge.Shape(to, n < Up ? Bridge.Fill(Bridge.Light) : Bridge.Fill("#3B443C"),
                x + height * .25, bottom - height, x + 20 + height * .25, bottom - height, x + 20, bottom, x, bottom);
        }
    }
}

// Stands in for a game's cover until there is one: one of three ships, by the title.
public sealed class Ship : Control
{
    public static readonly StyledProperty<int> KindProperty = AvaloniaProperty.Register<Ship, int>(nameof(Kind));
    public static readonly StyledProperty<bool> LiveProperty = AvaloniaProperty.Register<Ship, bool>(nameof(Live));
    // Only the outline, for the ship that isn't there yet.
    public static readonly StyledProperty<bool> GhostProperty = AvaloniaProperty.Register<Ship, bool>(nameof(Ghost));
    static Ship() => AffectsRender<Ship>(KindProperty, LiveProperty, GhostProperty);
    public int Kind { get => GetValue(KindProperty); set => SetValue(KindProperty, value); }
    public bool Live { get => GetValue(LiveProperty); set => SetValue(LiveProperty, value); }
    public bool Ghost { get => GetValue(GhostProperty); set => SetValue(GhostProperty, value); }

    static readonly double[][] Hulls =
    {
        new double[] { 4, 63, 14, 84, 218, 84, 256, 52, 172, 60 },
        new double[] { 2, 56, 12, 84, 232, 84, 256, 46, 232, 57 },
        new double[] { 0, 64, 16, 84, 206, 84, 256, 56, 130, 62 },
    };
    static readonly double[][] Rails =
    {
        new double[] { 4, 63, 172, 60, 256, 52, 247, 60, 172, 67, 7, 69 },
        new double[] { 2, 56, 232, 57, 256, 46, 250, 56, 230, 64, 5, 64 },
        new double[] { 0, 64, 130, 62, 256, 56, 246, 64, 130, 69, 4, 71 },
    };
    static readonly string[] Stripes = { "#E8782A", "#4AA6E8", "#9C78E0" };

    public override void Render(DrawingContext to)
    {
        if (Ghost)
        {
            var dashes = new Pen(Bridge.Fill("#C6D6CF"), 2, new DashStyle(new double[] { 3.5, 3 }, 0));
            void Outline(params double[] at)
            {
                for (int i = 0; i + 3 < at.Length; i += 2)
                    to.DrawLine(dashes, new Point(at[i], at[i + 1]), new Point(at[i + 2], at[i + 3]));
            }
            Outline(4, 63, 14, 84, 218, 84, 256, 52, 172, 60, 4, 63);
            Outline(36, 62, 54, 43, 62, 43, 76, 29, 112, 27, 138, 41, 172, 60);
            Outline(84, 28, 90, 6, 96, 28);
            to.FillRectangle(Bridge.Fill(Colors.White, .4), new Rect(0, 86, 256, 1.5));
            return;
        }
        int kind = Math.Abs(Kind) % 3;
        IBrush hull = Live ? Bridge.Down("#5D6A60", "#161C17") : Bridge.Down("#353E37", "#131814"), house = Bridge.Down("#9BA99D", "#4A564C"),
            window = Bridge.Fill(Live ? "#F1FFD0" : "#2C352E"), rail = Bridge.Fill(Live ? "#DDE8DC" : "#77827A"), back = Bridge.Fill(Live ? "#3C473E" : "#2B332D"),
            dark = Bridge.Fill("#070A07"), stripe = Bridge.Fill(Live ? Stripes[kind] : "#4B564D");
        if (kind == 0)
        {
            Bridge.Shape(to, house, 36, 62, 54, 43, 122, 39, 172, 60);
            Bridge.Shape(to, back, 62, 43, 76, 29, 112, 27, 138, 41);
            Bridge.Line(to, rail, 1.3, 36, 62, 54, 43, 62, 43, 76, 29, 112, 27, 138, 41, 172, 60);
            Bridge.Shape(to, dark, 58, 50, 122, 46, 142, 54, 54, 57);
            for (int x = 64; x < 132; x += 11)
                Bridge.Shape(to, window, x, 50, x + 7, 49.6, x + 8, 54, x - 1, 54.4);
            Bridge.Shape(to, Live ? window : dark, 80, 33, 110, 31.5, 120, 37, 77, 38);
            Bridge.Line(to, rail, 1.3, 96, 28, 90, 6, 84, 28);
            Bridge.Line(to, rail, 1, 84, 14, 100, 14);
        }
        else if (kind == 1)
        {
            string[] boxes = Live ? new[] { "#59655B", "#454F47", "#6B776D", Stripes[1] } : new[] { "#39423B", "#2F3731" };
            var random = new Random(4);
            for (int i = 0; i < 9; i++)
                for (int j = 0; j < (i % 4 != 1 ? 3 : 2); j++)
                    to.FillRectangle(Bridge.Fill(boxes[random.Next(boxes.Length)]), new Rect(66 + i * 18, 47 - j * 10, 17, 9));
            Bridge.Shape(to, house, 16, 58, 18, 20, 46, 20, 54, 58);
            Bridge.Line(to, rail, 1.3, 16, 58, 18, 20, 46, 20, 54, 58);
            Bridge.Shape(to, dark, 14, 25, 58, 25, 56, 30, 14, 30);
            for (int x = 18; x < 52; x += 8)
                to.FillRectangle(window, new Rect(x, 26, 6, 3));
            Bridge.Shape(to, back, 24, 20, 24, 8, 34, 8, 36, 20);
            Bridge.Line(to, rail, 1, 226, 54, 226, 34, 222, 54);
        }
        else
        {
            Bridge.Shape(to, house, 58, 62, 80, 38, 134, 33, 192, 60);
            Bridge.Shape(to, back, 134, 33, 192, 60, 128, 61);
            Bridge.Line(to, rail, 1.3, 58, 62, 80, 38, 134, 33, 192, 60);
            Bridge.Shape(to, back, 100, 37, 110, 8, 118, 36);
            Bridge.Line(to, rail, 1.3, 100, 37, 110, 8, 118, 36);
            Bridge.Shape(to, dark, 92, 45, 132, 42, 150, 51, 88, 52);
            for (int x = 96; x < 138; x += 12)
                Bridge.Shape(to, window, x, 45.5, x + 8, 45, x + 9, 50, x - 1, 50.4);
        }
        Bridge.Shape(to, hull, Hulls[kind]);
        Bridge.Shape(to, Bridge.Fill(Live ? "#8E9C90" : "#4B564D"), Rails[kind]);
        to.FillRectangle(stripe, new Rect(Hulls[kind][2] + 1, 78, Hulls[kind][4] - Hulls[kind][2] - 2, 3));
        to.FillRectangle(Bridge.Fill(Colors.White, .35), new Rect(0, 84, 256, 1.4));
    }
}
