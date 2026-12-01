using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Threading;
using System.Threading.Tasks;

namespace EncryptTools
{
    public class FileEncryptorOptions
    {
        public required string SourcePath { get; set; }
        public required string OutputRoot { get; set; }
        public bool InPlace { get; set; }
        public bool Recursive { get; set; }
        public bool RandomizeFileName { get; set; }
        public int RandomFileNameLength { get; set; } = 36;  // ← 新增：可配置长度

        // 说明：随机文件名长度
        // 默认值：16
        // 类型：int
        // 有效范围：1-255 (Windows 文件名限制)
        // 推荐值：
        // 8 - 短名，低安全性
        // 16 - 中等，推荐默认
        // 24 - 较长，高安全性
        // 32 - 完整GUID十六进制  
        //36-完整GUID格式（含连字符）✅ 可以用
        //64- 超长名气，最高安全性    
        public string RandomFileNameFormat { get; set; } = "hex";  // ← 新增：格式选择 (hex/alphanumeric/guid)
        public CryptoAlgorithm Algorithm { get; set; }
        public required string Password { get; set; }
        public int Iterations { get; set; } = CryptoService.DefaultIterations;
        public int AesKeySizeBits { get; set; } = 256;
        public required Action<string> Log { get; set; }
    /// <summary>
    /// 当按文件批量处理时，上报已处理的文件数量与总文件数：Action&lt;processedFiles, totalFiles&gt;
    /// 回调可能在后台线程调用；若需要更新 UI 请在回调内做线程切换。
    /// </summary>
    public Action<long, long>? FileProgress { get; set; }
        /// <summary>扫描目录阶段的进度。用于在真正加解密前展示已读取文件数和大小。</summary>
        public IProgress<FileDiscoveryProgress>? DiscoveryProgress { get; set; }
        /// <summary>自定义加密后缀名（例如 .enc1 / .enc2），若为空则根据算法自动推导。</summary>
        public string? EncryptedExtension { get; set; }
        /// <summary>所选 .pwd 文件的 SHA256 指纹，用于确保“pwd 文件唯一对应解密”。</summary>
        public byte[]? PasswordFileHash { get; set; }
    }

    public class FileEncryptor
    {
        private readonly FileEncryptorOptions _options;
        private readonly CryptoService _crypto;
        private static readonly string[] KnownEncryptedExtensions = new[] { ".enc1", ".enc2" };

        /// <summary>
        /// 随机文件名模式下，每次生成新名；EncryptAsync 内与 UI 随后调用的 GetExpectedOutputPath 必须返回同一路径，否则列表无法更新且解密找不到文件。
        /// </summary>
        private readonly Dictionary<string, string> _randomEncryptOutBySourceKey = new(StringComparer.OrdinalIgnoreCase);

        /// <summary>
        /// 解密成功后「加密文件路径 → 最终落盘路径」（含还原原始文件名后的路径）。DecryptAsync 结束后供 GetExpectedOutputPath 与 UI 刷新列表一致。
        /// </summary>
        private readonly Dictionary<string, string> _finalDecryptOutByEncryptedSourceKey = new(StringComparer.OrdinalIgnoreCase);

        public FileEncryptor(FileEncryptorOptions options)
        {
            _options = options;
            _crypto = new CryptoService();
        }

        public int LastDecryptedFileCount { get; private set; }

        /// <summary>与内部加密/解密输出路径一致，供 UI 在完成后刷新文件列表。</summary>
        public string GetExpectedOutputPath(string sourceFile, bool encrypt) => GetOutputFilePath(sourceFile, encrypt);

        public async Task EncryptAsync(IProgress<double> progress, CancellationToken ct)
        {
            var files = (await FileDiscoveryService.DiscoverAsync(
                _options.SourcePath, _options.Recursive, _options.DiscoveryProgress, ct).ConfigureAwait(false)).ToList();
            long totalBytes = files.Sum(f => new FileInfo(f).Length);
            _options.Log?.Invoke($"加密任务开始: 发现 {files.Count} 个文件，总计 {totalBytes} 字节");
            long processed = 0;

            // 单 exe 兼容：选 GCM 时，未装 .NET 8 自动用 CBC；已装 .NET 8 则用 GcmRunner（或本进程 net8）
            CryptoAlgorithm effectiveAlgo = _options.Algorithm;
            bool useGcmRunner = false;
            if (_options.Algorithm == CryptoAlgorithm.AesGcm && !RuntimeHelper.IsNet8OrHigher)
            {
                if (RuntimeHelper.IsNet8InstalledOnMachine)
                    useGcmRunner = true;
                else
                {
                    effectiveAlgo = CryptoAlgorithm.AesCbc;
                    _options.Log?.Invoke("本机未安装 .NET 8，已自动使用 AES-128-CBC。");
                }
            }

            long totalFiles = files.Count;
            long processedFiles = 0;
            // 初始上报 0
            try { _options.FileProgress?.Invoke(0, totalFiles); } catch { }

            foreach (var file in files)
            {
                try
                {
                    ct.ThrowIfCancellationRequested();
                    if (CryptoService.IsWxEncryptedFile(file))
                    {
                        _options.Log?.Invoke($"已加密，跳过: {file}");
                        continue;
                    }
                    var outFile = GetOutputFilePath(file, encrypt: true);
                    if (!_options.InPlace && File.Exists(outFile))
                    {
                        _options.Log?.Invoke($"已加密，跳过: {file}");
                        continue;
                    }
                    Directory.CreateDirectory(Path.GetDirectoryName(outFile)!);
                    _options.Log?.Invoke($"加密: {file} -> {outFile}");
                    try
                    {
                        if (useGcmRunner)
                        {
                            long currentFileLen = new FileInfo(file).Length;
                            IProgress<double> gcmProgress = progress == null ? null : new GcmToOverallProgress(progress, () => processed, totalBytes, currentFileLen);
                            bool ok = await GcmRunner.EncryptAsync(file, outFile, _options.Password, gcmProgress, _options.Log, ct, _options.PasswordFileHash).ConfigureAwait(false);
                            if (!ok)
                            {
                                _options.Log?.Invoke($"加密失败，跳过: {file}（GCM 执行失败，可改用 AES-128-CBC）");
                                continue;
                            }
                            processed += currentFileLen;
                            progress?.Report(totalBytes == 0 ? 1.0 : (double)processed / totalBytes);
                        }
                        else
                        {
                            int lastPct = -1;
                            await _crypto.EncryptFileAsync(file, outFile, effectiveAlgo, _options.Password, _options.Iterations, _options.AesKeySizeBits, new Progress<long>(bytes =>
                            {
                                processed += bytes;
                                int pct = totalBytes == 0 ? 0 : Math.Min(100, (int)((double)processed / totalBytes * 100));
                                if (pct != lastPct) { lastPct = pct; progress?.Report(pct / 100.0); }
                            }), ct, _options.PasswordFileHash, _options.Log);
                        }
                    }
                    catch (IOException ioEx) when (IsSharingViolation(ioEx))
                    {
                        if (TryForceUnlockFile(file, ioEx))
                        {
                            if (useGcmRunner)
                            {
                                long retryFileLen = new FileInfo(file).Length;
                                IProgress<double> gcmProgressRetry = progress == null ? null : new GcmToOverallProgress(progress, () => processed, totalBytes, retryFileLen);
                                bool ok = await GcmRunner.EncryptAsync(file, outFile, _options.Password, gcmProgressRetry, _options.Log, ct, _options.PasswordFileHash).ConfigureAwait(false);
                                if (!ok) { _options.Log?.Invoke($"仍被占用或失败，跳过: {file}"); continue; }
                                processed += retryFileLen;
                                progress?.Report(totalBytes == 0 ? 1.0 : (double)processed / totalBytes);
                            }
                            else
                            {
                                int lastPctRetry = -1;
                                await _crypto.EncryptFileAsync(file, outFile, effectiveAlgo, _options.Password, _options.Iterations, _options.AesKeySizeBits, new Progress<long>(bytes =>
                                {
                                    processed += bytes;
                                    int pct = totalBytes == 0 ? 0 : Math.Min(100, (int)((double)processed / totalBytes * 100));
                                    if (pct != lastPctRetry) { lastPctRetry = pct; progress?.Report(pct / 100.0); }
                                }), ct, _options.PasswordFileHash, _options.Log);
                            }
                        }
                        else
                        {
                            _options.Log?.Invoke($"仍被占用，跳过: {file}");
                            continue;
                        }
                    }
                    catch (UnauthorizedAccessException uaEx)
                    {
                        _options.Log?.Invoke($"无权限访问，跳过: {file} - {uaEx.Message}");
                        continue;
                    }
                    catch (OperationCanceledException)
                    {
                        throw;
                    }
                    catch (Exception ex)
                    {
                        _options.Log?.Invoke($"加密失败，跳过: {file} - {ex.Message}");
                        continue;
                    }

                    if (_options.InPlace)
                    {
                        try
                        {
                            TryDeleteSourceFileWithForce(file);
                        }
                        catch (Exception ex)
                        {
                            _options.Log?.Invoke($"删除源文件失败: {file} - {ex.Message}");
                        }
                    }
                }
                finally
                {
                    try { Interlocked.Increment(ref processedFiles); } catch { }
                    try { _options.FileProgress?.Invoke(processedFiles, totalFiles); } catch { }
                }
            }
            _options.Log?.Invoke($"加密任务结束: 已处理 {processedFiles}/{totalFiles} 个文件");
        }

        public async Task DecryptAsync(IProgress<double> progress, CancellationToken ct)
        {
            _finalDecryptOutByEncryptedSourceKey.Clear();
            LastDecryptedFileCount = 0;
            var files = (await FileDiscoveryService.DiscoverAsync(
                    _options.SourcePath, _options.Recursive, _options.DiscoveryProgress, ct).ConfigureAwait(false))
                .Where(IsDecryptableFile)
                .ToList();

            long totalBytes = files.Sum(f => new FileInfo(f).Length);
            _options.Log?.Invoke($"解密任务开始: 发现 {files.Count} 个文件，总计 {totalBytes} 字节");

            long totalFiles = files.Count;
            long processedFiles = 0;
            var decryptedFiles = 0;
            try { _options.FileProgress?.Invoke(0, totalFiles); } catch { }

            foreach (var file in files)
            {
                string? payloadTemp = null;
                try
                {
                    ct.ThrowIfCancellationRequested();
                    var decryptInput = file;
                    if (IsExecutablePayload(file))
                    {
                        payloadTemp = Path.Combine(Path.GetTempPath(), "encryptTools_payload_" + Guid.NewGuid().ToString("N") + ".enc");
                        WindowsExePayload.ExtractPayload(file, payloadTemp, out _, ct);
                        decryptInput = payloadTemp;
                        _options.Log?.Invoke($"识别到加密 EXE 载荷: {file}");
                    }
                    var currentFileLength = new FileInfo(decryptInput).Length;
                    try
                    {
                        CryptoService.PeekEncryptedFileInfo(decryptInput);
                    }
                    catch (InvalidDataException)
                    {
                        _options.Log?.Invoke($"跳过（不是有效加密文件）: {file}");
                        continue;
                    }
                    catch (Exception)
                    {
                        _options.Log?.Invoke($"跳过（文件未加密或无法解密）: {file}");
                        continue;
                    }

                    var outFile = GetOutputFilePath(file, encrypt: false);
                    if (File.Exists(outFile) && !PathsEqual(file, outFile))
                        outFile = GetNonConflictingPath(outFile);
                    Directory.CreateDirectory(Path.GetDirectoryName(outFile)!);
                    // 先解密到临时文件，只有成功才替换为最终输出，避免密码错误时生成垃圾文件
                    var tmpOutFile = outFile + ".decrypting.tmp";
                    try { if (File.Exists(tmpOutFile)) File.Delete(tmpOutFile); } catch { }
                    _options.Log?.Invoke($"解密: {file} -> {outFile}");
                    CryptoService.DecryptResult? result = null;
                    string? peekedOriginalName = null;
                    bool usedGcmRunner = false;

                    try
                    {
                        CryptoAlgorithm peekAlg = CryptoAlgorithm.AesCbc;
                        try
                        {
                            var (alg, origName) = CryptoService.PeekEncryptedFileInfo(decryptInput);
                            peekAlg = alg;
                            peekedOriginalName = origName;
                        }
                        catch { }

                        if (peekAlg == CryptoAlgorithm.AesGcm && !RuntimeHelper.IsNet8OrHigher && RuntimeHelper.IsNet8InstalledOnMachine)
                        {
                            IProgress<double> gcmDecProgress = progress == null ? null : new GcmToOverallProgress(progress, () => decryptedFiles, totalFiles, 1);
                            bool ok = await GcmRunner.DecryptAsync(decryptInput, tmpOutFile, _options.Password, gcmDecProgress, _options.Log, ct).ConfigureAwait(false);
                            if (ok)
                            {
                                result = new CryptoService.DecryptResult { OriginalFileName = peekedOriginalName };
                                usedGcmRunner = true;
                            }
                            else
                            {
                                // GCM 子进程失败：通常是密码错误或执行失败。按“先校验密码”要求直接终止本次解密。
                                _options.Log?.Invoke($"解密失败：密码错误或解密失败: {file}");
                                throw new CryptographicException("GCM decrypt failed (wrong password or runner error).");
                            }
                        }
                        else if (peekAlg == CryptoAlgorithm.AesGcm && !RuntimeHelper.IsNet8OrHigher && !RuntimeHelper.IsNet8InstalledOnMachine)
                        {
                            _options.Log?.Invoke($"跳过: {file} - 该文件为 AES-GCM 加密，本机未安装 .NET 8 无法解密。");
                            continue;
                        }

                        if (!usedGcmRunner)
                        {
                            int lastPct = -1;
                            result = await _crypto.DecryptFileAsync(decryptInput, tmpOutFile, _options.Password, new Progress<long>(bytes =>
                            {
                                var fileFraction = currentFileLength <= 0 ? 1 : Math.Clamp((double)bytes / currentFileLength, 0, 1);
                                var overall = totalFiles <= 0 ? 1 : (decryptedFiles + fileFraction) / totalFiles;
                                int pct = Math.Min(100, (int)(overall * 100));
                                if (pct != lastPct) { lastPct = pct; progress?.Report(pct / 100.0); }
                            }), ct, _options.PasswordFileHash, _options.Log);
                        }
                    }
                    catch (IOException ioEx) when (IsSharingViolation(ioEx))
                    {
                        if (TryForceUnlockFile(file, ioEx))
                        {
                            int lastPctRetry = -1;
                            result = await _crypto.DecryptFileAsync(decryptInput, tmpOutFile, _options.Password, new Progress<long>(bytes =>
                            {
                                var fileFraction = currentFileLength <= 0 ? 1 : Math.Clamp((double)bytes / currentFileLength, 0, 1);
                                var overall = totalFiles <= 0 ? 1 : (decryptedFiles + fileFraction) / totalFiles;
                                int pct = Math.Min(100, (int)(overall * 100));
                                if (pct != lastPctRetry) { lastPctRetry = pct; progress?.Report(pct / 100.0); }
                            }), ct, _options.PasswordFileHash, _options.Log);
                        }
                        else
                        {
                            _options.Log?.Invoke($"仍被占用，跳过: {file}");
                            continue;
                        }
                    }
                    catch (CryptographicException cex)
                    {
                        try { if (File.Exists(tmpOutFile)) File.Delete(tmpOutFile); } catch { }
                        _options.Log?.Invoke($"密码错误，解密已取消: {file} - {cex.Message}");
                        throw;
                    }
                    catch (UnauthorizedAccessException uaEx)
                    {
                        _options.Log?.Invoke($"无权限访问，跳过: {file} - {uaEx.Message}");
                        continue;
                    }
                    catch (OperationCanceledException)
                    {
                        throw;
                    }
                    catch (Exception ex)
                    {
                        _options.Log?.Invoke($"解密失败，跳过: {file} - {ex.Message}");
                        continue;
                    }

                    if (new FileInfo(tmpOutFile).Length == 0)
                    {
                        _options.Log?.Invoke($"解密结果为空，已保留源文件: {file}");
                        try { File.Delete(tmpOutFile); } catch { }
                        continue;
                    }

                    // 到这里表示解密成功：原子替换临时文件为最终输出，避免先删除源文件后移动失败。
                    try
                    {
                        File.Move(tmpOutFile, outFile, overwrite: true);
                    }
                    catch
                    {
                        // 若 move 失败则尽量保留临时文件，避免丢失已解密数据
                        throw;
                    }

                    // 自动还原原始文件名
                    if (!string.IsNullOrWhiteSpace(result?.OriginalFileName))
                    {
                        try
                        {
                            var targetDir = Path.GetDirectoryName(outFile)!;
                            var restoredName = SanitizeFileName(result!.OriginalFileName);
                            if (!string.Equals(restoredName, result!.OriginalFileName, StringComparison.Ordinal))
                            {
                                _options.Log?.Invoke($"原始文件名包含空格或特殊字符，已更正为: {restoredName}");
                            }
                            var desired = Path.Combine(targetDir, restoredName);
                            if (File.Exists(desired) && !PathsEqual(desired, outFile))
                                desired = GetNonConflictingPath(desired);
                            if (outFile != desired)
                            {
                                File.Move(outFile, desired);
                                _options.Log?.Invoke($"已恢复原始文件名: {Path.GetFileName(desired)}");
                                outFile = desired;
                                _options.Log?.Invoke($"最终输出文件: {desired}");
                            }
                        }
                        catch (Exception ex)
                        {
                            _options.Log?.Invoke($"恢复原始文件名失败: {ex.Message}");
                        }
                    }

                    try
                    {
                        _finalDecryptOutByEncryptedSourceKey[NormalizeSourceKey(file)] = Path.GetFullPath(outFile);
                    }
                    catch { /* ignore */ }
                    decryptedFiles++;
                    LastDecryptedFileCount = decryptedFiles;
                    if (totalFiles > 0)
                        progress?.Report(Math.Min(1.0, (double)decryptedFiles / totalFiles));

                    if (_options.InPlace)
                    {
                        try
                        {
                            if (PathsEqual(file, outFile))
                            {
                                _options.Log?.Invoke($"解密结果已替换源文件: {outFile}");
                            }
                            else if (File.Exists(outFile) && new FileInfo(outFile).Length > 0)
                            {
                                TryDeleteSourceFileWithForce(file, isEncryptedSource: true);
                            }
                            else
                            {
                                _options.Log?.Invoke($"解密输出文件缺失或为空，已保留源加密文件: {file}");
                            }
                        }
                        catch (Exception ex)
                        {
                            _options.Log?.Invoke($"删除源加密文件失败: {file} - {ex.Message}");
                        }
                    }
                    else
                    {
                        try
                        {
                            if (!PathsEqual(file, outFile) && File.Exists(outFile) && new FileInfo(outFile).Length > 0 && File.Exists(file))
                            {
                                TryDeleteSourceFileWithForce(file, isEncryptedSource: true);
                            }
                        }
                        catch (Exception ex)
                        {
                            _options.Log?.Invoke($"删除源加密文件失败: {file} - {ex.Message}");
                        }
                    }
                }
                finally
                {
                    if (payloadTemp != null)
                    {
                        try { if (File.Exists(payloadTemp)) File.Delete(payloadTemp); } catch { }
                    }
                    try { Interlocked.Increment(ref processedFiles); } catch { }
                    try { _options.FileProgress?.Invoke(processedFiles, totalFiles); } catch { }
                }
            }
            _options.Log?.Invoke($"解密任务结束: 成功 {decryptedFiles} 个，已扫描 {processedFiles}/{totalFiles} 个文件");
            if (decryptedFiles == 0)
                _options.Log?.Invoke("未发现可解密的加密文件或加密 EXE 载荷。");
        }

        [Obsolete("Use FileDiscoveryService.DiscoverAsync so directory IO does not block the UI thread.")]
        private List<string> CollectFiles(string path, bool recursive)
        {
            return FileDiscoveryService.Discover(path, recursive, null, CancellationToken.None).ToList();
        }

        private string GetOutputFilePath(string source, bool encrypt)
        {
            if (encrypt && _options.RandomizeFileName)
            {
                var key = NormalizeSourceKey(source);
                if (_randomEncryptOutBySourceKey.TryGetValue(key, out var memo))
                    return memo;
            }

            if (!encrypt)
            {
                var decKey = NormalizeSourceKey(source);
                if (_finalDecryptOutByEncryptedSourceKey.TryGetValue(decKey, out var finalDec))
                    return finalDec;
            }

            string result;
            if (_options.InPlace)
            {
                if (encrypt)
                {
                    var dir = Path.GetDirectoryName(source)!;
                    var ext = string.IsNullOrWhiteSpace(_options.EncryptedExtension)
                        ? GetEncryptedExtension(_options.Algorithm)
                        : _options.EncryptedExtension!;
                    // ← 使用可配置的长度和格式
                    var name = _options.RandomizeFileName 
                        ? GenerateRandomName(_options.RandomFileNameLength, _options.RandomFileNameFormat)
                        : Path.GetFileName(source);
                    result = Path.Combine(dir, name + ext);
                }
                else
                {
                    result = DeriveDecryptedName(source);
                }
            }
            else
            {
                var root = _options.OutputRoot ?? Path.Combine(Path.GetDirectoryName(source)!, "output");
                var relative = MakeRelativeToRoot(source);
                var targetDir = Path.Combine(root, Path.GetDirectoryName(relative) ?? string.Empty);
                var fileName = Path.GetFileName(source);
                var ext = string.IsNullOrWhiteSpace(_options.EncryptedExtension)
                    ? GetEncryptedExtension(_options.Algorithm)
                    : _options.EncryptedExtension!;
                var outName = encrypt
                    ? (_options.RandomizeFileName 
                        ? GenerateRandomName(_options.RandomFileNameLength, _options.RandomFileNameFormat)
                        : fileName) + ext
                    : DeriveDecryptedName(fileName);
                result = Path.Combine(targetDir, outName);
            }

            if (encrypt && _options.RandomizeFileName)
                _randomEncryptOutBySourceKey[NormalizeSourceKey(source)] = result;

            return result;
        }

        private static string NormalizeSourceKey(string path)
        {
            try { return Path.GetFullPath(path); }
            catch { return path; }
        }

        private string MakeRelativeToRoot(string path)
        {
            if (File.Exists(_options.SourcePath))
            {
                return Path.GetFileName(path);
            }
            var root = Path.GetFullPath(_options.SourcePath).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            var full = Path.GetFullPath(path);
            if (full.StartsWith(root, StringComparison.OrdinalIgnoreCase))
            {
                return full.Substring(root.Length);
            }
            return Path.GetFileName(path);
        }

        private string DeriveDecryptedName(string encryptedName)
        {
            if (!string.IsNullOrWhiteSpace(_options.EncryptedExtension))
            {
                var ext = _options.EncryptedExtension!.Trim();
                if (ext.Length > 0 && encryptedName.EndsWith(ext, StringComparison.OrdinalIgnoreCase))
                    return encryptedName.Substring(0, encryptedName.Length - ext.Length);
            }
            if (encryptedName.EndsWith(".enc2", StringComparison.OrdinalIgnoreCase))
                return encryptedName.Substring(0, encryptedName.Length - 5);
            if (encryptedName.EndsWith(".enc1", StringComparison.OrdinalIgnoreCase))
                return encryptedName.Substring(0, encryptedName.Length - 5);
            return encryptedName;
        }

        private static string GetEncryptedExtension(CryptoAlgorithm alg)
        {
            return alg == CryptoAlgorithm.AesGcm ? ".enc2" : ".enc1";
        }

        // ====== 改进的随机文件名生成方法 ======
        private static string GenerateRandomName(int length, string format = "hex")
        {
            // 验证长度
            if (length <= 0) length = 16; // 默认长度

            // 支持特殊长度
            switch (length)
            {
                case 8:
                    // 短名，低安全性
                    return format.ToLower() == "alphanumeric" ? GenerateAlphanumericName(8) : GenerateHexName(8);
                case 16:
                    // 推荐默认
                    return format.ToLower() == "alphanumeric" ? GenerateAlphanumericName(16) : GenerateHexName(16);
                case 24:
                    // 高安全性
                    return format.ToLower() == "alphanumeric" ? GenerateAlphanumericName(24) : GenerateHexName(24);
                case 32:
                    // 完整GUID十六进制
                    return GenerateHexName(32);
                case 36:
                    // 完整GUID格式（含连字符）
                    return Guid.NewGuid().ToString();
                case 64:
                    // 超长名气，最高安全性
                    return format.ToLower() == "alphanumeric" ? GenerateAlphanumericName(64) : GenerateHexName(64);
                default:
                    // 其它长度按格式生成
                    if (format.ToLower() == "guid" && length >= 36)
                        return Guid.NewGuid().ToString();
                    return format.ToLower() == "alphanumeric" ? GenerateAlphanumericName(length) : GenerateHexName(length);
            }
        }

        /// <summary>
        /// 生成十六进制随机名称（最安全）
        /// 字符集：0-9, a-f
        /// </summary>
        private static string GenerateHexName(int length)
        {
            // 生成任意长度的十六进制字符串
            var bytesLen = (length + 1) / 2; // 每字节2位hex
            var bytes = new byte[bytesLen];
            using (var rng = System.Security.Cryptography.RandomNumberGenerator.Create())
            {
                rng.GetBytes(bytes);
            }
            var hex = BitConverter.ToString(bytes).Replace("-", string.Empty);
            return hex.Length > length ? hex.Substring(0, length) : hex;
        }

        /// <summary>
        /// 生成字母数字随机名称
        /// 字符集：A-Z, a-z, 0-9
        /// </summary>
        private static string GenerateAlphanumericName(int length)
        {
            const string chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
            var random = new Random();
            return new string(Enumerable.Range(0, length)
                .Select(_ => chars[random.Next(chars.Length)])
                .ToArray());
        }

        /// <summary>
        /// 生成GUID格式的随机名称
        /// 如果长度 >= 36，返回完整 GUID 格式（含连字符）
        /// 否则返回十六进制名称
        /// </summary>
        private static string GenerateGuidName(int length)
        {
            if (length >= 36)
            {
                return Guid.NewGuid().ToString();  // xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx
            }
            return GenerateHexName(length);
        }

        private static bool PathsEqual(string first, string second)
        {
            var comparison = OperatingSystem.IsWindows()
                ? StringComparison.OrdinalIgnoreCase
                : StringComparison.Ordinal;
            return string.Equals(Path.GetFullPath(first), Path.GetFullPath(second), comparison);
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

        private static string SanitizeFileName(string name)
        {
            var invalid = Path.GetInvalidFileNameChars();
            var sb = new System.Text.StringBuilder(name.Length);
            foreach (var ch in name)
            {
                sb.Append(invalid.Contains(ch) ? '_' : ch);
            }

            var cleaned = sb.ToString();
            cleaned = cleaned.TrimEnd(' ', '.');
            if (string.IsNullOrWhiteSpace(cleaned))
            {
                cleaned = $"file_{Guid.NewGuid().ToString("N").Substring(0, 8)}";
            }

            var reserved = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                "CON","PRN","AUX","NUL",
                "COM1","COM2","COM3","COM4","COM5","COM6","COM7","COM8","COM9",
                "LPT1","LPT2","LPT3","LPT4","LPT5","LPT6","LPT7","LPT8","LPT9"
            };
            var baseName = Path.GetFileNameWithoutExtension(cleaned);
            var ext = Path.GetExtension(cleaned);
            if (reserved.Contains(baseName))
            {
                baseName = baseName + "_";
            }

            const int maxBaseLen = 150;
            if (baseName.Length > maxBaseLen)
            {
                baseName = baseName.Substring(0, maxBaseLen);
            }

            return baseName + ext;
        }

        private bool IsEncryptedFile(string path)
        {
            return IsDecryptableFile(path);
        }

        private static bool IsDecryptableFile(string path)
        {
            return CryptoService.IsWxEncryptedFile(path) || IsExecutablePayload(path);
        }

        private static bool IsExecutablePayload(string path)
        {
            return OperatingSystem.IsWindows() &&
                   string.Equals(Path.GetExtension(path), ".exe", StringComparison.OrdinalIgnoreCase) &&
                   WindowsExePayload.HasPayload(path);
        }

        private static bool IsSharingViolation(Exception ex)
        {
            try
            {
                int hr = Marshal.GetHRForException(ex);
                // 0x20: ERROR_SHARING_VIOLATION, 0x21: ERROR_LOCK_VIOLATION
                const int ERROR_SHARING_VIOLATION = unchecked((int)0x80070020);
                const int ERROR_LOCK_VIOLATION = unchecked((int)0x80070021);
                return hr == ERROR_SHARING_VIOLATION || hr == ERROR_LOCK_VIOLATION;
            }
            catch { return false; }
        }

        private bool TryForceUnlockFile(string file, Exception ex)
        {
            _options.Log?.Invoke($"源文件被占用：{ex.Message}");
            try
            {
                if (Compat.IsWindows())
                {
                    if (WindowsFileLockKiller.TryKillLockingProcesses(file, _options.Log, out var killed))
                    {
                        _options.Log?.Invoke($"已结束占用进程数量: {killed.Count}，重试处理中…");
                        return true;
                    }
                    _options.Log?.Invoke("未找到占用进程或无权限结束，占用仍存在。");
                    return false;
                }
            }
            catch (Exception e)
            {
                _options.Log?.Invoke("强制解锁失败: " + e.Message);
            }
            return false;
        }

        private void TryDeleteSourceFileWithForce(string file, bool isEncryptedSource = false)
        {
            string label = isEncryptedSource ? "源加密文件" : "源文件";
            try
            {
                // 先去只读属性（常见导致 Access denied）
                try
                {
                    var attr = File.GetAttributes(file);
                    if ((attr & FileAttributes.ReadOnly) != 0)
                    {
                        File.SetAttributes(file, attr & ~FileAttributes.ReadOnly);
                    }
                }
                catch { }

                File.Delete(file);
                _options.Log?.Invoke($"已删除{label}: {file}");
                return;
            }
            catch (IOException ioEx) when (IsSharingViolation(ioEx))
            {
                // 被占用：尝试强制结束占用进程后再删
                if (TryForceUnlockFile(file, ioEx))
                {
                    try
                    {
                        File.Delete(file);
                        _options.Log?.Invoke($"已删除{label}: {file}");
                        return;
                    }
                    catch (Exception ex2)
                    {
                        _options.Log?.Invoke($"结束占用进程后仍无法删除{label}: {file} - {ex2.Message}");
                    }
                }
                _options.Log?.Invoke($"无法删除{label}（被占用），已保留: {file}");
            }
            catch (UnauthorizedAccessException uaEx)
            {
                // 权限不足/系统保护：也尝试结束占用进程再删一次
                _options.Log?.Invoke($"删除{label}被拒绝访问: {file} - {uaEx.Message}");
                if (Compat.IsWindows())
                {
                    try { WindowsFileLockKiller.TryKillLockingProcesses(file, _options.Log, out _); } catch { }
                }
                try
                {
                    File.Delete(file);
                    _options.Log?.Invoke($"已删除{label}: {file}");
                }
                catch (Exception ex2)
                {
                    _options.Log?.Invoke($"仍无法删除{label}，已保留: {file} - {ex2.Message}");
                }
            }
            catch (Exception ex)
            {
                _options.Log?.Invoke($"删除{label}失败，已保留: {file} - {ex.Message}");
            }
        }

        /// <summary>将 GcmRunner 的单文件进度 (0..1) 转为整批进度并上报，供 GCM 子进程轮询进度时使用。</summary>
        private sealed class GcmToOverallProgress : IProgress<double>
        {
            private readonly IProgress<double> _inner;
            private readonly Func<long> _getProcessed;
            private readonly long _totalBytes;
            private readonly long _currentFileLen;

            internal GcmToOverallProgress(IProgress<double> inner, Func<long> getProcessed, long totalBytes, long currentFileLen)
            {
                _inner = inner;
                _getProcessed = getProcessed;
                _totalBytes = totalBytes;
                _currentFileLen = currentFileLen;
            }

            public void Report(double value)
            {
                double overall = _totalBytes == 0 ? value : (_getProcessed() + value * _currentFileLen) / (double)_totalBytes;
                _inner.Report(Math.Min(1.0, overall));
            }
        }
    }
}
