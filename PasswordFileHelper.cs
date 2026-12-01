using System;
using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace EncryptTools
{
    public static class PasswordFileHelper
    {
        private static readonly byte[] FormatMagicV4 = Encoding.ASCII.GetBytes("WXPWD004");
        private static readonly byte[] FormatMagicV3 = Encoding.ASCII.GetBytes("WXPWD003");
        private const int SaltSize = 16;
        private const int NonceSize = 12;
        private const int TagSize = 16;
        private const int KeySize = 32;
        private const byte LegacyFormatGcm = 0x01;
        private const byte LegacyFormatCbc = 0x02;

        public static void SavePasswordToFile(string password, string filePath)
        {
            if (string.IsNullOrWhiteSpace(password))
                throw new ArgumentException("password is empty", nameof(password));
            if (string.IsNullOrWhiteSpace(filePath))
                throw new ArgumentException("filePath is empty", nameof(filePath));

            byte[] key = RandomBytes(KeySize);
            byte[] nonce = RandomBytes(NonceSize);
            byte[] tag = new byte[TagSize];
            byte[] passwordBytes = Encoding.UTF8.GetBytes(password);
            byte[] ciphertext = new byte[passwordBytes.Length];
            string tempPath = filePath + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                using var aes = new AesGcm(key, TagSize);
                aes.Encrypt(nonce, passwordBytes, ciphertext, tag, FormatMagicV4);

                using (var stream = new FileStream(tempPath, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    stream.Write(FormatMagicV4);
                    stream.Write(key);
                    stream.Write(nonce);
                    stream.Write(tag);
                    stream.Write(ciphertext);
                    stream.Flush(flushToDisk: true);
                }
                File.Move(tempPath, filePath, overwrite: true);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
                CryptographicOperations.ZeroMemory(passwordBytes);
                try { if (File.Exists(tempPath)) File.Delete(tempPath); } catch { }
            }
        }

        public static string LoadPasswordFromFile(string filePath, string? masterPassword = null)
        {
            byte[] data = File.ReadAllBytes(filePath);
            if (StartsWith(data, FormatMagicV4))
                return LoadV4(data);
            if (StartsWith(data, FormatMagicV3))
                return LoadV3(data, masterPassword);
            return LoadLegacy(data);
        }

        public static bool RequiresMasterPassword(string filePath)
        {
            try
            {
                using var stream = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.Read, FormatMagicV3.Length);
                byte[] magic = new byte[FormatMagicV3.Length];
                return stream.Read(magic) == magic.Length && StartsWith(magic, FormatMagicV3);
            }
            catch
            {
                return false;
            }
        }

        private static string LoadV4(byte[] data)
        {
            int minimumSize = FormatMagicV4.Length + KeySize + NonceSize + TagSize;
            if (data.Length <= minimumSize)
                throw new InvalidDataException("密码文件格式不正确。");

            byte[] key = data.AsSpan(FormatMagicV4.Length, KeySize).ToArray();
            byte[] nonce = data.AsSpan(FormatMagicV4.Length + KeySize, NonceSize).ToArray();
            byte[] tag = data.AsSpan(FormatMagicV4.Length + KeySize + NonceSize, TagSize).ToArray();
            byte[] ciphertext = data.AsSpan(minimumSize).ToArray();
            byte[] plaintext = new byte[ciphertext.Length];
            try
            {
                using var aes = new AesGcm(key, TagSize);
                aes.Decrypt(nonce, ciphertext, tag, plaintext, FormatMagicV4);
                return Encoding.UTF8.GetString(plaintext);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
                CryptographicOperations.ZeroMemory(plaintext);
            }
        }

        private static string LoadV3(byte[] data, string? masterPassword)
        {
            int headerSize = FormatMagicV3.Length + sizeof(int) + sizeof(int) + SaltSize;
            int minimumSize = headerSize + NonceSize + TagSize;
            if (data.Length <= minimumSize)
                throw new InvalidDataException("密码文件格式不正确。");
            if (string.IsNullOrEmpty(masterPassword))
                throw new InvalidDataException("旧版主密码保护文件需要主密码，请使用命令行工具迁移。");

            int iterations = BinaryPrimitives.ReadInt32BigEndian(data.AsSpan(FormatMagicV3.Length));
            int saltLength = BinaryPrimitives.ReadInt32BigEndian(data.AsSpan(FormatMagicV3.Length + sizeof(int)));
            if (iterations is < 100_000 or > 10_000_000 || saltLength != SaltSize)
                throw new InvalidDataException("密码文件参数无效。");

            byte[] salt = data.AsSpan(FormatMagicV3.Length + sizeof(int) + sizeof(int), SaltSize).ToArray();
            byte[] nonce = data.AsSpan(headerSize, NonceSize).ToArray();
            byte[] tag = data.AsSpan(headerSize + NonceSize, TagSize).ToArray();
            byte[] ciphertext = data.AsSpan(headerSize + NonceSize + TagSize).ToArray();
            byte[] plaintext = new byte[ciphertext.Length];
            byte[] key = DeriveKey(masterPassword, salt, iterations, KeySize);
            try
            {
                using var aes = new AesGcm(key, TagSize);
                aes.Decrypt(nonce, ciphertext, tag, plaintext, data.AsSpan(0, headerSize));
                return Encoding.UTF8.GetString(plaintext);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
                CryptographicOperations.ZeroMemory(plaintext);
            }
        }

        private static string LoadLegacy(byte[] data)
        {
            if (data.Length < 2)
                throw new InvalidDataException("密码文件格式不正确。");
            if (data[0] == LegacyFormatCbc)
                return LoadLegacyCbc(data);
            if (data[0] == LegacyFormatGcm)
                return LoadLegacyGcm(data, 1);
            if (data.Length >= 60)
                return LoadLegacyGcm(data, 0);
            throw new InvalidDataException("密码文件格式不正确。");
        }

        private static string LoadLegacyCbc(byte[] data)
        {
            const int prefixSize = 1 + KeySize + 16;
            if (data.Length <= prefixSize)
                throw new InvalidDataException("密码文件格式不正确。");

            byte[] key = data.AsSpan(1, KeySize).ToArray();
            byte[] iv = data.AsSpan(1 + KeySize, 16).ToArray();
            byte[] ciphertext = data.AsSpan(prefixSize).ToArray();
            try
            {
                using var aes = Aes.Create();
                aes.Key = key;
                aes.IV = iv;
                using var decryptor = aes.CreateDecryptor();
                byte[] plaintext = decryptor.TransformFinalBlock(ciphertext, 0, ciphertext.Length);
                try
                {
                    return Encoding.UTF8.GetString(plaintext);
                }
                finally
                {
                    CryptographicOperations.ZeroMemory(plaintext);
                }
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
            }
        }

        private static string LoadLegacyGcm(byte[] data, int prefixSize)
        {
            int minimumSize = prefixSize + KeySize + NonceSize + TagSize;
            if (data.Length < minimumSize)
                throw new InvalidDataException("密码文件格式不正确。");

            byte[] key = data.AsSpan(prefixSize, KeySize).ToArray();
            byte[] nonce = data.AsSpan(prefixSize + KeySize, NonceSize).ToArray();
            byte[] tag = data.AsSpan(prefixSize + KeySize + NonceSize, TagSize).ToArray();
            byte[] ciphertext = data.AsSpan(minimumSize).ToArray();
            byte[] plaintext = new byte[ciphertext.Length];
            try
            {
                using var aes = new AesGcm(key, TagSize);
                aes.Decrypt(nonce, ciphertext, tag, plaintext);
                return Encoding.UTF8.GetString(plaintext);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(key);
                CryptographicOperations.ZeroMemory(plaintext);
            }
        }

        private static byte[] DeriveKey(string password, byte[] salt, int iterations, int length)
        {
            using var kdf = new Rfc2898DeriveBytes(password, salt, iterations, HashAlgorithmName.SHA256);
            return kdf.GetBytes(length);
        }

        private static byte[] RandomBytes(int length)
        {
            byte[] data = new byte[length];
            Compat.RngFill(data);
            return data;
        }

        private static bool StartsWith(byte[] data, byte[] prefix)
        {
            return data.Length >= prefix.Length && data.AsSpan(0, prefix.Length).SequenceEqual(prefix);
        }
    }
}
