using System;
using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using EncryptTools.Desktop.Logging;
using EncryptTools.Desktop.Ui;

namespace EncryptTools.Desktop.Views;

public partial class LogWorkspaceView : UserControl
{
    private readonly ObservableCollection<LogRowViewModel> _rows = new();
    private readonly DispatcherTimer _refreshTimer;

    public LogWorkspaceView()
    {
        InitializeComponent();
        LogGrid.ItemsSource = _rows;

        foreach (var category in new[] { "全部", "加密", "解密", "错误", "系统" })
            CbType.Items.Add(category);
        CbType.SelectedIndex = 0;

        LoadDateOptions();
        RefreshEntries();

        CbDate.SelectionChanged += (_, _) => RefreshEntries();
        CbType.SelectionChanged += (_, _) => RefreshEntries();
        TxtKeyword.KeyDown += (_, e) =>
        {
            if (e.Key == Key.Enter)
                RefreshEntries();
        };
        BtnRefresh.Click += (_, _) =>
        {
            LoadDateOptions();
            RefreshEntries();
        };
        BtnOpenFolder.Click += async (_, _) => await OpenLogDirectoryAsync();

        _refreshTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(3) };
        _refreshTimer.Tick += (_, _) =>
        {
            if (IsVisible)
                RefreshEntries();
        };
        Loaded += (_, _) => _refreshTimer.Start();
        Unloaded += (_, _) => _refreshTimer.Stop();
    }

    private void LoadDateOptions()
    {
        var selectedDate = (CbDate.SelectedItem as DateOption)?.Date;
        CbDate.Items.Clear();
        CbDate.Items.Add(new DateOption("全部日志", null));
        foreach (var file in ProgramLog.GetLogFiles())
        {
            var name = Path.GetFileNameWithoutExtension(file);
            var dateText = name.StartsWith("encryptTools-", StringComparison.OrdinalIgnoreCase)
                ? name["encryptTools-".Length..]
                : "";
            if (DateTime.TryParseExact(dateText, "yyyyMMdd", CultureInfo.InvariantCulture,
                    DateTimeStyles.None, out var date))
                CbDate.Items.Add(new DateOption(date.ToString("yyyy-MM-dd"), date));
        }

        var index = 0;
        if (selectedDate != null)
        {
            for (var itemIndex = 0; itemIndex < CbDate.Items.Count; itemIndex++)
            {
                if ((CbDate.Items[itemIndex] as DateOption)?.Date == selectedDate.Value.Date)
                {
                    index = itemIndex;
                    break;
                }
            }
        }
        CbDate.SelectedIndex = index;
    }

    private void RefreshEntries()
    {
        var date = (CbDate.SelectedItem as DateOption)?.Date;
        var category = CbType.SelectedItem as string;
        var keyword = TxtKeyword.Text?.Trim();
        var files = ProgramLog.GetLogFiles();
        if (date != null)
        {
            var suffix = $"encryptTools-{date.Value:yyyyMMdd}.log";
            files = files.Where(path => string.Equals(Path.GetFileName(path), suffix,
                StringComparison.OrdinalIgnoreCase)).ToArray();
        }

        var entries = ProgramLog.ReadEntries(files, category, keyword, 10000);
        _rows.Clear();
        foreach (var entry in entries)
            _rows.Add(new LogRowViewModel(entry));
        LblSummary.Text = $"共 {_rows.Count} 条记录 · 日志目录：{ProgramLog.LogDirectory}";
    }

    private async Task OpenLogDirectoryAsync()
    {
        try
        {
            Directory.CreateDirectory(ProgramLog.LogDirectory);
            Process.Start(new ProcessStartInfo
            {
                FileName = ProgramLog.LogDirectory,
                UseShellExecute = true
            });
        }
        catch (Exception ex)
        {
            if (TopLevel.GetTopLevel(this) is Window owner)
                await Messages.ShowAsync(owner, "错误", "打开日志目录失败：" + ex.Message);
        }
    }

    private sealed record DateOption(string Label, DateTime? Date)
    {
        public override string ToString() => Label;
    }

    private sealed class LogRowViewModel
    {
        public LogRowViewModel(LogEntry entry)
        {
            Category = entry.Category;
            Message = entry.Message;
            TimestampText = entry.Timestamp == DateTime.MinValue
                ? "—"
                : entry.Timestamp.ToString("yyyy-MM-dd HH:mm:ss.fff", CultureInfo.InvariantCulture);
        }

        public string TimestampText { get; }
        public string Category { get; }
        public string Message { get; }
    }
}
