// What the page asks of the console plugin, in one place, so that a preview or a test can answer instead.
namespace Silta360;

public class SiltaSource
{
    readonly string pluginPath;

    public SiltaSource(string pluginPath) => this.pluginPath = pluginPath;

    public virtual bool IsLoaded => Silta.IsLoaded;
    public virtual SiltaState State() => Silta.State();
    // Null when done, else why not.
    public virtual string Load() => Silta.Load(pluginPath);
    public virtual int SlotState() => Silta.SlotState(pluginPath);
    public virtual string SetSlot(bool on) => Silta.SetSlot(on, pluginPath);
    // False when the plugin did not take the request.
    public virtual bool Join(string room) => Silta.Join(room);
    public virtual bool Visit(string lobby) => Silta.Visit(lobby);
    public virtual bool Leave() => Silta.Leave();
    public virtual bool SetAutomatic(bool on) => Silta.SetAutomatic(on);
    public virtual bool SetNotifications(bool on) => Silta.SetNotifications(on);
    public virtual bool SetGuideMenu(bool on) => Silta.SetGuideMenu(on);
    public virtual bool SetLanguage(string code) => Silta.SetLanguage(code);
    public virtual bool AddRelay(string url) => Silta.AddRelay(url);
    public virtual bool BuiltInRelays() => Silta.BuiltInRelays();
    public virtual bool Browse() => Silta.Browse();
    public virtual bool CloseNotice() => Silta.CloseNotice();
}
