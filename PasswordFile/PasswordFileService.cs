using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace EncryptTools.PasswordFile
{
    /// <summary>
    /// 密码文件目录与列表、随机密码/文件名生成、复杂度校验。
    /// </summary>
    public static class PasswordFileService
    {
        public static string GetPwdDirectory()
        {
            EncryptTools.AppPaths.EnsureDirectories();
            return EncryptTools.AppPaths.PasswordDirectory;
        }

        public static void EnsurePwdDirectory()
        {
            var dir = GetPwdDirectory();
            if (!Directory.Exists(dir))
                Directory.CreateDirectory(dir);
        }

        public static string[] ListPwdFiles()
        {
            EnsurePwdDirectory();
            var dir = GetPwdDirectory();
            return Directory.GetFiles(dir, "*.pwd", SearchOption.TopDirectoryOnly)
                .OrderBy(f => f, StringComparer.OrdinalIgnoreCase)
                .ToArray();
        }

        public static string GetPath(string fileName)
        {
            if (string.IsNullOrWhiteSpace(fileName))
                throw new ArgumentException("密码文件名不能为空", nameof(fileName));
            var name = Path.GetFileName(fileName);
            if (!name.EndsWith(".pwd", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("密码文件扩展名必须是 .pwd", nameof(fileName));
            return Path.Combine(GetPwdDirectory(), name);
        }

        /// <summary>通过统一入口读取密码，保持对原有 CBC/GCM 密码文件的完全兼容。</summary>
        public static string LoadPassword(string filePath, string? masterPassword = null)
        {
            return PasswordFileHelper.LoadPasswordFromFile(filePath, masterPassword);
        }

        /// <summary>通过统一入口保存密码；底层格式仍由 PasswordFileHelper 维护。</summary>
        public static void SavePassword(string password, string filePath)
        {
            EnsurePwdDirectory();
            PasswordFileHelper.SavePasswordToFile(password, filePath);
        }

        /// <summary>流式计算密码文件指纹，避免 UI 层读取并复制完整文件。</summary>
        public static byte[] ComputeFingerprint(string filePath)
        {
            using (var stream = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.Read, 64 * 1024, FileOptions.SequentialScan))
            using (var sha = SHA256.Create())
                return sha.ComputeHash(stream);
        }

        /// <summary>
        /// 至少12位，包含大小写字母、数字、特殊字符。
        /// </summary>
        public static bool ValidateComplexity(string? password)
        {
            if (string.IsNullOrEmpty(password) || password.Length < 12) return false;
            return password.Any(char.IsLower)
                   && password.Any(char.IsUpper)
                   && password.Any(char.IsDigit)
                   && password.Any(ch => !char.IsLetterOrDigit(ch));
        }

        /// <summary>
        /// 生成符合复杂度要求的随机密码（默认 32 位以上，含大小写/数字/符号）。
        /// </summary>
        public static string GenerateRandomPassword(int length = 32)
        {
            if (length < 12) length = 32;
            const string lower = "abcdefghijklmnopqrstuvwxyz";
            const string upper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
            const string digits = "0123456789";
            const string symbols = "!@#$%^&*()-_=+[]{};:,.<>?";
            var all = lower + upper + digits + symbols;
            var buf = new byte[length];
            EncryptTools.Compat.RngFill(buf);
            var sb = new StringBuilder(length);
            sb.Append(lower[buf[0] % lower.Length]);
            sb.Append(upper[buf[1] % upper.Length]);
            sb.Append(digits[buf[2] % digits.Length]);
            sb.Append(symbols[buf[3] % symbols.Length]);
            for (int i = 4; i < length; i++)
                sb.Append(all[buf[i] % all.Length]);
            return sb.ToString();
        }

        /// <summary>
        /// 系统随机派生密码：结合机器信息与加密随机数，每次调用都会生成不同的高强度密码。
        /// </summary>
        public static string GenerateSystemDerivedPassword()
        {
            var random = new byte[32];
            EncryptTools.Compat.RngFill(random);
            var raw = Environment.MachineName + "|" + Environment.UserName + "|" + Convert.ToBase64String(random);
            var bytes = Encoding.UTF8.GetBytes(raw);
            var hash = EncryptTools.Compat.Sha256Hash(bytes);
            var s = Convert.ToBase64String(hash).TrimEnd('=').Replace('+', '-').Replace('/', '_');
            CryptographicOperations.ZeroMemory(random);
            CryptographicOperations.ZeroMemory(bytes);
            return "Aa1!" + s;
        }

        /// <summary>
        /// 随机文件名（不含路径），扩展名 .pwd。
        /// </summary>
        public static string GenerateRandomFileName()
        {
            var buf = new byte[12];
            EncryptTools.Compat.RngFill(buf);
            return EncryptTools.Compat.ToHexString(buf) + ".pwd";
        }
    }
}
