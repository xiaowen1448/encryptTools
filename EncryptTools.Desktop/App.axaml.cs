using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Threading;
using EncryptTools.Desktop.Crypto;
using EncryptTools.Desktop.Logging;
using EncryptTools.Desktop.Dialogs;

namespace EncryptTools.Desktop;

public class App : Application
{
    public override void Initialize()
    {
        AvaloniaXamlLoader.Load(this);
    }

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var exePath = Environment.ProcessPath;
            desktop.MainWindow = OperatingSystem.IsWindows() &&
                                 !string.IsNullOrWhiteSpace(exePath) &&
                                 WindowsExePayload.HasPayload(exePath)
                ? new DecryptPayloadWindow(exePath)
                : new WorkspaceMainWindow();
        }
        base.OnFrameworkInitializationCompleted();
        Dispatcher.UIThread.UnhandledException += (_, e) =>
        {
            ProgramLog.Write("UI 线程未处理异常: " + e.Exception);
            e.Handled = true;
        };
    }
}
