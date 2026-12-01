using System;
using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace EncryptTools
{
    /// <summary>
    /// 文件加密服务。v3 格式使用认证加密；v2 旧格式仅用于兼容解密。
    /// </summary>
    public class CryptoService
    {
        public const int DefaultIterations = 600_000;
        public const int DefaultKeySizeBits = 256;

        private static readonly byte[] HeaderMagic = Encoding.ASCII.GetBytes("WXENC001");
        private const int HeaderSize = 16;
        private const byte HeaderVersion = 3;
        private const byte EncryptTypeCbc = 1;
        private const byte EncryptTypeGcm = 2;
        private const int BufferSize = 4 * 1024 * 1024;
        private const int GcmNonceSize = 12;
        private const int GcmTagSize = 16;
        private const int HmacSize = 32;
        private const int ProgressChunkSize = 1024 * 1024;

        private sealed record HeaderInfo(
            byte Version,
            CryptoAlgorithm Algorithm,
            int Iterations,
            byte[] Salt,
            int KeySizeBits,
            string? OriginalFileName,
            byte[]? PasswordFileHash,
            byte[] Raw);

        public class DecryptResult
        {
            public string? OriginalFileName { get; set; }
        }

        public async Task EncryptFileAsync(
            string inputPath,
            string outputPath,
            CryptoAlgorithm algorithm,
            string password,
            int iterations,
            int aesKeySizeBits,
            IProgress<long>? progress,
            CancellationToken ct,
            byte[]? passwordFileHash = null,
            Action<string>? log = null)
        {
            if (algorithm is not (CryptoAlgorithm.AesCbc or CryptoAlgorithm.AesGcm))
                throw new NotSupportedException("仅支持 AES-CBC 与 AES-GCM。");
            if (string.IsNullOrEmpty(password))
                throw new ArgumentException("密码不能为空", nameof(password));
            if (iterations < 100_000)
                throw new ArgumentOutOfRangeException(nameof(iterations), "PBKDF2 迭代次数不能低于 100000。");
            if (aesKeySizeBits is not (128 or 192 or 256))
                throw new ArgumentOutOfRangeException(nameof(aesKeySizeBits), "AES 密钥长度仅支持 128/192/256 位。");

            long inputLength = new FileInfo(inputPath).Length;
            log?.Invoke($"开始加密: {inputPath} -> {outputPath}; 算法={algorithm}; PBKDF2={iterations}; AES={aesKeySizeBits}; 输入大小={inputLength} 字节");
            byte[] salt = RandomBytes(16);
            byte[] header = BuildHeader(
                algorithm,
                iterations,
                salt,
                aesKeySizeBits,
                Path.GetFileName(inputPath),
                passwordFileHash);

            await using var outFs = new FileStream(
                outputPath,
                FileMode.Create,
                FileAccess.ReadWrite,
                FileShare.None,
                BufferSize,
                FileOptions.SequentialScan | FileOptions.WriteThrough);
            await outFs.WriteAsync(header, ct);

            if (algorithm == CryptoAlgorithm.AesGcm)
                await EncryptGcmV3Async(inputPath, outFs, header, password, salt, iterations, aesKeySizeBits, progress, ct, log);
            else
                await EncryptCbcV3Async(inputPath, outFs, header, password, salt, iterations, aesKeySizeBits, progress, ct, log);
            await outFs.FlushAsync(ct);
            log?.Invoke($"加密完成: {outputPath}; 输出大小={new FileInfo(outputPath).Length} 字节");
        }

        public static bool IsWxEncryptedFile(string path)
        {
            try
            {
                using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, HeaderMagic.Length);
                Span<byte> buffer = stackalloc byte[HeaderMagic.Length];
                return fs.Read(buffer) == buffer.Length && buffer.SequenceEqual(HeaderMagic);
            }
            catch
            {
                return false;
            }
        }

        public static (CryptoAlgorithm Algorithm, string? OriginalFileName) PeekEncryptedFileInfo(string inputPath)
        {
            using var fs = new FileStream(inputPath, FileMode.Open, FileAccess.Read, FileShare.Read, 512);
            using var br = new BinaryReader(fs, Encoding.UTF8, leaveOpen: true);
            HeaderInfo header = ReadHeader(br);
            return (header.Algorithm, header.OriginalFileName);
        }

        public async Task<DecryptResult> DecryptFileAsync(
            string inputPath,
            string outputPath,
            string password,
            IProgress<long>? progress,
            CancellationToken ct,
            byte[]? passwordFileHash = null,
            Action<string>? log = null)
        {
            await using var inFs = new FileStream(
                inputPath,
                FileMode.Open,
                FileAccess.Read,
                FileShare.Read,
                BufferSize,
                FileOptions.SequentialScan);
            using var br = new BinaryReader(inFs, Encoding.UTF8, leaveOpen: true);
            HeaderInfo header = ReadHeader(br);
            log?.Invoke($"检测到加密文件: 版本=v{header.Version}; 算法={header.Algorithm}; PBKDF2={header.Iterations}; AES={header.KeySizeBits}; 原始文件名={header.OriginalFileName ?? "(无)"}");
            ValidatePasswordFileHash(header.PasswordFileHash, passwordFileHash);

            await using var outFs = new FileStream(
                outputPath,
                FileMode.Create,
                FileAccess.Write,
                FileShare.None,
                BufferSize,
                FileOptions.SequentialScan | FileOptions.WriteThrough);

            if (header.Version >= 3)
            {
                if (header.Algorithm == CryptoAlgorithm.AesGcm)
                    await DecryptGcmV3Async(inFs, outFs, header, password, progress, ct, log);
                else
                    await DecryptCbcV3Async(inFs, outFs, header, password, progress, ct, log);
            }
            else if (header.Algorithm == CryptoAlgorithm.AesGcm)
            {
                await DecryptGcmV2Async(inFs, outFs, header, password, progress, ct, log);
            }
            else
            {
                await DecryptCbcV2Async(inFs, outFs, header, password, progress, ct, log);
            }

            await outFs.FlushAsync(ct);
            log?.Invoke($"解密完成: {outputPath}; 输出大小={new FileInfo(outputPath).Length} 字节");
            return new DecryptResult { OriginalFileName = header.OriginalFileName };
        }

        private static byte[] BuildHeader(
            CryptoAlgorithm algorithm,
            int iterations,
            byte[] salt,
            int keySizeBits,
            string originalFileName,
            byte[]? passwordFileHash)
        {
            using var ms = new MemoryStream();
            using var bw = new BinaryWriter(ms, Encoding.UTF8, leaveOpen: true);
            bw.Write(HeaderMagic);
            bw.Write(HeaderVersion);
            bw.Write(algorithm == CryptoAlgorithm.AesGcm ? EncryptTypeGcm : EncryptTypeCbc);
            bw.Write(new byte[6]);
            bw.Write(iterations);
            bw.Write(salt.Length);
            bw.Write(salt);
            bw.Write(keySizeBits);
            byte[] nameBytes = Encoding.UTF8.GetBytes(Path.GetFileName(originalFileName));
            bw.Write(nameBytes.Length);
            bw.Write(nameBytes);
            if (passwordFileHash is { Length: > 0 })
            {
                bw.Write(passwordFileHash.Length);
                bw.Write(passwordFileHash);
            }
            else
            {
                bw.Write(0);
            }
            bw.Flush();
            return ms.ToArray();
        }

        private static HeaderInfo ReadHeader(BinaryReader br)
        {
            long start = br.BaseStream.Position;
            using var raw = new MemoryStream();
            byte[] ReadBytes(int count)
            {
                byte[] data = br.ReadBytes(count);
                if (data.Length != count)
                    throw new InvalidDataException("文件头不完整");
                raw.Write(data, 0, data.Length);
                return data;
            }

            byte ReadByte() => ReadBytes(1)[0];
            int ReadInt32() => BinaryPrimitives.ReadInt32LittleEndian(ReadBytes(4));

            byte[] magic = ReadBytes(HeaderMagic.Length);
            if (!magic.AsSpan().SequenceEqual(HeaderMagic))
                throw new InvalidDataException("不是有效加密文件");
            byte version = ReadByte();
            byte encryptType = ReadByte();
            if (encryptType is not (EncryptTypeCbc or EncryptTypeGcm))
                throw new NotSupportedException("未知加密类型");
            _ = ReadBytes(6);
            int iterations = ReadInt32();
            int saltLength = ReadInt32();
            if (iterations is < 1 or > 10_000_000 || saltLength is < 8 or > 256)
                throw new InvalidDataException("文件头参数无效");
            byte[] salt = ReadBytes(saltLength);
            int keySizeBits = ReadInt32();
            if (keySizeBits == 0) keySizeBits = 256;
            if (keySizeBits is not (128 or 192 or 256))
                throw new InvalidDataException("文件头密钥长度无效");
            int nameLength = ReadInt32();
            if (nameLength is < 0 or > 4096)
                throw new InvalidDataException("文件头文件名无效");
            string? originalFileName = nameLength == 0 ? null : Encoding.UTF8.GetString(ReadBytes(nameLength));
            int hashLength = ReadInt32();
            if (hashLength is < 0 or > 128)
                throw new InvalidDataException("文件头密码文件指纹无效");
            byte[]? passwordFileHash = hashLength == 0 ? null : ReadBytes(hashLength);
            raw.Flush();
            return new HeaderInfo(
                version,
                encryptType == EncryptTypeGcm ? CryptoAlgorithm.AesGcm : CryptoAlgorithm.AesCbc,
                iterations,
                salt,
                keySizeBits,
                originalFileName,
                passwordFileHash,
                raw.ToArray());
        }

        private static void ValidatePasswordFileHash(byte[]? expected, byte[]? actual)
        {
            if (expected is null || actual is null || expected.Length == 0 || actual.Length == 0)
                return;
            if (!CryptographicOperations.FixedTimeEquals(expected, actual))
                throw new CryptographicException("密码文件不匹配。");
        }

        private static byte[] DeriveKey(string password, byte[] salt, int iterations, int length)
        {
            using var kdf = new Rfc2898DeriveBytes(password, salt, iterations, HashAlgorithmName.SHA256);
            return kdf.GetBytes(length);
        }

        private static async Task EncryptGcmV3Async(
            string inputPath,
            FileStream outFs,
            byte[] header,
            string password,
            byte[] salt,
            int iterations,
            int keySizeBits,
            IProgress<long>? progress,
            CancellationToken ct,
            Action<string>? log)
        {
            byte[] key = DeriveKey(password, salt, iterations, keySizeBits / 8);
            try
            {
                using var aes = new AesGcm(key, GcmTagSize);
                byte[] headerNonce = RandomBytes(GcmNonceSize);
                byte[] headerTag = new byte[GcmTagSize];
                long length = new FileInfo(inputPath).Length;
                byte[] sizeBuffer = new byte[sizeof(int) + sizeof(long)];
                BinaryPrimitives.WriteInt32LittleEndian(sizeBuffer, BufferSize);
                BinaryPrimitives.WriteInt64LittleEndian(sizeBuffer.AsSpan(sizeof(int)), length);
                byte[] headerAad = new byte[header.Length + sizeBuffer.Length];
                Buffer.BlockCopy(header, 0, headerAad, 0, header.Length);
                Buffer.BlockCopy(sizeBuffer, 0, headerAad, header.Length, sizeBuffer.Length);
                aes.Encrypt(headerNonce, Array.Empty<byte>(), Array.Empty<byte>(), headerTag, headerAad);
                await outFs.WriteAsync(headerNonce, ct);
                await outFs.WriteAsync(headerTag, ct);
                await outFs.WriteAsync(sizeBuffer, ct);
                log?.Invoke($"GCM 文件头认证完成; 分块大小={BufferSize} 字节; 明文长度={length} 字节");

                await using var input = new FileStream(inputPath, FileMode.Open, FileAccess.Read, FileShare.Read, BufferSize, FileOptions.SequentialScan);
                byte[] plaintext = new byte[BufferSize];
                byte[] ciphertext = new byte[BufferSize];
                byte[] nonce = new byte[GcmNonceSize];
                byte[] tag = new byte[GcmTagSize];
                byte[] aad = new byte[header.Length + sizeBuffer.Length + sizeof(int)];
                Buffer.BlockCopy(header, 0, aad, 0, header.Length);
                Buffer.BlockCopy(sizeBuffer, 0, aad, header.Length, sizeBuffer.Length);
                int blockIndex = 0;
                int read;
                while ((read = await input.ReadAsync(plaintext, ct)) > 0)
                {
                    Compat.RngFill(nonce);
                    BinaryPrimitives.WriteInt32BigEndian(aad.AsSpan(header.Length + sizeBuffer.Length), blockIndex);
                    byte[] plaintextBlock = plaintext.AsSpan(0, read).ToArray();
                    byte[] ciphertextBlock = new byte[read];
                    aes.Encrypt(nonce, plaintextBlock, ciphertextBlock, tag, aad);
                    await outFs.WriteAsync(nonce, ct);
                    await outFs.WriteAsync(ciphertextBlock, ct);
                    await outFs.WriteAsync(tag, ct);
                    log?.Invoke($"GCM 分块 {blockIndex + 1}: 读取 {read} 字节; 已生成独立 nonce; 已写入密文和认证标签");
                    ReportProgress(progress, read);
                    blockIndex++;
                }
                log?.Invoke($"GCM 加密完成; 总分块数={blockIndex}");
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
            }
        }

        private static async Task DecryptGcmV3Async(
            FileStream inFs,
            FileStream outFs,
            HeaderInfo header,
            string password,
            IProgress<long>? progress,
            CancellationToken ct,
            Action<string>? log)
        {
            byte[] key = DeriveKey(password, header.Salt, header.Iterations, header.KeySizeBits / 8);
            try
            {
                using var aes = new AesGcm(key, GcmTagSize);
                byte[] headerNonce = await ReadExactAsync(inFs, GcmNonceSize, ct);
                byte[] headerTag = await ReadExactAsync(inFs, GcmTagSize, ct);
                byte[] sizeBuffer = await ReadExactAsync(inFs, sizeof(int) + sizeof(long), ct);
                byte[] headerAad = new byte[header.Raw.Length + sizeBuffer.Length];
                Buffer.BlockCopy(header.Raw, 0, headerAad, 0, header.Raw.Length);
                Buffer.BlockCopy(sizeBuffer, 0, headerAad, header.Raw.Length, sizeBuffer.Length);
                aes.Decrypt(headerNonce, Array.Empty<byte>(), headerTag, Array.Empty<byte>(), headerAad);
                log?.Invoke("GCM 文件头认证通过");

                int chunkSize = BinaryPrimitives.ReadInt32LittleEndian(sizeBuffer);
                long plaintextLength = BinaryPrimitives.ReadInt64LittleEndian(sizeBuffer.AsSpan(sizeof(int)));
                if (chunkSize is < 1 or > 64 * 1024 * 1024 || plaintextLength < 0)
                    throw new InvalidDataException("GCM 分块参数无效");

                byte[] nonce = new byte[GcmNonceSize];
                byte[] tag = new byte[GcmTagSize];
                byte[] ciphertext = new byte[chunkSize];
                byte[] plaintext = new byte[chunkSize];
                byte[] aad = new byte[header.Raw.Length + sizeBuffer.Length + sizeof(int)];
                Buffer.BlockCopy(header.Raw, 0, aad, 0, header.Raw.Length);
                Buffer.BlockCopy(sizeBuffer, 0, aad, header.Raw.Length, sizeBuffer.Length);
                long remaining = plaintextLength;
                int blockIndex = 0;
                while (remaining > 0)
                {
                    int length = checked((int)Math.Min(chunkSize, remaining));
                    await inFs.ReadExactlyAsync(nonce, ct);
                    await inFs.ReadExactlyAsync(ciphertext.AsMemory(0, length), ct);
                    await inFs.ReadExactlyAsync(tag, ct);
                    BinaryPrimitives.WriteInt32BigEndian(aad.AsSpan(header.Raw.Length + sizeBuffer.Length), blockIndex);
                    byte[] ciphertextBlock = ciphertext.AsSpan(0, length).ToArray();
                    byte[] plaintextBlock = new byte[length];
                    aes.Decrypt(nonce, ciphertextBlock, tag, plaintextBlock, aad);
                    await outFs.WriteAsync(plaintextBlock, ct);
                    log?.Invoke($"GCM 分块 {blockIndex + 1}: {length} 字节认证通过并写入输出");
                    ReportProgress(progress, length);
                    remaining -= length;
                    blockIndex++;
                }
                if (inFs.Position != inFs.Length)
                    throw new InvalidDataException("GCM 文件存在多余数据");
                log?.Invoke("GCM 尾部数据检查通过");
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
            }
        }

        private static async Task EncryptCbcV3Async(
            string inputPath,
            FileStream outFs,
            byte[] header,
            string password,
            byte[] salt,
            int iterations,
            int keySizeBits,
            IProgress<long>? progress,
            CancellationToken ct,
            Action<string>? log)
        {
            byte[] keyMaterial = DeriveKey(password, salt, iterations, keySizeBits / 8 + HmacSize);
            byte[] key = keyMaterial.AsSpan(0, keySizeBits / 8).ToArray();
            byte[] macKey = keyMaterial.AsSpan(keySizeBits / 8).ToArray();
            try
            {
                using var aes = Aes.Create();
                aes.Key = key;
                aes.GenerateIV();
                byte[] iv = aes.IV;
                aes.Mode = CipherMode.CBC;
                aes.Padding = PaddingMode.PKCS7;
                await outFs.WriteAsync(iv, ct);
                log?.Invoke("CBC 已生成随机 IV，开始流式加密");
                long cipherStart = outFs.Position;
                await using var crypto = new CryptoStream(outFs, aes.CreateEncryptor(), CryptoStreamMode.Write, leaveOpen: true);
                await CopyWithProgressAsync(inputPath, crypto, progress, ct);
                await crypto.FlushAsync(ct);
                crypto.FlushFinalBlock();
                long cipherLength = outFs.Position - cipherStart;

                using var hmac = new HMACSHA256(macKey);
                hmac.TransformBlock(header, 0, header.Length, null, 0);
                hmac.TransformBlock(iv, 0, iv.Length, null, 0);
                outFs.Position = cipherStart;
                byte[] buffer = new byte[BufferSize];
                int read;
                while ((read = await outFs.ReadAsync(buffer, ct)) > 0)
                    hmac.TransformBlock(buffer, 0, read, null, 0);
                hmac.TransformFinalBlock(Array.Empty<byte>(), 0, 0);
                outFs.Position = cipherStart + cipherLength;
                await outFs.WriteAsync(hmac.Hash!, ct);
                log?.Invoke($"CBC 密文长度={cipherLength} 字节; HMAC-SHA256 已计算并写入");
            }
            finally
            {
                CryptographicOperations.ZeroMemory(keyMaterial);
                CryptographicOperations.ZeroMemory(key);
                CryptographicOperations.ZeroMemory(macKey);
            }
        }

        private static async Task DecryptCbcV3Async(
            FileStream inFs,
            FileStream outFs,
            HeaderInfo header,
            string password,
            IProgress<long>? progress,
            CancellationToken ct,
            Action<string>? log)
        {
            byte[] iv = await ReadExactAsync(inFs, 16, ct);
            long cipherLength = inFs.Length - inFs.Position - HmacSize;
            if (cipherLength <= 0 || cipherLength % 16 != 0)
                throw new InvalidDataException("CBC 密文长度无效");
            log?.Invoke($"CBC 已读取 IV; 密文长度={cipherLength} 字节");
            inFs.Position = inFs.Length - HmacSize;
            byte[] expectedMac = await ReadExactAsync(inFs, HmacSize, ct);
            byte[] keyMaterial = DeriveKey(password, header.Salt, header.Iterations, header.KeySizeBits / 8 + HmacSize);
            byte[] key = keyMaterial.AsSpan(0, header.KeySizeBits / 8).ToArray();
            byte[] macKey = keyMaterial.AsSpan(header.KeySizeBits / 8).ToArray();
            try
            {
                using var hmac = new HMACSHA256(macKey);
                hmac.TransformBlock(header.Raw, 0, header.Raw.Length, null, 0);
                hmac.TransformBlock(iv, 0, iv.Length, null, 0);
                inFs.Position = header.Raw.Length + iv.Length;
                byte[] buffer = new byte[BufferSize];
                long remaining = cipherLength;
                while (remaining > 0)
                {
                    int read = await inFs.ReadAsync(buffer.AsMemory(0, (int)Math.Min(buffer.Length, remaining)), ct);
                    if (read == 0) throw new EndOfStreamException();
                    hmac.TransformBlock(buffer, 0, read, null, 0);
                    remaining -= read;
                }
                hmac.TransformFinalBlock(Array.Empty<byte>(), 0, 0);
                if (!CryptographicOperations.FixedTimeEquals(expectedMac, hmac.Hash!))
                    throw new CryptographicException("文件完整性校验失败，密码错误或文件已被篡改。");
                log?.Invoke("CBC HMAC-SHA256 完整性校验通过");

                inFs.Position = header.Raw.Length + iv.Length;
                using var aes = Aes.Create();
                aes.Key = key;
                aes.IV = iv;
                aes.Mode = CipherMode.CBC;
                aes.Padding = PaddingMode.PKCS7;
                await using var ciphertextStream = new ReadOnlySubStream(inFs, header.Raw.Length + iv.Length, cipherLength);
                await using var crypto = new CryptoStream(ciphertextStream, aes.CreateDecryptor(), CryptoStreamMode.Read, leaveOpen: true);
                await CopyStreamWithProgressAsync(crypto, outFs, cipherLength, progress, ct);
                log?.Invoke($"CBC 解密完成; 输出大小={outFs.Length} 字节");
            }
            finally
            {
                CryptographicOperations.ZeroMemory(keyMaterial);
                CryptographicOperations.ZeroMemory(key);
                CryptographicOperations.ZeroMemory(macKey);
            }
        }

        private static async Task DecryptGcmV2Async(
            FileStream inFs,
            FileStream outFs,
            HeaderInfo header,
            string password,
            IProgress<long>? progress,
            CancellationToken ct,
            Action<string>? log)
        {
            byte[] key = DeriveKey(password, header.Salt, header.Iterations, header.KeySizeBits / 8);
            try
            {
                byte[] nonce = await ReadExactAsync(inFs, GcmNonceSize, ct);
                log?.Invoke("检测到旧版 v2 GCM 文件，使用兼容解密流程");
                using var aes = new AesGcm(key, GcmTagSize);
                byte[] buffer = new byte[BufferSize + GcmTagSize];
                byte[] plaintext = new byte[BufferSize];
                int read;
                while ((read = await inFs.ReadAsync(buffer, ct)) > 0)
                {
                    if (read < GcmTagSize) throw new InvalidDataException("GCM 数据不完整");
                    int length = read - GcmTagSize;
                    aes.Decrypt(nonce, buffer.AsSpan(0, length), buffer.AsSpan(length, GcmTagSize), plaintext.AsSpan(0, length));
                    await outFs.WriteAsync(plaintext.AsMemory(0, length), ct);
                    ReportProgress(progress, length);
                }
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
            }
        }

        private static async Task DecryptCbcV2Async(
            FileStream inFs,
            FileStream outFs,
            HeaderInfo header,
            string password,
            IProgress<long>? progress,
            CancellationToken ct,
            Action<string>? log)
        {
            byte[] iv = await ReadExactAsync(inFs, 16, ct);
            log?.Invoke("检测到旧版 v2 CBC 文件，使用兼容解密流程");
            byte[] key = DeriveKey(password, header.Salt, header.Iterations, header.KeySizeBits / 8);
            try
            {
                using var aes = Aes.Create();
                aes.Key = key;
                aes.IV = iv;
                aes.Mode = CipherMode.CBC;
                aes.Padding = PaddingMode.PKCS7;
                await using var crypto = new CryptoStream(inFs, aes.CreateDecryptor(), CryptoStreamMode.Read, leaveOpen: true);
                await CopyStreamWithProgressAsync(crypto, outFs, inFs.Length - inFs.Position, progress, ct);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
            }
        }

        private static async Task CopyWithProgressAsync(
            string inputPath,
            Stream destination,
            IProgress<long>? progress,
            CancellationToken ct)
        {
            await using var input = new FileStream(inputPath, FileMode.Open, FileAccess.Read, FileShare.Read, BufferSize, FileOptions.SequentialScan);
            await CopyStreamWithProgressAsync(input, destination, input.Length, progress, ct);
        }

        private static async Task CopyStreamWithProgressAsync(
            Stream source,
            Stream destination,
            long expectedLength,
            IProgress<long>? progress,
            CancellationToken ct)
        {
            byte[] buffer = new byte[BufferSize];
            long remaining = expectedLength;
            while (remaining > 0)
            {
                int read = await source.ReadAsync(buffer.AsMemory(0, (int)Math.Min(buffer.Length, remaining)), ct);
                if (read == 0) break;
                await destination.WriteAsync(buffer.AsMemory(0, read), ct);
                ReportProgress(progress, read);
                remaining -= read;
            }
        }

        private static byte[] RandomBytes(int length)
        {
            byte[] data = new byte[length];
            Compat.RngFill(data);
            return data;
        }

        private static async Task<byte[]> ReadExactAsync(Stream stream, int count, CancellationToken ct)
        {
            byte[] data = new byte[count];
            await stream.ReadExactlyAsync(data, ct);
            return data;
        }

        private static void ReportProgress(IProgress<long>? progress, int bytesRead)
        {
            if (progress == null || bytesRead <= 0) return;
            for (int remaining = bytesRead; remaining > 0; remaining -= ProgressChunkSize)
                progress.Report(Math.Min(ProgressChunkSize, remaining));
        }

        private sealed class ReadOnlySubStream : Stream
        {
            private readonly Stream _inner;
            private readonly long _start;
            private readonly long _length;
            private long _remaining;

            public ReadOnlySubStream(Stream inner, long start, long length)
            {
                _inner = inner;
                _start = start;
                _length = length;
                _remaining = length;
                inner.Position = start;
            }

            public override bool CanRead => true;
            public override bool CanSeek => true;
            public override bool CanWrite => false;
            public override long Length => _length;
            public override long Position
            {
                get => _inner.Position - _start;
                set
                {
                    if (value < 0 || value > _length)
                        throw new ArgumentOutOfRangeException(nameof(value));
                    _inner.Position = _start + value;
                    _remaining = _length - value;
                }
            }

            public override int Read(byte[] buffer, int offset, int count)
            {
                int read = _inner.Read(buffer, offset, (int)Math.Min(count, _remaining));
                _remaining -= read;
                return read;
            }

            public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
            {
                int read = await _inner.ReadAsync(buffer[..(int)Math.Min(buffer.Length, _remaining)], cancellationToken);
                _remaining -= read;
                return read;
            }

            public override long Seek(long offset, SeekOrigin origin)
            {
                long position = origin switch
                {
                    SeekOrigin.Begin => offset,
                    SeekOrigin.Current => Position + offset,
                    SeekOrigin.End => _length + offset,
                    _ => throw new ArgumentOutOfRangeException(nameof(origin))
                };
                Position = position;
                return position;
            }

            public override void Flush() { }
            public override void SetLength(long value) => throw new NotSupportedException();
            public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
        }
    }
}
