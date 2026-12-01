using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Avalonia.VisualTree;
using EncryptTools.Desktop.Dialogs;
using EncryptTools.Desktop.Input;
using EncryptTools.Desktop.Ui;
using EncryptTools.Desktop.Views;
using EncryptTools.Desktop.Workspace;

namespace EncryptTools.Desktop;

public partial class WorkspaceMainWindow : Window
{
    private readonly FileWorkspaceView _fileWorkspace;
    private ImageWorkspaceView? _imageWorkspace;
    private LogWorkspaceView? _logWorkspace;
    private Control? _activeWorkspace;
    private bool _isDraggingTitle;
    private PixelPoint _titleDragStartScreenPosition;
    private PixelPoint _titleDragStartWindowPosition;

    public WorkspaceMainWindow()
    {
        InitializeComponent();
        _fileWorkspace = new FileWorkspaceView(SetStatus);

        DragDrop.SetAllowDrop(this, true);
        AddHandler(DragDrop.DragEnterEvent, OnWindowDragEnter, RoutingStrategies.Bubble, handledEventsToo: true);
        AddHandler(DragDrop.DragOverEvent, OnWindowDragOver, RoutingStrategies.Bubble, handledEventsToo: true);
        AddHandler(DragDrop.DropEvent, OnWindowDrop, RoutingStrategies.Bubble, handledEventsToo: true);

        NavFile.Click += (_, _) => ShowWorkspace("file");
        NavImage.Click += (_, _) => ShowWorkspace("image");
        NavLog.Click += (_, _) => ShowWorkspace("log");
        Opened += OnMainWindowOpened;
        ShowWorkspace("file");
    }

    private void OnMainWindowOpened(object? sender, EventArgs e)
    {
        DragDropCompat.EnableAllowDropRecursive(this);
        var logo = this.FindControl<Image>("LogoImage");
        if (logo != null)
        {
            logo.Source = new Bitmap(AssetLoader.Open(new Uri("avares://encryptTools/Assets/app2.png")));
            logo.DoubleTapped += OnLogoDoubleTapped;
        }
        SetupWindowControlButtons();
        if (OperatingSystem.IsWindows())
            WindowsTitleBarDrag.Attach(this);
    }

    private void ShowWorkspace(string kind)
    {
        if (kind == "image")
            _imageWorkspace ??= new ImageWorkspaceView();
        if (kind == "log")
            _logWorkspace ??= new LogWorkspaceView();
        _activeWorkspace = kind switch
        {
            "image" => _imageWorkspace,
            "log" => _logWorkspace,
            _ => _fileWorkspace
        };
        MainContent.Content = _activeWorkspace;
        NavFile.Classes.Set("active", kind == "file");
        NavImage.Classes.Set("active", kind == "image");
        NavLog.Classes.Set("active", kind == "log");
        DragDropCompat.EnableAllowDropRecursive(_activeWorkspace);
        SetStatus(kind switch
        {
            "image" => "图片加密工作区",
            "log" => "加密解密日志",
            _ => "文件加密工作区"
        });
    }

    private void SetStatus(string text)
    {
        if (Dispatcher.UIThread.CheckAccess())
            StatusLeft.Text = text;
        else
            Dispatcher.UIThread.Post(() => StatusLeft.Text = text);
    }

    private void OnTitleBarPointerPressed(object? sender, PointerPressedEventArgs e)
    {
        if (e.Source is Visual source && source.GetVisualAncestors().OfType<Button>().Any())
            return;
        if (e.GetCurrentPoint(this).Properties.IsLeftButtonPressed)
        {
            if (WindowState == WindowState.Maximized)
                WindowState = WindowState.Normal;
            _isDraggingTitle = true;
            _titleDragStartScreenPosition = this.PointToScreen(e.GetPosition(this));
            _titleDragStartWindowPosition = Position;
            e.Pointer.Capture(sender as IInputElement);
            e.Handled = true;
        }
    }

    private void OnTitleBarPointerMoved(object? sender, PointerEventArgs e)
    {
        if (!_isDraggingTitle)
            return;
        PixelPoint current = this.PointToScreen(e.GetPosition(this));
        int newX = _titleDragStartWindowPosition.X + current.X - _titleDragStartScreenPosition.X;
        int newY = _titleDragStartWindowPosition.Y + current.Y - _titleDragStartScreenPosition.Y;
        if (Position.X != newX || Position.Y != newY)
            Position = new PixelPoint(newX, newY);
        e.Handled = true;
    }

    private void OnTitleBarPointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (!_isDraggingTitle)
            return;
        _isDraggingTitle = false;
        e.Pointer.Capture(null);
        e.Handled = true;
    }

    private void OnTitleBarPointerCaptureLost(object? sender, PointerCaptureLostEventArgs e)
    {
        _isDraggingTitle = false;
    }

    private void OnLogoDoubleTapped(object? sender, Avalonia.Input.TappedEventArgs e)
    {
        ToggleMaximize();
    }

    private void SetupWindowControlButtons()
    {
        BtnMinimize.Content = new TextBlock { Text = "—", FontSize = 16, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
        BtnMaxRestore.Content = new TextBlock { Text = "□", FontSize = 14, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
        BtnClose.Content = new TextBlock { Text = "✕", FontSize = 14, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
    }

    private void ToggleMaximize()
    {
        WindowState = WindowState == WindowState.Maximized ? WindowState.Normal : WindowState.Maximized;
        if (BtnMaxRestore.Content is TextBlock text)
            text.Text = WindowState == WindowState.Maximized ? "❐" : "□";
    }

    private void OnBtnMinimize(object? sender, RoutedEventArgs e)
    {
        WindowState = WindowState.Minimized;
    }

    private void OnBtnMaxRestore(object? sender, RoutedEventArgs e)
    {
        ToggleMaximize();
    }

    private void OnBtnClose(object? sender, RoutedEventArgs e)
    {
        Close();
    }

    private void OnWindowDragEnter(object? sender, DragEventArgs e)
    {
        e.DragEffects = DragDropEffects.Copy;
        e.Handled = true;
    }

    private void OnWindowDragOver(object? sender, DragEventArgs e)
    {
        e.DragEffects = DragDropEffects.Copy;
        e.Handled = true;
    }

    private void OnWindowDrop(object? sender, DragEventArgs e)
    {
        List<string> paths;
        try
        {
            paths = DragDropPaths.DistinctPaths(DragDropPaths.GetPathsFromData(e.Data));
        }
        catch
        {
            return;
        }
        if (paths.Count == 0) return;
        e.Handled = true;

        if (_activeWorkspace is FileWorkspaceView fileWorkspace)
            fileWorkspace.ApplyDroppedPaths(paths, PathImportKind.RoutedFromMainWindow);
        else if (_activeWorkspace is ImageWorkspaceView imageWorkspace)
            imageWorkspace.ApplyDroppedPaths(paths, PathImportKind.RoutedFromMainWindow);
    }

    private async void OnMenuNewPwd(object? sender, RoutedEventArgs e)
    {
        var dialog = new CreatePasswordFileWindow();
        await dialog.ShowDialog(this);
        if (dialog.Success)
            RefreshPasswordCombos();
    }

    private async void OnMenuManagePwd(object? sender, RoutedEventArgs e)
    {
        var dialog = new ManagePasswordWindow();
        await dialog.ShowDialog(this);
        if (dialog.Saved)
            RefreshPasswordCombos();
    }

    private void RefreshPasswordCombos()
    {
        _fileWorkspace.RefreshPwdCombo();
        _imageWorkspace?.RefreshPwdCombo();
    }

    private async void OnMenuHelp(object? sender, RoutedEventArgs e)
    {
        try
        {
            Process.Start(new ProcessStartInfo
            {
                FileName = "https://github.com/xiaowen1448/encryptTools",
                UseShellExecute = true,
            });
        }
        catch (Exception ex)
        {
            await Messages.ShowAsync(this, "错误", "打开链接失败: " + ex.Message);
        }
    }

    private async void OnMenuAbout(object? sender, RoutedEventArgs e)
    {
        await Messages.ShowAsync(
            this,
            "关于",
            "encryptTools 4.5.1\n\n跨平台安全文件工作区\nAvalonia · .NET 8 · AES-256-GCM\n\n支持 Windows、Ubuntu / Linux 与 macOS。");
    }
}
