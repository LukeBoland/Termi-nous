// The Termi-nous plugin for PowerToys Run: "tn" and part of a name lists Termi-nous's profiles (SSH hosts and the
// other plugins' too) and named workspaces; Enter opens a new session of one, or a workspace's sessions, in Termi-nous.
// "tn" and a folder's path (C:\..., ~\..., \\server\...) offers a session there, and the folders in it to go on to.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Wox.Plugin;

namespace TermiNous.PowerToysRun;

public sealed class Main : IPlugin
{
    private PluginInitContext? _context;
    private LaunchIndex _index = new();
    private DateTime _loadedAt = DateTime.MinValue;
    private readonly string _path;

    public Main() : this(LaunchIndex.DefaultPath) { }

    public Main(string launchersPath) => _path = launchersPath;

    public string Name => "Termi-nous";

    public string Description => "Opens Termi-nous profiles and named workspaces.";

    public void Init(PluginInitContext context) => _context = context;

    // Read again whenever Termi-nous has written it since.
    private LaunchIndex Index()
    {
        var written = File.Exists(_path) ? File.GetLastWriteTimeUtc(_path) : DateTime.MinValue;
        if (written != _loadedAt || written == DateTime.MinValue)
        {
            _index = LaunchIndex.Load(_path);
            _loadedAt = _index.TryAgain ? DateTime.MinValue : written;
        }
        return _index;
    }

    // One picture, which reads on both the light and the dark theme.
    private string Icon(LaunchIndex index)
    {
        var folder = _context?.CurrentPluginMetadata?.PluginDirectory;
        return folder != null ? Path.Combine(folder, "Images", "termi-nous.png") : index.Exe;
    }

    public List<Result> Query(Query query)
    {
        var index = Index();
        var icon = Icon(index);
        if (index.Problem != null)
            return new List<Result> { new Result { Title = "Termi-nous", SubTitle = index.Problem, IcoPath = icon, Action = _ => false } };
        return index.Search(query.Search ?? "").Select(found => new Result
        {
            Title = found.Item.Title,
            SubTitle = found.Item.SubTitle,
            IcoPath = icon,
            Score = found.Score,
            ContextData = found.Item,
            // Tab completes a folder, with a \ to go on into it (PowerToys Run puts the keyword in front).
            QueryTextDisplay = found.Item.Folder != null ? found.Item.Folder.TrimEnd('\\') + "\\" : found.Item.Title,
            Action = _ =>
            {
                if (index.Open(found.Item, out var error)) return true;
                _context?.API?.ShowMsg("Termi-nous", error ?? "", icon, true);
                return false;
            },
        }).ToList();
    }
}
