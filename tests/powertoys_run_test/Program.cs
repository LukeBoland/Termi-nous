// Checks of the PowerToys Run plugin's search and launching, and "launch <title>" to open one of the real
// launchers.json's items as choosing it in PowerToys Run does.
using System;
using System.IO;
using System.Linq;
using TermiNous.PowerToysRun;
using Wox.Plugin;

if (args.Length == 2 && args[0] == "launch")
{
    var real = LaunchIndex.Load(LaunchIndex.DefaultPath);
    var item = real.Items.FirstOrDefault(i => i.Title == args[1]);
    if (item == null)
    {
        Console.WriteLine("not in launchers.json: " + args[1] + (real.Problem != null ? " (" + real.Problem + ")" : ""));
        return 2;
    }
    if (!real.Open(item, out var error))
    {
        Console.WriteLine(error);
        return 1;
    }
    Console.WriteLine("opened " + item.Title);
    return 0;
}

if (args.Length >= 2 && args[0] == "folder")
{
    // folder <path> [profile]: a session there, as choosing it in PowerToys Run does.
    var real = LaunchIndex.Load(LaunchIndex.DefaultPath);
    var item = new Launchable(args.Length > 2 ? args[2] : "", "", false, true, args[1]);
    if (!real.Open(item, out var error))
    {
        Console.WriteLine(error ?? real.Problem);
        return 1;
    }
    Console.WriteLine("opened " + item.Title);
    return 0;
}

int checks = 0, failures = 0;
void Check(bool ok, string what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        Console.WriteLine("FAILED " + what);
    }
}

const string Sample = """
{
  "version": 1,
  "exe": "C:\\nowhere-tn\\Termi-nous.exe",
  "profiles": [
    {"name": "Windows PowerShell", "section": "PowerShell", "folder": true},
    {"name": "Command Prompt", "section": "Command Prompt", "folder": true},
    {"name": "Ubuntu (WSL)", "section": "WSL", "folder": true},
    {"name": "SSH: build server", "section": "SSH"},
    {"name": "SSH: Dev box", "section": "SSH"},
    {"name": "", "section": "skipped"}
  ],
  "workspaces": ["Dev", "Morning servers", 7]
}
""";

var index = LaunchIndex.Parse(Sample);
Check(index.Problem == null && index.Exe == @"C:\nowhere-tn\Termi-nous.exe", "read: the program's path");
Check(index.Items.Count == 7, "read: five profiles and two workspaces (nameless and non-text left out)");
var all = index.Search("");
Check(all.Count == 7 && all[0].Item.Name == "Windows PowerShell" && all[6].Item.Title == "Workspace: Morning servers",
      "nothing typed: everything, in Termi-nous's order");
var ssh = index.Search("ssh");
Check(ssh.Count == 2 && ssh.All(f => f.Item.Section == "SSH"), "\"ssh\": the SSH hosts");
var dev = index.Search("dev");
Check(dev.Count == 2 && dev[0].Item.Title == "Workspace: Dev" || dev.Count == 2 && dev[0].Item.Name == "SSH: Dev box",
      "\"dev\": the workspace and the host");
var box = index.Search("dev box");
Check(box.Count == 1 && box[0].Item.Name == "SSH: Dev box", "several words: all must match");
var ubuntu = index.Search("ubu");
Check(ubuntu.Count == 1 && ubuntu[0].Item.Name == "Ubuntu (WSL)", "part of a word");
var wsl = index.Search("wsl");
Check(wsl.Count == 1 && wsl[0].Item.Name == "Ubuntu (WSL)", "a section's name");
var cmd = index.Search("command prompt");
Check(cmd.Count == 1 && cmd[0].Score > ssh[0].Score, "a title starting with what was typed comes first");
Check(index.Search("nothing like it").Count == 0, "no match: nothing");
var p = index.Items.First(i => i.Name == "SSH: build server");
Check(p.Arguments.SequenceEqual(new[] { "--profile", "SSH: build server" }) && p.SubTitle.Contains("SSH"),
      "a profile opens with --profile and its name");
var w = index.Items.First(i => i.IsWorkspace && i.Name == "Morning servers");
Check(w.Arguments.SequenceEqual(new[] { "--workspace", "Morning servers" }), "a workspace with --workspace");
Check(!index.Open(p, out var gone) && gone != null && gone.Contains("isn't at"), "Termi-nous moved: says so");

Check(index.Items.Count(i => i.TakesFolder) == 3, "the profiles that can start in a folder");

// Folders: a path typed gives sessions there, and the folders in it.
var tree = Path.Combine(Path.GetTempPath(), "tn-ptrun-folders-" + Environment.ProcessId);
foreach (var name in new[] { "alpha", "alpine", "beta", "hidden one" }) Directory.CreateDirectory(Path.Combine(tree, name));
File.SetAttributes(Path.Combine(tree, "hidden one"), FileAttributes.Directory | FileAttributes.Hidden);
try
{
    var here = index.Search(tree);
    Check(here.Count == 7 && here[0].Item.Folder == tree && here[0].Item.Name == "" &&
          here[0].Item.Arguments.SequenceEqual(new[] { "--dir", tree }), "a folder: a session there first, of the default profile");
    Check(here[1].Item.Title == "Windows PowerShell in " + tree &&
          here[2].Item.Arguments.SequenceEqual(new[] { "--profile", "Command Prompt", "--dir", tree }) &&
          here[3].Item.Name == "Ubuntu (WSL)", "then of each profile that can start in one");
    Check(here.Skip(4).Select(f => Path.GetFileName(f.Item.Folder)).SequenceEqual(new[] { "alpha", "alpine", "beta" }),
          "then the folders in it (not hidden ones), in order");
    Check(index.Search(tree + "\\").Count == 7, "a \\ at the end: the same");
    var al = index.Search(tree + "\\al");
    Check(al.Count == 2 && al.All(f => f.Item.Name == "" && Path.GetFileName(f.Item.Folder)!.StartsWith("al")),
          "part of a name: the folders starting with it");
    var alpha = index.Search(tree + "\\ALPHA");
    Check(alpha.Count == 4 && alpha[0].Item.Folder == Path.Combine(tree, "alpha"), "a folder's name in other letters: it");
    Check(index.Search(tree + "\\nothing here").Count == 0, "a folder that isn't there: nothing");
    var home = index.Search("~");
    Check(home.Count > 0 && home[0].Item.Folder == Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
          "~: the user's own folder");
    var temp = index.Search("%TEMP%");
    Check(temp.Count > 0 && string.Equals(temp[0].Item.Folder, Path.GetTempPath().TrimEnd('\\'), StringComparison.OrdinalIgnoreCase),
          "%TEMP%: expanded");
    Check(index.Search("C:\\").Count > 0 && index.Search("C:\\")[0].Item.Folder == "C:\\", "a drive keeps its \\");
    Check(!LaunchIndex.LooksLikePath("ssh dev") && LaunchIndex.LooksLikePath(@"\\server\share"), "what looks like a path");
}
finally
{
    File.SetAttributes(Path.Combine(tree, "hidden one"), FileAttributes.Directory);
    Directory.Delete(tree, true);
}

Check(LaunchIndex.Parse("{not json").Problem != null, "a broken file: says so");
Check(LaunchIndex.Parse("""{"profiles": []}""").Problem != null, "no program path: says so");

// Through the plugin, as PowerToys Run asks.
var dir = Path.Combine(Path.GetTempPath(), "tn-ptrun-test-" + Environment.ProcessId);
Directory.CreateDirectory(dir);
try
{
    var path = Path.Combine(dir, "launchers.json");
    var plugin = new Main(path);
    var none = plugin.Query(new Query("tn ", "tn"));
    Check(none.Count == 1 && none[0].SubTitle.Contains("Start Termi-nous once"), "no launchers.json yet: one line saying why");
    File.WriteAllText(path, Sample);
    var results = plugin.Query(new Query("tn ssh", "tn"));
    Check(results.Count == 2 && results.All(r => r.SubTitle.Contains("SSH")) && results[0].Action != null,
          "\"tn ssh\": the SSH hosts, each with an action");
    File.WriteAllText(path, Sample.Replace("Dev box", "Test box"));
    File.SetLastWriteTimeUtc(path, DateTime.UtcNow.AddSeconds(5));
    Check(plugin.Query(new Query("tn test box", "tn")).Count == 1, "read again once Termi-nous has written it");
    Check(plugin.Name == "Termi-nous" && plugin.Query(new Query("tn ", "tn")).Count == 7, "the name, and everything listed");
    var inDir = plugin.Query(new Query("tn " + dir, "tn"));
    Check(inDir.Count == 4 && inDir[0].QueryTextDisplay == dir + "\\" && inDir[0].Title == dir,
          "a folder through the plugin: Tab goes on into it");
}
finally
{
    Directory.Delete(dir, true);
}

Console.WriteLine($"{checks} checks, {failures} failed");
return failures == 0 ? 0 : 1;
