using System;
using System.Buffers.Binary;
using System.IO;
using System.Text;
using System.Threading;

namespace EncryptTools.Desktop.Crypto;

internal static class WindowsExePayload
{
    private static readonly byte[] MagicV2 = Encoding.ASCII.GetBytes("ETPKv002");
    private static readonly byte[] MagicV1 = Encoding.ASCII.GetBytes("ETPKv001");
    private const int FooterV2Size = 8 + 8 + 8 + 4;
    private const int FooterV1Size = 8 + 8 + 4 + 4;
    private const int BufferSize = 1024 * 1024;

    public static bool HasPayload(string exePath)
    {
        try
        {
            using var stream = new FileStream(exePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            if (stream.Length < FooterV1Size)
                return false;
            var footer = new byte[FooterV2Size];
            stream.Seek(-FooterV2Size, SeekOrigin.End);
            if (stream.Read(footer, 0, footer.Length) != footer.Length)
                return false;
            if (Matches(footer, MagicV2))
                return true;

            stream.Seek(-FooterV1Size, SeekOrigin.End);
            if (stream.Read(footer, 0, FooterV1Size) != FooterV1Size)
                return false;
            return Matches(footer, MagicV1);
        }
        catch
        {
            return false;
        }
    }

    public static void WritePackedExe(
        string templateExePath,
        string outputExePath,
        string encryptedFilePath,
        string note,
        CancellationToken cancellationToken)
    {
        if (string.IsNullOrWhiteSpace(templateExePath) || !File.Exists(templateExePath))
            throw new FileNotFoundException("EXE 模板不存在。", templateExePath);
        if (string.IsNullOrWhiteSpace(encryptedFilePath) || !File.Exists(encryptedFilePath))
            throw new FileNotFoundException("加密载荷不存在。", encryptedFilePath);
        if (string.Equals(Path.GetFullPath(templateExePath), Path.GetFullPath(outputExePath),
                StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("输出文件不能覆盖正在运行的程序。");

        var encryptedLength = new FileInfo(encryptedFilePath).Length;
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(outputExePath))!);
        var tempOutput = outputExePath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var input = new FileStream(templateExePath, FileMode.Open, FileAccess.Read, FileShare.Read))
            using (var output = new FileStream(tempOutput, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                CopyExactly(input, output, input.Length, cancellationToken);
                var payloadOffset = output.Position;
                var typeBytes = Encoding.UTF8.GetBytes("file");
                var noteBytes = Encoding.UTF8.GetBytes(note ?? "");
                using (var writer = new BinaryWriter(output, Encoding.UTF8, leaveOpen: true))
                {
                    writer.Write(2);
                    writer.Write(typeBytes.Length);
                    writer.Write(typeBytes);
                    writer.Write(noteBytes.Length);
                    writer.Write(noteBytes);
                    writer.Write(encryptedLength);
                }

                using var encrypted = new FileStream(encryptedFilePath, FileMode.Open, FileAccess.Read, FileShare.Read);
                CopyExactly(encrypted, output, encryptedLength, cancellationToken);
                var payloadLength = output.Position - payloadOffset;
                var footer = new byte[FooterV2Size];
                MagicV2.CopyTo(footer, 0);
                BinaryPrimitives.WriteInt64LittleEndian(footer.AsSpan(8), payloadOffset);
                BinaryPrimitives.WriteInt64LittleEndian(footer.AsSpan(16), payloadLength);
                BinaryPrimitives.WriteInt32LittleEndian(footer.AsSpan(24), 0);
                output.Write(footer);
                output.Flush(flushToDisk: true);
            }

            File.Move(tempOutput, outputExePath, overwrite: true);
        }
        finally
        {
            try { if (File.Exists(tempOutput)) File.Delete(tempOutput); } catch { }
        }
    }

    public static void ExtractPayload(
        string exePath,
        string outputEncryptedPath,
        out string note,
        CancellationToken cancellationToken)
    {
        note = "";
        using var stream = new FileStream(exePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
        if (stream.Length < FooterV1Size)
            throw new InvalidDataException("不是有效的加密 EXE。");

        var footer = new byte[FooterV2Size];
        stream.Seek(-FooterV2Size, SeekOrigin.End);
        if (stream.Read(footer, 0, footer.Length) == footer.Length && Matches(footer, MagicV2))
        {
            ExtractV2(stream, footer, outputEncryptedPath, cancellationToken);
            return;
        }

        stream.Seek(-FooterV1Size, SeekOrigin.End);
        if (stream.Read(footer, 0, FooterV1Size) != FooterV1Size || !Matches(footer, MagicV1))
            throw new InvalidDataException("不是有效的加密 EXE。");
        ExtractV1(stream, footer, outputEncryptedPath, cancellationToken);
    }

    private static void ExtractV2(
        FileStream stream,
        byte[] footer,
        string outputEncryptedPath,
        CancellationToken cancellationToken)
    {
        var payloadOffset = BinaryPrimitives.ReadInt64LittleEndian(footer.AsSpan(8));
        var payloadLength = BinaryPrimitives.ReadInt64LittleEndian(footer.AsSpan(16));
        ValidateRange(stream.Length, FooterV2Size, payloadOffset, payloadLength);
        stream.Seek(payloadOffset, SeekOrigin.Begin);
        using var reader = new BinaryReader(stream, Encoding.UTF8, leaveOpen: true);
        var version = reader.ReadInt32();
        var typeLength = ReadBoundedLength(reader, 256, "载荷类型长度无效");
        _ = reader.ReadBytes(typeLength);
        var noteLength = ReadBoundedLength(reader, 4096, "载荷备注长度无效");
        var noteBytes = reader.ReadBytes(noteLength);
        if (noteBytes.Length != noteLength)
            throw new InvalidDataException("载荷备注不完整。");
        var dataLength = reader.ReadInt64();
        if (version != 2 || dataLength <= 0)
            throw new InvalidDataException("载荷版本或数据长度无效。");
        var dataOffset = stream.Position;
        if (dataOffset + dataLength > payloadOffset + payloadLength)
            throw new InvalidDataException("载荷数据范围越界。");
        CopyPayloadToFile(stream, dataLength, outputEncryptedPath, cancellationToken);
    }

    private static void ExtractV1(
        FileStream stream,
        byte[] footer,
        string outputEncryptedPath,
        CancellationToken cancellationToken)
    {
        var payloadOffset = BinaryPrimitives.ReadInt64LittleEndian(footer.AsSpan(8));
        var payloadLength = BinaryPrimitives.ReadInt32LittleEndian(footer.AsSpan(16));
        ValidateRange(stream.Length, FooterV1Size, payloadOffset, payloadLength);
        stream.Seek(payloadOffset, SeekOrigin.Begin);
        using var reader = new BinaryReader(stream, Encoding.UTF8, leaveOpen: true);
        var version = reader.ReadInt32();
        var typeLength = ReadBoundedLength(reader, 256, "载荷类型长度无效");
        _ = reader.ReadBytes(typeLength);
        var noteLength = ReadBoundedLength(reader, 4096, "载荷备注长度无效");
        _ = reader.ReadBytes(noteLength);
        var dataLength = reader.ReadInt32();
        if (version != 1 || dataLength <= 0)
            throw new InvalidDataException("载荷版本或数据长度无效。");
        var dataOffset = stream.Position;
        if (dataOffset + dataLength > payloadOffset + payloadLength)
            throw new InvalidDataException("载荷数据范围越界。");
        CopyPayloadToFile(stream, dataLength, outputEncryptedPath, cancellationToken);
    }

    private static void CopyPayloadToFile(
        FileStream source,
        long dataLength,
        string outputPath,
        CancellationToken cancellationToken)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath)!);
        using var output = new FileStream(outputPath, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        CopyExactly(source, output, dataLength, cancellationToken);
    }

    private static int ReadBoundedLength(BinaryReader reader, int maximum, string message)
    {
        var length = reader.ReadInt32();
        if (length < 0 || length > maximum)
            throw new InvalidDataException(message);
        return length;
    }

    private static void ValidateRange(long fileLength, int footerSize, long payloadOffset, long payloadLength)
    {
        if (payloadOffset < 0 || payloadLength <= 0 || payloadOffset > fileLength - footerSize - payloadLength)
            throw new InvalidDataException("载荷范围越界。");
    }

    private static bool Matches(byte[] buffer, byte[] magic)
    {
        for (var index = 0; index < magic.Length; index++)
        {
            if (buffer[index] != magic[index])
                return false;
        }
        return true;
    }

    private static void CopyExactly(Stream input, Stream output, long length, CancellationToken cancellationToken)
    {
        var buffer = new byte[BufferSize];
        long remaining = length;
        while (remaining > 0)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var count = (int)Math.Min(buffer.Length, remaining);
            var read = input.Read(buffer, 0, count);
            if (read <= 0)
                throw new EndOfStreamException("复制数据时文件提前结束。");
            output.Write(buffer, 0, read);
            remaining -= read;
        }
    }
}
