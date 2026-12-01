using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Threading;
using EncryptTools.Desktop.Logging;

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
            desktop.MainWindow = new WorkspaceMainWindow();
        base.OnFrameworkInitializationCompleted();
        Dispatcher.UIThread.UnhandledException += (_, e) =>
        {
            ProgramLog.Write("UI 线程未处理异常: " + e.Exception);
            e.Handled = true;
        };
    }
}
