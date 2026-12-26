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
    public virtual string Dashboard() => "The dashboard could not be started.";
}
