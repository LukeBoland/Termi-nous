// What Termi-nous says can be opened from outside it (%APPDATA%\Termi-nous\launchers.json, written as its profiles and
// named workspaces change), searched as PowerToys Run asks, and how each is opened: Termi-nous.exe with --profile,
// --workspace or --dir, which hands it to the copy running, if one is.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;

namespace TermiNous.PowerToysRun;

// A profile (Name), a workspace (IsWorkspace), or a session in a folder: of a profile, or the default one (Name empty).
public sealed record Launchable(string Name, string Section, bool IsWorkspace, bool TakesFolder = false, string? Folder = null)
{
    public string Title => Folder != null ? (Name.Length == 0 ? Folder : Name + " in " + Folder)
                         : IsWorkspace ? "Workspace: " + Name : Name;

    public string SubTitle => Folder != null ? (Name.Length == 0 ? "Termi-nous: a new session in this folder" : "Termi-nous: a new " + Section + " session here")
                            : IsWorkspace ? "Termi-nous: open the workspace's sessions" : "Termi-nous: a new " + Section + " session";

    public IReadOnlyList<string> Arguments
    {
        get
        {
            var args = new List<string>();
            if (IsWorkspace) return new[] { "--workspace", Name };
            if (Name.Length > 0) args.AddRange(new[] { "--profile", Name });
            if (Folder != null) args.AddRange(new[] { "--dir", Folder });
            return args;
        }
    }
}

public sealed class LaunchIndex
{
    public string Exe { get; private set; } = "";
    public List<Launchable> Items { get; } = new();
    public string? Problem { get; private set; }  // why there is nothing, if so
    public bool TryAgain { get; private set; }     // it was in use: not a problem to remember

    public static string DefaultPath =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Termi-nous", "launchers.json");

    public static LaunchIndex Parse(string json)
    {
        var index = new LaunchIndex();
        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return new LaunchIndex { Problem = "launchers.json couldn't be read." };
            index.Exe = root.TryGetProperty("exe", out var exe) && exe.ValueKind == JsonValueKind.String ? exe.GetString() ?? "" : "";
            if (root.TryGetProperty("profiles", out var profiles) && profiles.ValueKind == JsonValueKind.Array)
            {
                foreach (var p in profiles.EnumerateArray())
                {
                    if (p.ValueKind != JsonValueKind.Object) continue;
                    var name = p.TryGetProperty("name", out var n) && n.ValueKind == JsonValueKind.String ? n.GetString() : null;
                    var section = p.TryGetProperty("section", out var s) && s.ValueKind == JsonValueKind.String ? s.GetString() : null;
                    var folder = p.TryGetProperty("folder", out var f) && f.ValueKind == JsonValueKind.True;
                    if (!string.IsNullOrEmpty(name)) index.Items.Add(new Launchable(name, section ?? "", false, folder));
                }
            }
            if (root.TryGetProperty("workspaces", out var workspaces) && workspaces.ValueKind == JsonValueKind.Array)
            {
                foreach (var w in workspaces.EnumerateArray())
                    if (w.ValueKind == JsonValueKind.String && !string.IsNullOrEmpty(w.GetString()))
                        index.Items.Add(new Launchable(w.GetString()!, "", true));
            }
            if (index.Exe.Length == 0) index.Problem = "launchers.json doesn't say where Termi-nous is.";
        }
        catch (JsonException)
        {
            index.Problem = "launchers.json couldn't be read.";
        }
        return index;
    }

    public static LaunchIndex Load(string path)
    {
        if (!File.Exists(path))
            return new LaunchIndex { Problem = "Start Termi-nous once, so that it lists its profiles and workspaces here." };
        try
        {
            return Parse(File.ReadAllText(path));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return new LaunchIndex { Problem = "launchers.json couldn't be read.", TryAgain = true };
        }
    }

    // The items matching what was typed, best first. A path (C:\..., \\server\..., ~\..., %VAR%\...) gives sessions in
    // that folder, or the folders there whose names start with what follows the last \. Otherwise every word must be
    // found in an item's title or section: a title starting with the search first, then words starting there, then
    // anywhere. Nothing typed lists all, in order.
    public List<(Launchable Item, int Score)> Search(string text)
    {
        if (LooksLikePath(text)) return SearchFolders(text.Trim());
        var words = text.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        var found = new List<(Launchable, int)>();
        for (int i = 0; i < Items.Count; ++i)
        {
            var item = Items[i];
            int order = Items.Count - i;  // keeps Termi-nous's order among equals
            if (words.Length == 0)
            {
                found.Add((item, order));
                continue;
            }
            var haystack = item.Title + " " + item.Section;
            if (!words.All(w => haystack.Contains(w, StringComparison.OrdinalIgnoreCase))) continue;
            int score = order;
            if (item.Title.StartsWith(text.Trim(), StringComparison.OrdinalIgnoreCase) ||
                item.Name.StartsWith(text.Trim(), StringComparison.OrdinalIgnoreCase))
                score += 2000;
            else if (words.All(w => haystack.Split(' ', '(', ')', ':', '-').Any(part => part.StartsWith(w, StringComparison.OrdinalIgnoreCase))))
                score += 1000;
            found.Add((item, score));
        }
        return found.OrderByDescending(f => f.Item2).ToList();
    }

    public static bool LooksLikePath(string text)
    {
        var t = text.TrimStart();
        return (t.Length >= 2 && char.IsAsciiLetter(t[0]) && t[1] == ':') || t.StartsWith(@"\\") || t.StartsWith("~") ||
               t.StartsWith("%");
    }

    // ~ for the user's own folder, and %VARIABLES%; null if it can't be a folder's path.
    public static string? ExpandPath(string text)
    {
        var t = text.Trim().Trim('"');
        if (t.StartsWith("~")) t = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile) + t[1..];
        t = Environment.ExpandEnvironmentVariables(t);
        if (t.IndexOfAny(Path.GetInvalidPathChars()) >= 0 || t.Contains('%')) return null;
        return t.Replace('/', '\\');
    }

    private static bool IsHidden(string folder)
    {
        try { return (File.GetAttributes(folder) & FileAttributes.Hidden) != 0; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return true; }
    }

    // A folder as it goes on Termi-nous's command line: whole, without a \ at the end unless it is a drive's.
    private static string Tidy(string folder)
    {
        var full = Path.GetFullPath(folder);
        return full.Length > 3 ? full.TrimEnd('\\') : full;
    }

    // The folder's own name as the disk has it (typed "c:\ALPHA", it is "C:\alpha").
    private static string AsOnDisk(string folder)
    {
        var parent = Path.GetDirectoryName(folder);
        if (parent == null) return folder.Length <= 3 ? folder.ToUpperInvariant() : folder;  // a drive, or \\server\share
        var found = new DirectoryInfo(parent).EnumerateDirectories(Path.GetFileName(folder)).FirstOrDefault();
        return Path.Combine(AsOnDisk(parent), found?.Name ?? Path.GetFileName(folder));
    }

    private List<(Launchable, int)> SearchFolders(string text)
    {
        var found = new List<(Launchable, int)>();
        var path = ExpandPath(text);
        if (path == null) return found;
        try
        {
            // A folder that is there: a session in it, of the default profile first, then of each profile that can start
            // in a folder, then the folders in it. Otherwise the folders beside it whose names start with what was typed
            // after the last \.
            string? parent;
            var start = "";
            if (Directory.Exists(path))
            {
                var folder = AsOnDisk(Tidy(path));
                found.Add((new Launchable("", "", false, true, folder), 3000));
                int order = 0;
                foreach (var p in Items.Where(i => i.TakesFolder))
                    found.Add((p with { Folder = folder }, 2000 - ++order));
                parent = folder;
            }
            else
            {
                parent = Path.GetDirectoryName(path);
                start = Path.GetFileName(path);
            }
            if (parent != null && Directory.Exists(parent))
            {
                int order = 0;
                foreach (var dir in Directory.EnumerateDirectories(parent)
                             .Where(d => Path.GetFileName(d).StartsWith(start, StringComparison.OrdinalIgnoreCase) &&
                                         !IsHidden(d))
                             .OrderBy(d => d, StringComparer.OrdinalIgnoreCase).Take(12))
                    found.Add((new Launchable("", "", false, true, Tidy(dir)), 1000 - ++order));
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
        {
        }
        return found;
    }

    // Opens it: false with why if Termi-nous isn't where launchers.json says.
    public bool Open(Launchable item, out string? error)
    {
        error = null;
        if (!File.Exists(Exe))
        {
            error = "Termi-nous isn't at " + Exe + " any more. Start it from where it is now, to update the list.";
            return false;
        }
        var start = new ProcessStartInfo(Exe) { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(Exe) ?? "" };
        foreach (var a in item.Arguments) start.ArgumentList.Add(a);
        try
        {
            using var _ = Process.Start(start);
            return true;
        }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException)
        {
            error = "Termi-nous couldn't be started: " + e.Message;
            return false;
        }
    }
}
