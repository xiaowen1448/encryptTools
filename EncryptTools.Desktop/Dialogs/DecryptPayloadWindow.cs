using System;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using EncryptTools.Desktop.Crypto;
using EncryptTools.Desktop.Logging;
using EncryptTools.Desktop.Ui;
using EncryptTools.PasswordFile;

namespace EncryptTools.Desktop.Dialogs;

public sealed class DecryptPayloadWindow : Window
{
    private readonly string _exePath;
    private readonly TextBox _txtPasswordFile = new() { IsReadOnly = true, MinWidth = 320 };
    private readonly TextBlock _status = new()
    {
        Text = "请选择加密时使用的 .pwd 密码文件。",
        TextWrapping = TextWrapping.Wrap,
        Foreground = new SolidColorBrush(Color.Parse("#64748B"))
    };
    private readonly ProgressBar _progress = new()
    {
        IsIndeterminate = true,
        IsVisible = false,
        Height = 8
    };
    private readonly Button _btnBrowse = new() { Content = "选择密码文件", MinWidth = 120 };
    private readonly Button _btnDecrypt = new() { Content = "解密并释放", MinWidth = 120 };

    public DecryptPayloadWindow(string exePath)
    {
        _exePath = exePath;
        Title = "解密加密 EXE";
        Width = 580;
        Height = 300;
        CanResize = false;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;

        _btnBrowse.Click += async (_, _) => await BrowsePasswordFileAsync();
        _btnDecrypt.Click += async (_, _) => await DecryptAsync();

        Content = new StackPanel
        {
            Margin = new Avalonia.Thickness(20),
            Spacing = 12,
            Children =
            {
                new TextBlock
                {
                    Text = "此程序包含加密文件载荷。选择原密码文件后，可解密并释放到当前 EXE 所在目录。",
                    TextWrapping = TextWrapping.Wrap,
                    FontSize = 14,
                    FontWeight = FontWeight.SemiBold
                },
                new TextBlock { Text = "密码文件：", FontWeight = FontWeight.SemiBold },
                new StackPanel
                {
                    Orientation = Orientation.Horizontal,
                    Spacing = 8,
                    Children = { _txtPasswordFile, _btnBrowse }
                },
                _progress,
                _status,
                new StackPanel
                {
                    Orientation = Orientation.Horizontal,
                    Spacing = 8,
                    HorizontalAlignment = HorizontalAlignment.Right,
                    Children = { _btnDecrypt }
                }
            }
        };
    }

    private async Task BrowsePasswordFileAsync()
    {
        var top = TopLevel.GetTopLevel(this);
        if (top?.StorageProvider == null)
            return;
        var files = await top.StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "选择加密时使用的密码文件",
            AllowMultiple = false,
            FileTypeFilter = new[]
            {
                new FilePickerFileType("密码文件") { Patterns = new[] { "*.pwd" } }
            }
        });
        if (files.Count == 0)
            return;
        var path = files[0].TryGetLocalPath();
        if (!string.IsNullOrWhiteSpace(path))
        {
            _txtPasswordFile.Text = path;
            _status.Text = "已选择密码文件，可以开始解密。";
        }
    }

    private async Task DecryptAsync()
    {
        var passwordFilePath = _txtPasswordFile.Text?.Trim() ?? "";
        if (!File.Exists(passwordFilePath))
        {
            await Messages.ShowAsync(this, "提示", "请先选择有效的 .pwd 密码文件。");
            return;
        }

        SetBusy(true);
        var tempDirectory = Path.Combine(Path.GetTempPath(), "encryptTools_payload_" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(tempDirectory);
        try
        {
            var password = PasswordFileService.LoadPassword(passwordFilePath);
            var passwordFileHash = PasswordFileService.ComputeFingerprint(passwordFilePath);
            var tempEncrypted = Path.Combine(tempDirectory, "payload.enc");
            EncryptTools.WindowsExePayload.ExtractPayload(_exePath, tempEncrypted, out _, CancellationToken.None);

            var (_, originalFileName) = CryptoService.PeekEncryptedFileInfo(tempEncrypted);
            var tempOutput = Path.Combine(tempDirectory, SanitizeFileName(originalFileName) ?? "output.bin");
            var crypto = new CryptoService();
            await crypto.DecryptFileAsync(
                tempEncrypted,
                tempOutput,
                password,
                progress: null,
                CancellationToken.None,
                passwordFileHash,
                ProgramLog.Write);

            if (new FileInfo(tempOutput).Length == 0)
                throw new InvalidDataException("解密结果为空，已停止释放以避免覆盖现有文件。");

            var outputDirectory = Path.GetDirectoryName(_exePath) ?? Environment.CurrentDirectory;
            var outputPath = GetNonConflictingPath(Path.Combine(outputDirectory, Path.GetFileName(tempOutput)));
            File.Move(tempOutput, outputPath);
            ProgramLog.Write($"EXE 载荷解密完成: {_exePath} -> {outputPath}");
            _status.Text = "解密完成：" + outputPath;
            _status.Foreground = new SolidColorBrush(Color.Parse("#059669"));
        }
        catch (Exception ex)
        {
            ProgramLog.Write("EXE 载荷解密失败: " + ex.Message);
            _status.Text = "解密失败：" + ex.Message;
            _status.Foreground = new SolidColorBrush(Color.Parse("#DC2626"));
            await Messages.ShowAsync(this, "错误", "解密失败：" + ex.Message);
        }
        finally
        {
            SetBusy(false);
            try { Directory.Delete(tempDirectory, recursive: true); } catch { }
        }
    }

    private void SetBusy(bool busy)
    {
        _btnBrowse.IsEnabled = !busy;
        _btnDecrypt.IsEnabled = !busy;
        _txtPasswordFile.IsEnabled = !busy;
        _progress.IsVisible = busy;
        if (busy)
        {
            _status.Text = "正在解密，请稍候…";
            _status.Foreground = new SolidColorBrush(Color.Parse("#64748B"));
        }
    }

    private static string? SanitizeFileName(string? name)
    {
        if (string.IsNullOrWhiteSpace(name))
            return null;
        var invalid = Path.GetInvalidFileNameChars();
        var cleaned = new string(name.Select(character => invalid.Contains(character) ? '_' : character).ToArray());
        return string.IsNullOrWhiteSpace(cleaned) ? "output.bin" : cleaned;
    }

    private static string GetNonConflictingPath(string path)
    {
        if (!File.Exists(path))
            return path;
        var directory = Path.GetDirectoryName(path)!;
        var stem = Path.GetFileNameWithoutExtension(path);
        var extension = Path.GetExtension(path);
        for (var index = 1; index < int.MaxValue; index++)
        {
            var candidate = Path.Combine(directory, $"{stem} ({index}){extension}");
            if (!File.Exists(candidate))
                return candidate;
        }
        return Path.Combine(directory, Guid.NewGuid().ToString("N") + extension);
    }
}
