using System;
using System.IO;
using System.Collections.Generic;
using System.Linq;
using System.Text;

namespace EncryptTools.Desktop.Logging
{
    internal static class ProgramLog
    {
        private static readonly object SyncRoot = new();
        private static readonly UTF8Encoding Utf8NoBom = new(false);

        public static string LogDirectory => Path.Combine(AppContext.BaseDirectory, "log");

        public static string[] GetLogFiles()
        {
            try
            {
                if (!Directory.Exists(LogDirectory))
                    return Array.Empty<string>();
                return Directory.GetFiles(LogDirectory, "encryptTools-*.log", SearchOption.TopDirectoryOnly)
                    .OrderByDescending(path => path, StringComparer.OrdinalIgnoreCase)
                    .ToArray();
            }
            catch
            {
                return Array.Empty<string>();
            }
        }

        public static List<LogEntry> ReadEntries(string[] files, string? category = null, string? keyword = null, int maxCount = 10000)
        {
            var result = new List<LogEntry>();
            if (files == null || files.Length == 0 || maxCount <= 0)
                return result;

            foreach (var file in files)
            {
                string[] lines;
                try
                {
                    using var stream = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                    using var reader = new StreamReader(stream, Utf8NoBom);
                    lines = reader.ReadToEnd().Split('\n');
                }
                catch
                {
                    continue;
                }

                for (var index = lines.Length - 1; index >= 0 && result.Count < maxCount; index--)
                {
                    var line = lines[index].TrimEnd('\r');
                    if (string.IsNullOrWhiteSpace(line))
                        continue;

                    var entry = ParseLine(line, file);
                    if (!string.IsNullOrEmpty(category) && category != "全部" &&
                        !string.Equals(entry.Category, category, StringComparison.OrdinalIgnoreCase))
                        continue;
                    if (!string.IsNullOrWhiteSpace(keyword) &&
                        !entry.Message.Contains(keyword, StringComparison.OrdinalIgnoreCase))
                        continue;
                    result.Add(entry);
                }

                if (result.Count >= maxCount)
                    break;
            }

            result.Reverse();
            return result;
        }

        public static void Write(string message)
        {
            if (string.IsNullOrWhiteSpace(message))
                return;
            try
            {
                string directory = LogDirectory;
                Directory.CreateDirectory(directory);
                string path = Path.Combine(directory, $"encryptTools-{DateTime.Now:yyyyMMdd}.log");
                string line = $"[{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff}] {message}{Environment.NewLine}";
                lock (SyncRoot)
                    File.AppendAllText(path, line, Utf8NoBom);
            }
            catch
            {
                // Logging must never interrupt encryption work.
            }
        }

        private static LogEntry ParseLine(string line, string sourceFile)
        {
            var timestamp = DateTime.MinValue;
            var message = line;
            if (line.Length > 26 && line[0] == '[' && line[25] == ']' &&
                DateTime.TryParseExact(line.Substring(1, 24), "yyyy-MM-dd HH:mm:ss.fff",
                    System.Globalization.CultureInfo.InvariantCulture,
                    System.Globalization.DateTimeStyles.None, out var parsed))
            {
                timestamp = parsed;
                message = line.Substring(26).TrimStart();
            }

            var category = Classify(message);
            return new LogEntry(timestamp, category, message, sourceFile);
        }

        private static string Classify(string message)
        {
            if (message.Contains("失败", StringComparison.OrdinalIgnoreCase) ||
                message.Contains("错误", StringComparison.OrdinalIgnoreCase) ||
                message.Contains("异常", StringComparison.OrdinalIgnoreCase) ||
                message.Contains("未处理", StringComparison.OrdinalIgnoreCase))
                return "错误";
            if (message.Contains("解密", StringComparison.OrdinalIgnoreCase))
                return "解密";
            if (message.Contains("加密", StringComparison.OrdinalIgnoreCase))
                return "加密";
            return "系统";
        }
    }

    internal sealed record LogEntry(DateTime Timestamp, string Category, string Message, string SourceFile);
}
