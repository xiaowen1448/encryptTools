using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EncryptTools.Desktop.Logging;

namespace EncryptTools.Desktop.Crypto;

internal static class WindowsExePacker
{
    public static async Task PackFileAsync(
        string sourcePath,
        string outputExePath,
        string templateExePath,
        string password,
        CryptoAlgorithm algorithm,
        int iterations,
        int keySizeBits,
        byte[]? passwordFileHash,
        IProgress<double>? progress,
        Action<string> log,
        CancellationToken cancellationToken)
    {
        var tempDirectory = Path.Combine(Path.GetTempPath(), "encryptTools_exe_" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(tempDirectory);
        var tempEncrypted = Path.Combine(tempDirectory, "payload.enc");
        try
        {
            var crypto = new CryptoService();
            await crypto.EncryptFileAsync(
                sourcePath,
                tempEncrypted,
                algorithm,
                password,
                iterations,
                keySizeBits,
                progress == null ? null : new ByteProgress(progress, new FileInfo(sourcePath).Length),
                cancellationToken,
                passwordFileHash,
                log);

            cancellationToken.ThrowIfCancellationRequested();
            EncryptTools.WindowsExePayload.WritePackedExe(
                templateExePath,
                outputExePath,
                tempEncrypted,
                "encryptTools Windows EXE payload",
                cancellationToken);
            ProgramLog.Write($"EXE 封装完成: {sourcePath} -> {outputExePath}");
        }
        finally
        {
            try { Directory.Delete(tempDirectory, recursive: true); } catch { }
        }
    }

    private sealed class ByteProgress : IProgress<long>
    {
        private readonly IProgress<double> _target;
        private readonly long _total;

        public ByteProgress(IProgress<double> target, long total)
        {
            _target = target;
            _total = Math.Max(1, total);
        }

        public void Report(long value) => _target.Report(Math.Clamp((double)value / _total, 0, 1));
    }
}
