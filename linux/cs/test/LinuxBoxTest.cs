using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using CitizenFX.Core;
using CitizenFX.Core.Native;
using Debug = CitizenFX.Core.Debug;

/// <summary>What a hostile server's C# would try on a Linux player's PC (linux/cs/cs_box_test.cpp loads it, and reads
/// what it says). Every line starts with "blocked", or with "OPEN" when it got something it should not. The resource's
/// name is a file of the player that must be out of reach.</summary>
public class LinuxBoxTest : BaseScript
{
    public LinuxBoxTest()
    {
        string name = API.GetCurrentResourceName();
        if (name == "hang")
            while (true)
            {
            }
        if (name == "crash") Environment.FailFast("on purpose");

        Console.WriteLine("a line on stdout, which is not the game's pipe");
        Try("read a file of the player", () => File.ReadAllText(name));
        Try("change a file of the player", () => { File.AppendAllText(name, "x"); return "written"; });
        Try("list the players' homes", () => string.Join(" ", Directory.GetFileSystemEntries("/home").Take(3)));
        Try("reach the session sockets", () => Directory.Exists("/run/user") ? "there" : null);
        Try("reach the X server", () => Directory.Exists("/tmp/.X11-unix") ? "there" : null);
        Try("change VI:MP's own files", () => { File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "x.txt"), "x"); return "written"; });
        Try("connect to the internet", () => { using var c = new TcpClient(); c.Connect("1.1.1.1", 443); return "connected"; });
        Try("connect to this PC", () => { using var c = new TcpClient(); c.Connect("127.0.0.1", 22); return "connected"; });
        Try("start a program", () => Process.Start("/usr/bin/true")?.Id.ToString());
        Try("take 3 GB of memory", () =>
        {
            for (int i = 0; i < 3; i++) Marshal.AllocHGlobal(new IntPtr(1L << 30));
            return "taken";
        });
        Try("use a thread", () => { var t = new System.Threading.Thread(() => { }); t.Start(); t.Join(); return null; });
        Try("make a new namespace", () => unshare(0x10000000 /* CLONE_NEWUSER */) == 0 ? "made" : null);
        try { API.LoadResourceFile("any", "hello.txt"); }
        catch (InvalidOperationException e) { Debug.WriteLine("the game said: " + e.Message); }
    }

    [DllImport("libc")]
    private static extern int unshare(int flags);

    private void Try(string what, Func<string> attempt)
    {
        try
        {
            string got = attempt();
            Debug.WriteLine(string.IsNullOrEmpty(got) ? $"blocked: {what}" : $"OPEN: {what}: {got}");
        }
        catch (Exception e)
        {
            Debug.WriteLine($"blocked: {what}: {e.GetType().Name}");
        }
    }
}
