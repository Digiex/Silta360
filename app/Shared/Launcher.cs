// Starting a game from the page: a dashboard has its own library for it, the standalone app looks on the drives itself.
using System;
using System.Threading.Tasks;

namespace Silta360;

public class Launcher
{
    // What starts the title, or null when it isn't on this console. Call both on the UI thread. The start returns only
    // when the title could not be started, with why.
    public virtual Task<Func<string>> Find(uint titleId) => Task.FromResult<Func<string>>(null);

    // Leaves for the console's own dashboard; returns only when that failed, with why.
    public virtual string Dashboard() => Strings.Get("Message.Dashboard");

    // ---- Updating (docs/UPDATER.md) ----

    // The folder of a package that updates itself from the project's releases; null where something else does.
    public virtual string UpdateFolder => null;

    // Where the package does not update itself: opens the place it is updated from. Null when that opened, else
    // what to tell the player.
    public virtual string OpenUpdate() => Strings.Get("Message.Update.Store");

    // The player's answer to the question about restarting was given before this start: it is not asked again.
    public virtual bool RestartAnswered => false;

    // After an update's files are in place and the player has answered: restarts the console, which loads the newer
    // plugin file, or lets the old one go on until the console is next started. Where the app's own program file
    // waits to be replaced, the app ends and starts again either way.
    public virtual void AfterUpdate(bool restart)
    {
        if (restart)
            Silta.RestartConsole();
    }
}
