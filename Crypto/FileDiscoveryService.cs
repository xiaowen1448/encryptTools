using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace EncryptTools
{
    /// <summary>目录读取进度。TotalDirectories 在扫描期间持续增长，因此界面应优先展示计数而非百分比。</summary>
    public sealed class FileDiscoveryProgress
    {
        public long FilesFound { get; set; }
        public long BytesFound { get; set; }
        public long DirectoriesVisited { get; set; }
        public long DirectoriesPending { get; set; }
        public string? CurrentPath { get; set; }
    }

    /// <summary>
    /// 统一的文件发现服务。使用显式目录栈逐层读取，单个无权限目录不会中断整个任务，
    /// 并把耗时 IO 放到后台线程，避免桌面 UI 因大目录递归而卡死。
    /// </summary>
    public static class FileDiscoveryService
    {
        private const int ProgressIntervalMilliseconds = 250;

        public static Task<IReadOnlyList<string>> DiscoverAsync(
            string path,
            bool recursive,
            IProgress<FileDiscoveryProgress>? progress,
            CancellationToken cancellationToken)
        {
            return Task.Run<IReadOnlyList<string>>(
                () => Discover(path, recursive, progress, cancellationToken),
                cancellationToken);
        }

        public static IReadOnlyList<string> Discover(
            string path,
            bool recursive,
            IProgress<FileDiscoveryProgress>? progress,
            CancellationToken cancellationToken)
        {
            var files = new List<string>();
            if (File.Exists(path))
            {
                files.Add(Path.GetFullPath(path));
                Report(progress, 1, SafeLength(path), 0, 0, path);
                return files;
            }
            if (!Directory.Exists(path))
                return files;

            var pending = new Stack<string>();
            pending.Push(Path.GetFullPath(path));
            long bytes = 0;
            long visited = 0;
            var nextReport = Environment.TickCount;

            while (pending.Count > 0)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var directory = pending.Pop();
                visited++;

                try
                {
                    foreach (var file in Directory.EnumerateFiles(directory))
                    {
                        cancellationToken.ThrowIfCancellationRequested();
                        files.Add(file);
                        bytes += SafeLength(file);
                        if (unchecked(Environment.TickCount - nextReport) >= 0)
                        {
                            Report(progress, files.Count, bytes, visited, pending.Count, file);
                            nextReport = unchecked(Environment.TickCount + ProgressIntervalMilliseconds);
                        }
                    }
                }
                catch (UnauthorizedAccessException) { }
                catch (IOException) { }

                if (recursive)
                {
                    try
                    {
                        foreach (var child in Directory.EnumerateDirectories(directory))
                        {
                            cancellationToken.ThrowIfCancellationRequested();
                            pending.Push(child);
                        }
                    }
                    catch (UnauthorizedAccessException) { }
                    catch (IOException) { }
                }
            }

            Report(progress, files.Count, bytes, visited, 0, path);
            return files;
        }

        private static long SafeLength(string path)
        {
            try { return new FileInfo(path).Length; }
            catch { return 0; }
        }

        private static void Report(IProgress<FileDiscoveryProgress>? progress, long files, long bytes, long visited, long pending, string path)
        {
            progress?.Report(new FileDiscoveryProgress
            {
                FilesFound = files,
                BytesFound = bytes,
                DirectoriesVisited = visited,
                DirectoriesPending = pending,
                CurrentPath = path
            });
        }
    }
}
