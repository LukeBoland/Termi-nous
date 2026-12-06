// What Termi-nous says can be opened from outside it (%APPDATA%\Termi-nous\launchers.json, written as its profiles and
// named workspaces change), searched as PowerToys Run asks, and how each is opened: Termi-nous.exe with --profile or
// --workspace, which hands it to the copy running, if one is.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;

namespace TermiNous.PowerToysRun;

public sealed record Launchable(string Name, string Section, bool IsWorkspace)
{
    public string Title => IsWorkspace ? "Workspace: " + Name : Name;
    public string SubTitle => IsWorkspace ? "Termi-nous: open the workspace's sessions" : "Termi-nous: a new " + Section + " session";
    public IReadOnlyList<string> Arguments => new[] { IsWorkspace ? "--workspace" : "--profile", Name };
}

public sealed class LaunchIndex
{
    public string Exe { get; private set; } = "";
    public List<Launchable> Items { get; } = new();
    public string? Problem { get; private set; }  // why there is nothing, if so

    public static string DefaultPath =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Termi-nous", "launchers.json");

    public static LaunchIndex Parse(string json)
    {
        var index = new LaunchIndex();
        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            index.Exe = root.TryGetProperty("exe", out var exe) && exe.ValueKind == JsonValueKind.String ? exe.GetString() ?? "" : "";
            if (root.TryGetProperty("profiles", out var profiles) && profiles.ValueKind == JsonValueKind.Array)
            {
                foreach (var p in profiles.EnumerateArray())
                {
                    var name = p.TryGetProperty("name", out var n) && n.ValueKind == JsonValueKind.String ? n.GetString() : null;
                    var section = p.TryGetProperty("section", out var s) && s.ValueKind == JsonValueKind.String ? s.GetString() : null;
                    if (!string.IsNullOrEmpty(name)) index.Items.Add(new Launchable(name, section ?? "", false));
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
        catch (IOException)
        {
            return new LaunchIndex { Problem = "launchers.json couldn't be read." };
        }
    }

    // The items matching what was typed, best first: every word found in the title or section, a title starting with
    // the search first, then words starting there, then anywhere. Nothing typed lists all, in order.
    public List<(Launchable Item, int Score)> Search(string text)
    {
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
