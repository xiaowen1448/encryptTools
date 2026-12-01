using System;
using System.IO;
using System.Text;

namespace EncryptTools.Desktop.Logging
{
    internal static class ProgramLog
    {
        private static readonly object SyncRoot = new();
        private static readonly UTF8Encoding Utf8NoBom = new(false);

        public static void Write(string message)
        {
            if (string.IsNullOrWhiteSpace(message))
                return;
            try
            {
                string directory = Path.Combine(AppContext.BaseDirectory, "log");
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
    }
}
