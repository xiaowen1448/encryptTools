using System;
using System.IO;

namespace EncryptTools;

/// <summary>跨平台用户数据目录，避免把密码、图标等可写数据放进应用安装目录。</summary>
public static class AppPaths
{
    public static string DataDirectory { get; } = ResolveDataDirectory();

    public static string PasswordDirectory => Path.Combine(DataDirectory, "pwd");

    public static string IconDirectory => Path.Combine(DataDirectory, "ico");

    public static void EnsureDirectories()
    {
        Directory.CreateDirectory(DataDirectory);
        Directory.CreateDirectory(PasswordDirectory);
        Directory.CreateDirectory(IconDirectory);
    }

    private static string ResolveDataDirectory()
    {
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        if (string.IsNullOrWhiteSpace(home))
            home = Environment.GetEnvironmentVariable("HOME") ?? Environment.CurrentDirectory;
        string baseDir;
        if (OperatingSystem.IsWindows())
        {
            baseDir = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        }
        else if (OperatingSystem.IsMacOS())
        {
            baseDir = Path.Combine(home, "Library", "Application Support");
        }
        else
        {
            baseDir = Environment.GetEnvironmentVariable("XDG_DATA_HOME") ?? string.Empty;
            if (string.IsNullOrWhiteSpace(baseDir))
                baseDir = Path.Combine(home, ".local", "share");
        }

        var path = Path.Combine(baseDir, "encryptTools");
        Directory.CreateDirectory(path);
        return path;
    }
}
