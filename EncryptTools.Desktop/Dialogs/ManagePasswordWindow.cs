using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using EncryptTools.Desktop.Logging;
using EncryptTools.Desktop.Ui;
using EncryptTools.PasswordFile;

namespace EncryptTools.Desktop.Dialogs;

public sealed class ManagePasswordWindow : Window
{
    public bool Saved { get; private set; }

    private readonly ListBox _fileList = new()
    {
        SelectionMode = SelectionMode.Multiple,
        MinHeight = 260
    };
    private readonly TextBox _txtFileName = new() { MinWidth = 280 };
    private readonly TextBox _txtPassword = new()
    {
        MinHeight = 38,
        FontFamily = new FontFamily("Consolas, monospace"),
        TextWrapping = TextWrapping.NoWrap
    };
    private readonly TextBlock _status = new()
    {
        TextWrapping = TextWrapping.Wrap,
        Foreground = new SolidColorBrush(Color.Parse("#64748B"))
    };
    private readonly Button _btnSave = new() { Content = "保存修改", MinWidth = 100 };
    private string? _loadedPath;
    private string? _loadedPassword;

    public ManagePasswordWindow()
    {
        Title = "管理密码文件";
        Width = 820;
        Height = 560;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        CanResize = false;

        var btnGenerate = new Button { Content = "系统随机派生", MinWidth = 120 };
        var btnCopy = new Button { Content = "复制密码", MinWidth = 100 };
        var btnSelectAll = new Button { Content = "全选", MinWidth = 76 };
        var btnRefresh = new Button { Content = "刷新列表", MinWidth = 96 };
        var btnImport = new Button { Content = "导入密码文件", MinWidth = 120 };
        var btnExport = new Button { Content = "导出选中为 ZIP", MinWidth = 150 };
        var btnClose = new Button { Content = "关闭", MinWidth = 88 };

        _fileList.SelectionChanged += (_, _) => LoadSelected();
        btnGenerate.Click += (_, _) =>
        {
            if (_loadedPath == null)
            {
                _ = Messages.ShowAsync(this, "提示", "请先选择一个密码文件。");
                return;
            }

            _txtPassword.Text = PasswordFileService.GenerateSystemDerivedPassword();
            _status.Text = "已生成新的随机密码，点击“保存修改”后生效。";
        };
        btnCopy.Click += async (_, _) =>
        {
            var clipboard = TopLevel.GetTopLevel(this)?.Clipboard;
            if (clipboard == null || string.IsNullOrEmpty(_txtPassword.Text))
                return;
            await clipboard.SetTextAsync(_txtPassword.Text);
            _status.Text = "密码已复制到剪贴板。";
        };
        btnSelectAll.Click += (_, _) => _fileList.SelectAll();
        btnRefresh.Click += (_, _) => LoadFiles();
        btnImport.Click += async (_, _) => await ImportPasswordFilesAsync();
        _btnSave.Click += async (_, _) => await SaveSelectedAsync();
        btnExport.Click += async (_, _) => await ExportSelectedAsync();
        btnClose.Click += (_, _) => Close();

        var title = new TextBlock
        {
            Text = "管理密码文件：可重命名、修改文件内密码，或选择多个文件导出为 ZIP 压缩包。",
            TextWrapping = TextWrapping.Wrap,
            Margin = new Avalonia.Thickness(0,0,0,14)
        };
        var listPanel = new StackPanel
        {
            Spacing = 8,
            Children =
            {
                new TextBlock { Text = "密码文件列表（按住 Ctrl / Shift 可多选）：", FontWeight = FontWeight.SemiBold },
                _fileList,
                new StackPanel
                {
                    Orientation = Orientation.Horizontal,
                    Spacing = 8,
                    Children = { btnImport, btnSelectAll, btnRefresh }
                }
            }
        };
        var editPanel = new StackPanel
        {
            Spacing = 10,
            Children =
            {
                new TextBlock { Text = "文件名：", FontWeight = FontWeight.SemiBold },
                _txtFileName,
                new TextBlock { Text = "文件内密码：", FontWeight = FontWeight.SemiBold },
                _txtPassword,
                new StackPanel
                {
                    Orientation = Orientation.Horizontal,
                    Spacing = 8,
                    Children = { btnGenerate, btnCopy }
                },
                new TextBlock
                {
                    Text = "每次点击“系统随机派生”都会生成新的高强度密码。修改密码文件内密码不会改变已加密文件，请妥善保管。",
                    TextWrapping = TextWrapping.Wrap,
                    Foreground = new SolidColorBrush(Color.Parse("#94A3B8"))
                },
                _status,
                new StackPanel
                {
                    Orientation = Orientation.Horizontal,
                    Spacing = 8,
                    HorizontalAlignment = HorizontalAlignment.Right,
                    Children = { _btnSave }
                }
            }
        };
        var bottomPanel = new StackPanel
        {
            Margin = new Avalonia.Thickness(0,14,0,0),
            Orientation = Orientation.Horizontal,
            Spacing = 8,
            HorizontalAlignment = HorizontalAlignment.Right,
            Children = { btnExport, btnClose }
        };

        Grid.SetRow(listPanel, 1);
        Grid.SetColumn(listPanel, 0);
        Grid.SetRow(editPanel, 1);
        Grid.SetColumn(editPanel, 2);
        Grid.SetRow(bottomPanel, 2);
        Grid.SetColumnSpan(bottomPanel, 3);

        Content = new Grid
        {
            Margin = new Avalonia.Thickness(18),
            RowDefinitions = new RowDefinitions("Auto,*,Auto"),
            ColumnDefinitions = new ColumnDefinitions("*,20,*"),
            Children = { title, listPanel, editPanel, bottomPanel }
        };

        Opened += (_, _) => LoadFiles();
    }

    private void LoadFiles()
    {
        var selected = _fileList.SelectedItem as string;
        _fileList.Items.Clear();
        foreach (var file in PasswordFileService.ListPwdFiles())
            _fileList.Items.Add(Path.GetFileName(file));

        _loadedPath = null;
        _loadedPassword = null;
        _txtFileName.Text = "";
        _txtPassword.Text = "";
        _txtFileName.IsEnabled = false;
        _txtPassword.IsEnabled = false;
        _btnSave.IsEnabled = false;

        if (selected != null)
        {
            var index = _fileList.Items.IndexOf(selected);
            if (index >= 0)
                _fileList.SelectedIndex = index;
        }

        _status.Text = _fileList.Items.Count == 0 ? "暂无密码文件。" : $"共 {_fileList.Items.Count} 个密码文件。";
    }

    private void LoadSelected()
    {
        _loadedPath = null;
        _loadedPassword = null;
        _txtFileName.Text = "";
        _txtPassword.Text = "";
        _txtFileName.IsEnabled = false;
        _txtPassword.IsEnabled = false;
        _btnSave.IsEnabled = false;

        if (_fileList.SelectedItems.Count != 1 || _fileList.SelectedItem is not string name)
        {
            _status.Text = _fileList.SelectedItems.Count > 1
                ? $"已选择 {_fileList.SelectedItems.Count} 个文件，可导出为 ZIP。"
                : "请选择一个密码文件进行管理。";
            return;
        }

        var path = PasswordFileService.GetPath(name);
        if (!File.Exists(path))
            return;

        _loadedPath = path;
        _txtFileName.Text = name;
        _txtFileName.IsEnabled = true;
        _txtPassword.IsEnabled = true;
        _btnSave.IsEnabled = true;
        try
        {
            _loadedPassword = PasswordFileService.LoadPassword(path);
            _txtPassword.Text = _loadedPassword;
            _status.Text = "已加载密码文件。";
        }
        catch (Exception ex)
        {
            _status.Text = "读取失败：" + ex.Message;
        }
    }

    private async Task SaveSelectedAsync()
    {
        if (_loadedPath == null || !File.Exists(_loadedPath))
        {
            await Messages.ShowAsync(this, "提示", "请先选择一个密码文件。");
            return;
        }

        var newName = NormalizeFileName(_txtFileName.Text);
        if (newName == null)
        {
            await Messages.ShowAsync(this, "错误", "请输入有效的 .pwd 文件名。");
            return;
        }

        var directory = PasswordFileService.GetPwdDirectory();
        var targetPath = Path.Combine(directory, newName);
        var oldPath = _loadedPath;
        var renamed = !string.Equals(oldPath, targetPath, StringComparison.OrdinalIgnoreCase);
        if (renamed && File.Exists(targetPath))
        {
            await Messages.ShowAsync(this, "错误", "目标文件名已存在，请换一个名称。");
            return;
        }

        var password = _txtPassword.Text ?? "";
        var passwordChanged = _loadedPassword == null || !string.Equals(password, _loadedPassword, StringComparison.Ordinal);
        if (passwordChanged && !PasswordFileService.ValidateComplexity(password))
        {
            await Messages.ShowAsync(this, "错误", "密码复杂度不足：至少12位，包含大小写字母、数字、特殊字符。");
            return;
        }

        if (!renamed && !passwordChanged)
        {
            _status.Text = "没有需要保存的修改。";
            return;
        }

        try
        {
            if (passwordChanged)
            {
                PasswordFileService.SavePassword(password, targetPath);
                if (renamed)
                    File.Delete(oldPath);
            }
            else if (renamed)
            {
                File.Move(oldPath, targetPath);
            }

            Saved = true;
            ProgramLog.Write($"密码文件管理: {Path.GetFileName(oldPath)} -> {newName}，{(passwordChanged ? "密码已更新" : "仅重命名")}。");
            LoadFiles();
            var index = _fileList.Items.IndexOf(newName);
            if (index >= 0)
                _fileList.SelectedIndex = index;
            _status.Text = "保存成功。";
        }
        catch (Exception ex)
        {
            await Messages.ShowAsync(this, "错误", "保存失败：" + ex.Message);
        }
    }

    private async Task ExportSelectedAsync()
    {
        var names = _fileList.SelectedItems.OfType<string>().Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        if (names.Length == 0)
        {
            await Messages.ShowAsync(this, "提示", "请先选择一个或多个密码文件。");
            return;
        }

        var top = TopLevel.GetTopLevel(this);
        if (top?.StorageProvider == null)
            return;

        var file = await top.StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
        {
            Title = "导出密码文件",
            SuggestedFileName = $"encryptTools-passwords-{DateTime.Now:yyyyMMdd-HHmmss}.zip",
            DefaultExtension = "zip",
            ShowOverwritePrompt = true,
            FileTypeChoices = new[]
            {
                new FilePickerFileType("ZIP 压缩包") { Patterns = new[] { "*.zip" } }
            }
        });
        if (file == null)
            return;

        var outputPath = file.TryGetLocalPath();
        if (string.IsNullOrWhiteSpace(outputPath))
        {
            await Messages.ShowAsync(this, "错误", "无法获取导出路径。");
            return;
        }
        if (!outputPath.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            outputPath += ".zip";

        try
        {
            using var archive = ZipFile.Open(outputPath, ZipArchiveMode.Create);
            foreach (var name in names)
            {
                var sourcePath = PasswordFileService.GetPath(name);
                if (!File.Exists(sourcePath))
                    continue;
                var entry = archive.CreateEntry(Path.GetFileName(sourcePath), CompressionLevel.Optimal);
                using var source = File.OpenRead(sourcePath);
                using var target = entry.Open();
                source.CopyTo(target);
            }

            ProgramLog.Write($"密码文件导出: {names.Length} 个文件 -> {outputPath}");
            _status.Text = $"已导出 {names.Length} 个密码文件到：{outputPath}";
        }
        catch (Exception ex)
        {
            await Messages.ShowAsync(this, "错误", "导出失败：" + ex.Message);
        }
    }

    private async Task ImportPasswordFilesAsync()
    {
        var top = TopLevel.GetTopLevel(this);
        if (top?.StorageProvider == null)
            return;
        var files = await top.StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "导入一个或多个密码文件",
            AllowMultiple = true,
            FileTypeFilter = new[]
            {
                new FilePickerFileType("密码文件") { Patterns = new[] { "*.pwd" } }
            }
        });
        if (files.Count == 0)
            return;

        var directory = PasswordFileService.GetPwdDirectory();
        var imported = 0;
        var skipped = 0;
        string? firstImported = null;
        foreach (var file in files)
        {
            var sourcePath = file.TryGetLocalPath();
            if (string.IsNullOrWhiteSpace(sourcePath) ||
                !sourcePath.EndsWith(".pwd", StringComparison.OrdinalIgnoreCase))
            {
                skipped++;
                continue;
            }

            var name = Path.GetFileName(sourcePath);
            var destination = Path.Combine(directory, name);
            if (string.Equals(Path.GetFullPath(sourcePath), Path.GetFullPath(destination),
                    StringComparison.OrdinalIgnoreCase) || File.Exists(destination))
            {
                skipped++;
                continue;
            }

            try
            {
                File.Copy(sourcePath, destination);
                imported++;
                firstImported ??= name;
                ProgramLog.Write($"导入密码文件: {sourcePath} -> {destination}");
            }
            catch
            {
                skipped++;
            }
        }

        Saved |= imported > 0;
        LoadFiles();
        if (firstImported != null)
        {
            var index = _fileList.Items.IndexOf(firstImported);
            if (index >= 0)
                _fileList.SelectedIndex = index;
        }
        _status.Text = $"导入完成：成功 {imported} 个，跳过 {skipped} 个。";
    }

    private static string? NormalizeFileName(string? text)
    {
        var name = (text ?? "").Trim();
        if (string.IsNullOrWhiteSpace(name) || name is "." or "..")
            return null;
        if (name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
            name.Contains('/') || name.Contains('\\'))
            return null;
        if (!name.EndsWith(".pwd", StringComparison.OrdinalIgnoreCase))
            name += ".pwd";
        return name;
    }
}
