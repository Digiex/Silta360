// The page's pieces that XAML has no ready part for under the kit's theme: a button, tiles made from a XAML template,
// and what the templates are bound to.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Threading.Tasks;
using Adk360.Controls;
using Adk360.Input;
using Adk360.Platform;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Templates;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Metadata;

namespace Silta360;

// A button the gamepad's A presses while it has the focus. How it looks is in SiltaView.axaml.
public sealed class ActionButton : ContentControl
{
    public event EventHandler Pressed;

    public ActionButton()
    {
        Focusable = true;
        AddHandler(GamePad.ButtonDownEvent, (object _, GamePadButtonEventArgs e) =>
        {
            if (e.Button != GamePadButton.A)
                return;
            e.Handled = true;
            if (!e.IsRepeat)
                Pressed?.Invoke(this, EventArgs.Empty);
        });
        PointerPressed += (_, _) => { Focus(); Pressed?.Invoke(this, EventArgs.Empty); };
    }
}

// Tiles of a TileGrid made from a data template; the selected one has the class "on" while the grid has the focus.
public sealed class XamlTile : ITileTemplate
{
    [Content]
    public IDataTemplate Template { get; set; }

    public Control Create(object item)
    {
        Control tile = Template.Build(item);
        tile.DataContext = item;
        return tile;
    }

    public void SetSelected(Control tile, bool selected, bool focused) => tile.Classes.Set("on", selected && focused);
}

public abstract class Shown : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler PropertyChanged;

    protected void Set<T>(ref T field, T value, [CallerMemberName] string name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }
}

// One player's pylon: the light in it and the name beside it.
public sealed class PylonItem : Shown
{
    string name = "", how = "";
    bool lit, waiting;

    public double X { get; init; }
    public double CaptionLeft { get; init; }
    public double CaptionTop { get; init; }
    public double CaptionWidth { get; init; }
    public string Name { get => name; set => Set(ref name, value); }
    public string How { get => how; set => Set(ref how, value); }
    public bool Lit { get => lit; set => Set(ref lit, value); }
    public bool Waiting { get => waiting; set => Set(ref waiting, value); }
}

// A game in the row of covers, or a private room this console was in.
public sealed class GameItem : Shown
{
    SiltaGame game;
    string name = "", label = "", detail = "";
    IImage cover;
    bool live;

    public GameItem(string key, uint titleId) => (Key, TitleId) = (key, titleId);

    public string Key { get; }
    public uint TitleId { get; }
    // The room's name; null for a game.
    public string Room { get; init; }
    public int Ship => (int)(TitleId % 3);
    public SiltaGame Game { get => game; set => Set(ref game, value); }
    public string Name { get => name; set => Set(ref name, value); }
    public string Label { get => label; set { Set(ref label, value); Fit(); } }
    public string Code => Game?.Code ?? "";
    public string Detail { get => detail; set => Set(ref detail, value); }
    public bool Live { get => live; set => Set(ref live, value); }
    public IImage Cover { get => cover; set { Set(ref cover, value); Set(ref hasCover, value != null, nameof(HasCover)); Fit(); } }
    public bool HasCover => hasCover;
    bool hasCover;

    // Lines the name may take: beside a cover there is room for three, under a ship for two if no lobby's name follows.
    public int NameLines => nameLines;
    int nameLines = 2;
    void Fit() => Set(ref nameLines, HasCover ? 3 : Label.Length > 0 ? 1 : 2, nameof(NameLines));
}

// A row of the settings.
public sealed class SettingItem
{
    public string Title { get; init; }
    public string Detail { get; init; } = "";
    public bool HasDetail => Detail.Length > 0;
    public string Value { get; init; } = "";
    public Func<Task> Run { get; init; }
}
