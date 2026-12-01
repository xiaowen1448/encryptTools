using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using EncryptTools.Desktop.Ui;

namespace EncryptTools.Desktop.Input
{
    internal static class ImportGuard
    {
        public const int DefaultThreshold = 200;

        public static async Task<bool> ConfirmIfLargeAsync(Control owner, IReadOnlyList<string> paths)
        {
            if (paths.Count == 0)
                return false;

            long estimate = paths.Count;
            if (estimate <= DefaultThreshold)
            {
                foreach (var path in paths)
                {
                    if (Directory.Exists(path))
                        estimate += await Task.Run(() => CountUpTo(path, DefaultThreshold));
                    if (estimate > DefaultThreshold)
                        break;
                }
            }

            if (estimate <= DefaultThreshold)
                return true;

            var window = owner as Window ?? TopLevel.GetTopLevel(owner) as Window;
            if (window == null && App.Current?.ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
                window = desktop.MainWindow;
            if (window == null)
                return true;

            return await Messages.ConfirmAsync(
                window,
                "大批量导入确认",
                $"本次预计导入 {estimate} 个文件或路径，超过 {DefaultThreshold} 个。\n\n" +
                "一次性加载过多文件可能造成界面卡顿。建议分批导入，是否仍要继续？");
        }

        private static int CountUpTo(string directory, int limit)
        {
            int count = 0;
            try
            {
                foreach (var _ in Directory.EnumerateFiles(directory, "*", SearchOption.AllDirectories))
                {
                    count++;
                    if (count >= limit)
                        break;
                }
            }
            catch (UnauthorizedAccessException) { }
            catch (IOException) { }
            return count;
        }
    }
}
