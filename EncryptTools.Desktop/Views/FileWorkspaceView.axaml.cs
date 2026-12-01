using System;
using System.Collections.Generic;
using System.Collections.Concurrent;
using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using EncryptTools;
using EncryptTools.Desktop.Crypto;
using EncryptTools.Desktop.Input;
using EncryptTools.Desktop.Logging;
using EncryptTools.Desktop.Workspace;
using EncryptTools.PasswordFile;

namespace EncryptTools.Desktop.Views;

public partial class FileWorkspaceView : UserControl
{
    private readonly TextBox _log;
    private readonly Action<string>? _setStatus;
    private readonly ObservableCollection<FileWorkspaceRow> _rows = new();
    private readonly HashSet<string> _rowPaths = new(StringComparer.OrdinalIgnoreCase);
    private readonly ConcurrentQueue<string> _pendingUiLogs = new();
    private readonly DispatcherTimer _logTimer;
    private int _logFlushScheduled;
    private const int MaxUiLogLength = 300_000;
    private CancellationTokenSource? _cts;
    private CancellationTokenSource _discoveryCts = new();
    private readonly SemaphoreSlim _discoverySlots = new(2, 2);
    private string? _lastNonInPlaceOutputRoot;

    /// <summary>供 XAML 加载器 / 设计器（无参构造）；运行时应使用 <see cref="FileWorkspaceView(TextBox?, Action{string}?)" />。</summary>
    public FileWorkspaceView() : this(null)
    {
    }

    public FileWorkspaceView(Action<string>? setStatus = null)
    {
        InitializeComponent();
        ChkPackExe.IsVisible = OperatingSystem.IsWindows();
        if (!OperatingSystem.IsWindows())
            ChkPackExe.IsChecked = false;
        _log = WorkspaceLogBox;
        _setStatus = setStatus;
        _logTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(200) };
        _logTimer.Tick += (_, _) => FlushUiLogs();
        FilePathsGrid.ItemsSource = _rows;
        Loaded += (_, _) => DragDropCompat.EnableAllowDropRecursive(this);
        _rows.CollectionChanged += OnRowsCollectionChanged;

        CbAlgo.Items.Add("AES-256-GCM");
        CbAlgo.Items.Add("AES-256-CBC+HMAC");
        CbAlgo.SelectedIndex = Environment.Version.Major >= 8 ? 0 : 1;

        foreach (var s in new[] { ".enc1", ".enc2", ".enc", ".aes", ".bin", ".dat", ".secure" })
            CbSuffix.Items.Add(s);
        CbSuffix.SelectedIndex = 1;
        CbAlgo.SelectionChanged += (_, _) =>
        {
            CbSuffix.SelectedItem = CbAlgo.SelectedIndex == 0 ? ".enc2" : ".enc1";
        };

        RefreshPwdCombo();

        BtnAddFiles.Click += async (_, _) => await AddFilesAsync();
        BtnAddFolder.Click += async (_, _) => await AddFolderAsync();
        BtnClear.Click += (_, _) =>
        {
            _discoveryCts.Cancel();
            _discoveryCts.Dispose();
            _discoveryCts = new CancellationTokenSource();
            _rows.Clear();
            _rowPaths.Clear();
            UpdateListSummary();
            SetStatusSafe("列表已清空。");
        };
        BtnPastePaths.Click += async (_, _) => await PastePathsFromClipboardAsync();
        BtnEncrypt.Click += async (_, _) => await RunEncryptAsync();
        BtnDecrypt.Click += async (_, _) => await RunDecryptAsync();
        BtnCancel.Click += (_, _) =>
        {
            SetStatusSafe("正在停止…");
            WriteLog("正在停止当前任务…");
            CancelRun();
        };

        DragDrop.SetAllowDrop(this, true);
        DragDrop.SetAllowDrop(DropZone, true);
        DragDrop.SetAllowDrop(FilePathsGrid, true);
        // 本地 Bubble + handledEventsToo：ListBox 等可能吞掉 Drop 或 DragOver 置为 None，仅依赖主窗口转发不可靠
        DragDropCompat.AttachStandardFileDrop(this, p => ApplyDroppedPaths(p, PathImportKind.DragDrop));
        DragDropCompat.AttachTargetDragOverCopy(FilePathsGrid);

        // 拖入视觉反馈：DragEnter 时高亮，DragLeave / Drop 时恢复
        DropZone.AddHandler(DragDrop.DragEnterEvent, (s, e) =>
        {
            DropZone.BorderBrush = new Avalonia.Media.SolidColorBrush(Avalonia.Media.Color.Parse("#4169E1"));
            DropZone.BorderThickness = new Avalonia.Thickness(2);
        }, RoutingStrategies.Bubble, handledEventsToo: true);
        
        DropZone.AddHandler(DragDrop.DragLeaveEvent, (s, e) =>
        {
            DropZone.BorderBrush = new Avalonia.Media.SolidColorBrush(Avalonia.Media.Color.Parse("#cccccc"));
            DropZone.BorderThickness = new Avalonia.Thickness(1);
        }, RoutingStrategies.Bubble, handledEventsToo: true);
        
        DropZone.AddHandler(DragDrop.DropEvent, (s, e) =>
        {
            DropZone.BorderBrush = new Avalonia.Media.SolidColorBrush(Avalonia.Media.Color.Parse("#cccccc"));
            DropZone.BorderThickness = new Avalonia.Thickness(1);
        }, RoutingStrategies.Bubble, handledEventsToo: true);
    }


    /// <summary>
    /// 拖入/粘贴：对存在的文件或文件夹取绝对路径；列表展示文件名与完整路径。详细日志写入底部日志区。
    /// </summary>
    public async void ApplyDroppedPaths(IReadOnlyList<string> paths, PathImportKind kind = PathImportKind.Paste)
    {
        if (!await ImportGuard.ConfirmIfLargeAsync(this, paths))
        {
            AppendLog("已取消大批量导入。");
            return;
        }

        var tag = LogPrefix(kind);
        AppendLog($"{tag} 开始处理，共 {paths.Count} 条路径项。");
        var verboseLog = paths.Count <= 100;

        var added = 0;
        var skippedDup = 0;
        var skippedInvalid = 0;

        var handled = 0;
        foreach (var raw in paths)
        {
            if (verboseLog) AppendLog($"{tag} 原始项: {ClipForLog(raw)}");
            var resolved = DragDropPaths.TryResolveToExistingLocalPath(raw);
            if (string.IsNullOrEmpty(resolved))
            {
                skippedInvalid++;
                if (verboseLog) AppendLog($"{tag}   → 无法解析为本地已存在的文件或文件夹，已跳过。");
                continue;
            }

            var kindLabel = Directory.Exists(resolved) ? "文件夹" : (File.Exists(resolved) ? "文件" : "未知");
            if (verboseLog) AppendLog($"{tag}   → 解析绝对路径: {resolved}");
            if (verboseLog) AppendLog($"{tag}   → 类型: {kindLabel}");

            if (TryAddPathDistinct(resolved))
            {
                added++;
                if (Directory.Exists(resolved))
                    _ = DiscoverFolderForRowAsync(resolved, _discoveryCts.Token);
                try
                {
                    var name = Path.GetFileName(resolved.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
                    if (verboseLog) AppendLog($"{tag}   → 已加入列表（显示名: {name ?? resolved}）。");
                }
                catch
                {
                    if (verboseLog) AppendLog($"{tag}   → 已加入列表。");
                }
            }
            else
            {
                skippedDup++;
                if (verboseLog) AppendLog($"{tag}   → 与列表中已有项路径相同，跳过重复。");
            }

            handled++;
            if (handled % 100 == 0)
            {
                SetStatusSafe($"正在加入文件加密区… {handled}/{paths.Count}");
                await Task.Yield();
            }
        }

        AppendLog($"{tag} 结束：新增 {added} 条，重复跳过 {skippedDup}，无效跳过 {skippedInvalid}。");
    }

    private async Task DiscoverFolderForRowAsync(string path, CancellationToken cancellationToken)
    {
        var entered = false;
        try
        {
            await _discoverySlots.WaitAsync(cancellationToken);
            entered = true;
            SetStatusSafe($"正在读取文件夹：{Path.GetFileName(path)}");
            var latestFiles = 0L;
            var latestBytes = 0L;
            var progress = new Progress<FileDiscoveryProgress>(p =>
            {
                latestFiles = p.FilesFound;
                latestBytes = p.BytesFound;
                RunUi(() =>
                {
                    var row = FindRow(path);
                    row?.UpdateDiscovery(p.FilesFound, p.BytesFound, completed: false);
                    SetStatusSafe($"正在读取文件… 已发现 {p.FilesFound} 个，{FormatSize(p.BytesFound)}");
                });
            });

            await FileDiscoveryService.DiscoverAsync(path, recursive: true, progress, cancellationToken);
            RunUi(() =>
            {
                var row = FindRow(path);
                row?.UpdateDiscovery(latestFiles, latestBytes, completed: true);
                SetStatusSafe($"文件夹读取完成：{latestFiles} 个文件，{FormatSize(latestBytes)}");
            });
        }
        catch (OperationCanceledException) { }
        catch (Exception ex)
        {
            RunUi(() =>
            {
                var row = FindRow(path);
                if (row != null) row.StatusText = "读取失败";
            });
            AppendLog($"[文件工作区·读取] {path}: {ex.Message}");
        }
        finally
        {
            if (entered) _discoverySlots.Release();
        }
    }

    private static string FormatSize(long bytes)
    {
        if (bytes < 1024) return bytes + " B";
        if (bytes < 1024L * 1024) return (bytes / 1024d).ToString("0.##") + " KB";
        if (bytes < 1024L * 1024 * 1024) return (bytes / (1024d * 1024)).ToString("0.##") + " MB";
        return (bytes / (1024d * 1024 * 1024)).ToString("0.##") + " GB";
    }

    private IProgress<FileDiscoveryProgress> CreateOperationDiscoveryProgress(string operation)
    {
        return new Progress<FileDiscoveryProgress>(p =>
            SetStatusSafe($"{operation}前读取文件… 已发现 {p.FilesFound} 个，{FormatSize(p.BytesFound)}"));
    }

    private static string LogPrefix(PathImportKind kind) => kind switch
    {
        PathImportKind.DragDrop => "[文件工作区·拖入]",
        PathImportKind.Paste => "[文件工作区·粘贴路径]",
        PathImportKind.RoutedFromMainWindow => "[文件工作区·拖入·主窗口转发]",
        _ => "[文件工作区]"
    };

    private static string ClipForLog(string? s, int maxLen = 500)
    {
        if (string.IsNullOrEmpty(s)) return "(空)";
        var t = s.Replace('\r', ' ').Replace('\n', ' ');
        return t.Length <= maxLen ? t : t.Substring(0, maxLen) + "…";
    }

    private void AppendLog(string line)
    {
        WriteLog($"[{DateTime.Now:HH:mm:ss}] {line}");
    }

    private void OnRowsCollectionChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        RunUi(() =>
        {
            UpdateListSummary();
        });
    }

    private void UpdateListSummary()
    {
        if (EmptyHint != null)
            EmptyHint.IsVisible = _rows.Count == 0;
        if (LblFileSummary != null)
            LblFileSummary.Text = _rows.Count == 0 ? "暂无文件" : $"共 {_rows.Count} 个文件或文件夹";
    }

    internal void RunUi(Action action)
    {
        if (Dispatcher.UIThread.CheckAccess())
            action();
        else
            Dispatcher.UIThread.Post(action);
    }

    private void SetStatusSafe(string text) => RunUi(() => _setStatus?.Invoke(text));

    public void RefreshPwdCombo()
    {
        PasswordFileService.EnsurePwdDirectory();
        var sel = CbPwdFile.SelectedItem?.ToString();
        CbPwdFile.Items.Clear();
        CbPwdFile.Items.Add("(未选择)");
        foreach (var f in PasswordFileService.ListPwdFiles())
            CbPwdFile.Items.Add(Path.GetFileName(f));
        if (!string.IsNullOrEmpty(sel))
        {
            var i = CbPwdFile.Items.IndexOf(sel);
            if (i >= 0) CbPwdFile.SelectedIndex = i;
            else CbPwdFile.SelectedIndex = 0;
        }
        else
            CbPwdFile.SelectedIndex = 0;
    }

    private async Task AddFilesAsync()
    {
        var top = TopLevel.GetTopLevel(this);
        if (top == null) return;
        var files = await top.StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "选择文件",
            AllowMultiple = true
        });
        var paths = new List<string>();
        foreach (var f in files)
        {
            var p = DragDropPaths.TryGetPathFromStorageItem(f) ?? f.TryGetLocalPath();
            if (!string.IsNullOrEmpty(p))
                paths.Add(p);
        }
        ApplyDroppedPaths(paths, PathImportKind.Paste);
    }

    private async Task AddFolderAsync()
    {
        var top = TopLevel.GetTopLevel(this);
        if (top == null) return;
        var dirs = await top.StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions { Title = "选择文件夹", AllowMultiple = false });
        if (dirs.Count == 0) return;
        var p = DragDropPaths.TryGetPathFromStorageItem(dirs[0]) ?? dirs[0].TryGetLocalPath();
        if (!string.IsNullOrEmpty(p))
            ApplyDroppedPaths(new[] { p }, PathImportKind.Paste);
    }

    private async Task PastePathsFromClipboardAsync()
    {
        var top = TopLevel.GetTopLevel(this);
        if (top?.Clipboard == null) return;
        string? text;
        try { text = await top.Clipboard.GetTextAsync(); }
        catch { return; }
        var paths = DragDropPaths.DistinctPaths(DragDropPaths.GetPathsFromClipboardText(text));
        if (paths.Count == 0) return;
        ApplyDroppedPaths(paths, PathImportKind.Paste);
    }

    private void ReplacePathInList(string oldPath, string newPath)
    {
        RunUi(() =>
        {
            var row = FindRow(oldPath);
            if (row == null) return;
            _rowPaths.Remove(NormalizePath(oldPath));
            row.RefreshFromPath(newPath);
            _rowPaths.Add(NormalizePath(newPath));
        });
    }

    private FileWorkspaceRow? FindRow(string path)
    {
        string norm;
        try { norm = Path.GetFullPath(path); }
        catch { return null; }
        foreach (var r in _rows)
        {
            try
            {
                if (string.Equals(Path.GetFullPath(r.FullPath), norm, StringComparison.OrdinalIgnoreCase))
                    return r;
            }
            catch { }
        }
        return null;
    }

    private void AddPathDistinct(string p) => TryAddPathDistinct(p);

    private bool TryAddPathDistinct(string p)
    {
        var norm = NormalizePath(p);
        if (!_rowPaths.Add(norm))
            return false;
        _rows.Add(FileWorkspaceRow.FromPath(norm));
        return true;
    }

    private static string NormalizePath(string path) => Path.GetFullPath(path);

    private void UpdateRowProgress(string sourcePath, int percent, bool decryptMode)
    {
        var row = FindRow(sourcePath);
        if (row == null) return;
        row.IsDecryptMode = decryptMode;
        row.ProgressPercent = percent;
        row.ProgressLabel = percent + "%";
    }

    private sealed class RowProgress : IProgress<double>
    {
        private readonly FileWorkspaceView _owner;
        private readonly string _sourcePath;
        private readonly bool _decrypt;

        public RowProgress(FileWorkspaceView owner, string sourcePath, bool decrypt)
        {
            _owner = owner;
            _sourcePath = sourcePath;
            _decrypt = decrypt;
        }

        public void Report(double value)
        {
            var pct = Math.Max(0, Math.Min(100, (int)(value * 100)));
            _owner.RunUi(() => _owner.UpdateRowProgress(_sourcePath, pct, _decrypt));
        }
    }

    private static string? GetSuffixText(ComboBox cb) => cb.SelectedItem?.ToString();

    private CryptoAlgorithm MapAlgorithm()
    {
        var text = CbAlgo.SelectedItem?.ToString() ?? "";
        if (string.Equals(text, "AES-256-GCM", StringComparison.OrdinalIgnoreCase))
            return CryptoAlgorithm.AesGcm;
        return CryptoAlgorithm.AesCbc;
    }

    private string GetSelectedEncryptedExtension(CryptoAlgorithm alg)
    {
        var s = (GetSuffixText(CbSuffix) ?? "").Trim();
        if (string.IsNullOrEmpty(s))
            return alg == CryptoAlgorithm.AesGcm ? ".enc2" : ".enc1";
        if (!s.StartsWith(".", StringComparison.Ordinal))
            s = "." + s;
        return s.Length > 16 ? s.Substring(0, 16) : s;
    }

    private string? GetPassword()
    {
        if (CbPwdFile.SelectedIndex <= 0) return null;
        if (CbPwdFile.SelectedItem is not string name || !name.EndsWith(".pwd", StringComparison.OrdinalIgnoreCase))
            return null;
        var path = PasswordFileService.GetPath(name);
        if (!File.Exists(path)) return null;
        try { return PasswordFileService.LoadPassword(path); }
        catch { return null; }
    }

    private string? GetSelectedPwdFilePath()
    {
        if (CbPwdFile.SelectedIndex <= 0) return null;
        if (CbPwdFile.SelectedItem is not string name || !name.EndsWith(".pwd", StringComparison.OrdinalIgnoreCase))
            return null;
        var path = PasswordFileService.GetPath(name);
        return File.Exists(path) ? path : null;
    }

    private static byte[]? TryPwdHash(string? pwdPath)
    {
        try
        {
            if (string.IsNullOrEmpty(pwdPath) || !File.Exists(pwdPath)) return null;
            return PasswordFileService.ComputeFingerprint(pwdPath);
        }
        catch { return null; }
    }

    private string GetPwdStem()
    {
        if (CbPwdFile.SelectedItem is string name && !string.IsNullOrWhiteSpace(name) && name != "(未选择)")
            return Path.GetFileNameWithoutExtension(name);
        return "pwd";
    }

    private async Task RunEncryptAsync()
    {
        CancelRun();
        var cts = new CancellationTokenSource();
        _cts = cts;
        var token = cts.Token;
        RunUi(() =>
        {
            BtnEncrypt.IsEnabled = BtnDecrypt.IsEnabled = false;
            BtnCancel.IsEnabled = true;
        });
        try
        {
            var paths = WorkspacePathHelpers.RemoveNestedPaths(_rows.Select(r => r.FullPath).ToList());
            paths = new List<string>(new HashSet<string>(paths, StringComparer.OrdinalIgnoreCase));
            if (paths.Count == 0)
            {
                WriteLog("请先添加文件或文件夹。");
                return;
            }

            var password = GetPassword();
            if (string.IsNullOrWhiteSpace(password))
            {
                WriteLog("已取消：未选择有效密码文件或密码为空。");
                return;
            }

            var pwdPath = GetSelectedPwdFilePath();
            var pwdHash = TryPwdHash(pwdPath);
            WriteLog($"密码文件: {pwdPath ?? "(未选择)"}");
            WriteLog($"加密参数: {MapAlgorithm()}, PBKDF2={CryptoService.DefaultIterations}, AES={CryptoService.DefaultKeySizeBits}");
            bool inPlace = ChkOverwrite.IsChecked == true;
            var algorithm = MapAlgorithm();
            var encryptedExt = GetSelectedEncryptedExtension(algorithm);

            string commonOutputRoot = "";
            if (!inPlace)
            {
                string parent = WorkspacePathHelpers.GetCommonParentOnly(paths);
                if (string.IsNullOrEmpty(parent))
                    parent = Environment.CurrentDirectory;
                commonOutputRoot = Path.Combine(parent, Guid.NewGuid().ToString("N") + "_" + GetPwdStem() + "_output");
                Directory.CreateDirectory(commonOutputRoot);
                _lastNonInPlaceOutputRoot = commonOutputRoot;
                WriteLog($"输出目录: {commonOutputRoot}");
            }

            if (ChkPackExe.IsChecked == true)
            {
                if (!OperatingSystem.IsWindows())
                {
                    WriteLog("加密为 EXE 仅支持 Windows。");
                    return;
                }
                await EncryptPathsAsExeAsync(paths, password, pwdHash, algorithm, inPlace, commonOutputRoot, token);
                WriteLog("加密完成。");
                SetStatusSafe("加密完成。");
                return;
            }

            SetStatusSafe("执行加密中…");
            foreach (var source in paths)
            {
                token.ThrowIfCancellationRequested();
                if (!File.Exists(source) && !Directory.Exists(source)) continue;
                bool isDir = Directory.Exists(source);
                string outDir = inPlace
                    ? (isDir ? source : Path.GetDirectoryName(source)!)
                    : commonOutputRoot;

                var options = new FileEncryptorOptions
                {
                    SourcePath = source,
                    OutputRoot = outDir,
                    InPlace = inPlace,
                    Recursive = isDir && ChkRecursive.IsChecked == true,
                    RandomizeFileName = ChkRandomName.IsChecked == true,
                    RandomFileNameLength = 36,
                    RandomFileNameFormat = "hex",
                    Algorithm = algorithm,
                    Password = password,
                    Iterations = CryptoService.DefaultIterations,
                    AesKeySizeBits = 256,
                    Log = WriteLog,
                    DiscoveryProgress = CreateOperationDiscoveryProgress("加密"),
                    FileProgress = (p, t) => RunUi(() => SetStatusSafe($"执行加密中… ({p}/{t})")),
                    EncryptedExtension = encryptedExt,
                    PasswordFileHash = pwdHash
                };
                var enc = new FileEncryptor(options);
                RunUi(() => UpdateRowProgress(source, 0, decryptMode: false));
                var rowProgress = new RowProgress(this, source, decrypt: false);
                await Task.Run(() => enc.EncryptAsync(rowProgress, token));
                RunUi(() => UpdateRowProgress(source, 100, decryptMode: false));
                if (!isDir)
                {
                    var outPath = enc.GetExpectedOutputPath(source, encrypt: true);
                    if (File.Exists(outPath))
                        ReplacePathInList(source, outPath);
                }
            }
            WriteLog("加密完成。");
            SetStatusSafe("加密完成。");
        }
        catch (OperationCanceledException)
        {
            WriteLog("已取消。");
        }
        catch (Exception ex)
        {
            WriteLog("加密失败: " + ex.Message);
            SetStatusSafe("加密失败。");
        }
        finally
        {
            if (ReferenceEquals(_cts, cts))
                _cts = null;
            cts.Dispose();
            RunUi(() =>
            {
                BtnEncrypt.IsEnabled = BtnDecrypt.IsEnabled = true;
                BtnCancel.IsEnabled = false;
            });
        }
    }

    private async Task EncryptPathsAsExeAsync(
        IReadOnlyList<string> paths,
        string password,
        byte[]? passwordFileHash,
        CryptoAlgorithm algorithm,
        bool inPlace,
        string commonOutputRoot,
        CancellationToken token)
    {
        var templatePath = Environment.ProcessPath ?? "";
        if (!File.Exists(templatePath))
            throw new InvalidOperationException("无法获取当前程序路径，不能封装 EXE。");

        WriteLog("Windows EXE 封装模式：每个文件将生成独立可执行解密器。");
        foreach (var source in paths)
        {
            token.ThrowIfCancellationRequested();
            if (!File.Exists(source) && !Directory.Exists(source))
                continue;
            var isDirectory = Directory.Exists(source);
            var outputRoot = inPlace
                ? (isDirectory ? source : Path.GetDirectoryName(source)!)
                : commonOutputRoot;
            var files = await FileDiscoveryService.DiscoverAsync(
                source,
                isDirectory && ChkRecursive.IsChecked == true,
                CreateOperationDiscoveryProgress("加密"),
                token);
            if (files.Count == 0)
            {
                WriteLog($"没有可封装的文件: {source}");
                continue;
            }

            long totalBytes = files.Sum(file => SafeFileLength(file));
            long processedBytes = 0;
            var rowProgress = new RowProgress(this, source, decrypt: false);
            RunUi(() => UpdateRowProgress(source, 0, decryptMode: false));
            var completedFiles = 0;
            foreach (var file in files)
            {
                token.ThrowIfCancellationRequested();
                if (string.Equals(Path.GetFullPath(file), Path.GetFullPath(templatePath),
                        StringComparison.OrdinalIgnoreCase))
                {
                    WriteLog($"跳过正在运行的程序: {file}");
                    continue;
                }

                var outputPath = GetPackedExeOutputPath(file, source, isDirectory, outputRoot,
                    ChkRandomName.IsChecked == true);
                if (!inPlace && File.Exists(outputPath))
                {
                    WriteLog($"目标已存在，跳过: {outputPath}");
                    continue;
                }

                var fileLength = SafeFileLength(file);
                var currentLength = fileLength;
                var fileProgress = new Progress<double>(value =>
                {
                    var overall = totalBytes <= 0
                        ? (completedFiles + value) / files.Count
                        : (processedBytes + value * currentLength) / totalBytes;
                    rowProgress.Report(Math.Clamp(overall, 0, 1));
                });

                WriteLog($"开始封装 EXE: {file} -> {outputPath}");
                await WindowsExePacker.PackFileAsync(
                    file,
                    outputPath,
                    templatePath,
                    password,
                    algorithm,
                    CryptoService.DefaultIterations,
                    CryptoService.DefaultKeySizeBits,
                    passwordFileHash,
                    fileProgress,
                    WriteLog,
                    token);

                processedBytes += fileLength;
                completedFiles++;
                rowProgress.Report(totalBytes <= 0
                    ? (double)completedFiles / files.Count
                    : (double)processedBytes / totalBytes);

                if (inPlace && !string.Equals(Path.GetFullPath(file), Path.GetFullPath(outputPath),
                        StringComparison.OrdinalIgnoreCase))
                {
                    try { File.Delete(file); }
                    catch (Exception ex) { WriteLog($"删除源文件失败: {file} - {ex.Message}"); }
                }

                if (!isDirectory)
                    ReplacePathInList(source, outputPath);
            }

            RunUi(() => UpdateRowProgress(source, 100, decryptMode: false));
            SetStatusSafe($"执行加密中… {Path.GetFileName(source)}");
        }
    }

    private static string GetPackedExeOutputPath(
        string sourceFile,
        string sourceRoot,
        bool sourceIsDirectory,
        string outputRoot,
        bool randomName)
    {
        if (randomName)
            return Path.Combine(outputRoot, Guid.NewGuid().ToString("N") + ".exe");
        if (!sourceIsDirectory)
            return Path.Combine(outputRoot, Path.GetFileNameWithoutExtension(sourceFile) + ".exe");

        var relative = Path.GetRelativePath(sourceRoot, sourceFile);
        return Path.Combine(outputRoot, Path.ChangeExtension(relative, ".exe"));
    }

    private static long SafeFileLength(string path)
    {
        try { return new FileInfo(path).Length; }
        catch { return 0; }
    }

    private async Task RunDecryptAsync()
    {
        CancelRun();
        var cts = new CancellationTokenSource();
        _cts = cts;
        var token = cts.Token;
        RunUi(() =>
        {
            BtnEncrypt.IsEnabled = BtnDecrypt.IsEnabled = false;
            BtnCancel.IsEnabled = true;
        });
        try
        {
            bool inPlace = ChkOverwrite.IsChecked == true;
            var password = GetPassword();
            if (string.IsNullOrWhiteSpace(password))
            {
                WriteLog("已取消：未选择有效密码文件或密码为空。");
                return;
            }

            var pwdPath = GetSelectedPwdFilePath();
            var pwdHash = TryPwdHash(pwdPath);
            WriteLog($"密码文件: {pwdPath ?? "(未选择)"}");
            WriteLog("解密参数: 从加密文件头读取算法、迭代次数和密钥长度");
            var algorithm = MapAlgorithm();
            var encryptedExt = GetSelectedEncryptedExtension(algorithm);

            SetStatusSafe("执行解密中…");
            var totalDecrypted = 0;

            if (inPlace)
            {
                var paths = WorkspacePathHelpers.RemoveNestedPaths(_rows.Select(r => r.FullPath).ToList());
                paths = new List<string>(new HashSet<string>(paths, StringComparer.OrdinalIgnoreCase));
                if (paths.Count == 0)
                {
                    WriteLog("请先添加要解密的文件或文件夹。");
                    return;
                }
                foreach (var source in paths)
                {
                    token.ThrowIfCancellationRequested();
                    if (!File.Exists(source) && !Directory.Exists(source)) continue;
                    bool isDir = Directory.Exists(source);
                    string outDir = isDir ? source : Path.GetDirectoryName(source)!;
                    var options = new FileEncryptorOptions
                    {
                        SourcePath = source,
                        OutputRoot = outDir,
                        InPlace = true,
                        Recursive = isDir && ChkRecursive.IsChecked == true,
                        RandomizeFileName = false,
                        Algorithm = algorithm,
                        Password = password,
                        Iterations = CryptoService.DefaultIterations,
                        AesKeySizeBits = 256,
                        Log = WriteLog,
                        DiscoveryProgress = CreateOperationDiscoveryProgress("解密"),
                        FileProgress = (p, t) => RunUi(() => SetStatusSafe($"执行解密中… ({p}/{t})")),
                        EncryptedExtension = encryptedExt,
                        PasswordFileHash = pwdHash
                    };
                    var dec = new FileEncryptor(options);
                    RunUi(() => UpdateRowProgress(source, 0, decryptMode: true));
                    var rowProgress = new RowProgress(this, source, decrypt: true);
                    await Task.Run(() => dec.DecryptAsync(rowProgress, token));
                    totalDecrypted += dec.LastDecryptedFileCount;
                    if (dec.LastDecryptedFileCount > 0)
                    {
                        RunUi(() => UpdateRowProgress(source, 100, decryptMode: true));
                        if (!isDir)
                        {
                            var decPath = dec.GetExpectedOutputPath(source, encrypt: false);
                            if (File.Exists(decPath))
                                ReplacePathInList(source, decPath);
                        }
                    }
                    else
                    {
                        ResetRowProgress(source);
                    }
                }
            }
            else
            {
                if (string.IsNullOrEmpty(_lastNonInPlaceOutputRoot) || !Directory.Exists(_lastNonInPlaceOutputRoot))
                {
                    WriteLog("非覆盖解密：请先在本工作区执行一次加密（生成 *_output），或将输出目录手动加入列表后使用覆盖模式解密。");
                    return;
                }
                var source = _lastNonInPlaceOutputRoot;
                var options = new FileEncryptorOptions
                {
                    SourcePath = source,
                    OutputRoot = source,
                    InPlace = false,
                    Recursive = true,
                    RandomizeFileName = false,
                    Algorithm = algorithm,
                    Password = password,
                    Iterations = CryptoService.DefaultIterations,
                    AesKeySizeBits = 256,
                    Log = WriteLog,
                    DiscoveryProgress = CreateOperationDiscoveryProgress("解密"),
                    FileProgress = (p, t) => RunUi(() => SetStatusSafe($"执行解密中… ({p}/{t})")),
                    EncryptedExtension = encryptedExt,
                    PasswordFileHash = pwdHash
                };
                var row = FindRow(source);
                if (row != null)
                    RunUi(() => UpdateRowProgress(source, 0, decryptMode: true));
                IProgress<double> bulkProgress = row != null
                    ? new RowProgress(this, source, decrypt: true)
                    : new Progress<double>(_ => { });
                var dec = new FileEncryptor(options);
                await Task.Run(() => dec.DecryptAsync(bulkProgress, token));
                totalDecrypted += dec.LastDecryptedFileCount;
                if (row != null)
                {
                    if (dec.LastDecryptedFileCount > 0)
                        RunUi(() => UpdateRowProgress(source, 100, decryptMode: true));
                    else
                        ResetRowProgress(source);
                }
            }

            if (totalDecrypted > 0)
            {
                WriteLog("解密完成。");
                SetStatusSafe("解密完成。");
            }
            else
            {
                WriteLog("未发现可解密的加密文件或加密 EXE 载荷。");
                SetStatusSafe("未发现可解密文件");
            }
        }
        catch (OperationCanceledException)
        {
            WriteLog("已取消。");
        }
        catch (Exception ex)
        {
            WriteLog("解密失败: " + ex.Message);
            SetStatusSafe("解密失败。");
        }
        finally
        {
            if (ReferenceEquals(_cts, cts))
                _cts = null;
            cts.Dispose();
            RunUi(() =>
            {
                BtnEncrypt.IsEnabled = BtnDecrypt.IsEnabled = true;
                BtnCancel.IsEnabled = false;
            });
        }
    }

    private void CancelRun()
    {
        try { _cts?.Cancel(); } catch { }
    }

    private void ResetRowProgress(string source)
    {
        var row = FindRow(source);
        if (row == null)
            return;
        row.ProgressPercent = -1;
        row.ProgressLabel = "-";
        row.StatusText = "未发现加密文件";
    }

    private void WriteLog(string m)
    {
        if (string.IsNullOrEmpty(m)) return;
        var line = m.IndexOf(']') > 0 ? m : $"[{DateTime.Now:HH:mm:ss}] {m}";
        ProgramLog.Write(line);
        if (line.Contains("GCM 分块", StringComparison.Ordinal))
            return;
        _pendingUiLogs.Enqueue(line);
        if (Interlocked.Exchange(ref _logFlushScheduled, 1) == 0)
            Dispatcher.UIThread.Post(() => _logTimer.Start());
    }

    private void FlushUiLogs()
    {
        try
        {
            var builder = new StringBuilder();
            int count = 0;
            while (count < 200 && _pendingUiLogs.TryDequeue(out var queued))
            {
                builder.AppendLine(queued);
                count++;
            }
            if (count == 0) return;

            string updated = (_log.Text ?? "") + builder;
            if (updated.Length > MaxUiLogLength)
            {
                int newline = updated.IndexOf('\n', updated.Length - MaxUiLogLength);
                updated = newline >= 0 ? updated[(newline + 1)..] : updated[^MaxUiLogLength..];
            }
            _log.Text = updated;
            _log.CaretIndex = _log.Text.Length;
        }
        finally
        {
            Interlocked.Exchange(ref _logFlushScheduled, 0);
            if (_pendingUiLogs.IsEmpty)
                _logTimer.Stop();
            else if (Interlocked.Exchange(ref _logFlushScheduled, 1) == 0)
                _logTimer.Start();
        }
    }
}
