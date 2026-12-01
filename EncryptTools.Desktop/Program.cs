using System;
using Avalonia;
using EncryptTools.Desktop.Logging;

namespace EncryptTools.Desktop;

internal static class Program
{
    [STAThread]
    public static void Main(string[] args)
    {
        AppDomain.CurrentDomain.UnhandledException += (_, e) =>
            ProgramLog.Write("进程未处理异常: " + e.ExceptionObject);

        // 默认使用 Avalonia 平台检测；需要 XWayland 兼容模式时由用户显式开启。
        if (OperatingSystem.IsLinux() &&
            string.Equals(Environment.GetEnvironmentVariable("ENCRYPTTOOLS_FORCE_X11"), "1", StringComparison.OrdinalIgnoreCase))
        {
            var disp = Environment.GetEnvironmentVariable("DISPLAY");
            if (!string.IsNullOrEmpty(disp))
                Environment.SetEnvironmentVariable("WAYLAND_DISPLAY", null);
        }

        BuildAvaloniaApp()
            .StartWithClassicDesktopLifetime(args);
    }

    public static AppBuilder BuildAvaloniaApp()
        => AppBuilder.Configure<App>()
            .UsePlatformDetect()
            .WithInterFont()
            .LogToTrace();
}
