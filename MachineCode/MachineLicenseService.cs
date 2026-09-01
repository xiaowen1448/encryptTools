using System;
using System.IO;
using System.Collections;
using System.Security.Cryptography;
using System.Text;

namespace EncryptTools.MachineCode
{
    public sealed class MachineLicenseResult
    {
        public string MachineCode { get; set; } = "";
        public int Days { get; set; }
        public string LicenseId { get; set; } = "";
        public string GeneratedDate { get; set; } = "";
        public string CardKey { get; set; } = "";
        public string BackupPath { get; set; } = "";
    }

    /// <summary>机器码、RSA 密钥和卡密生成的统一服务，与包装器激活格式保持一致。</summary>
    public static class MachineLicenseService
    {
        public static string KeyDirectory => Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "EncryptTools", "MachineLicenseKeys");

        public static string PrivateKeyPath => Path.Combine(KeyDirectory, "private_key.xml");
        public static string PublicKeyPath => Path.Combine(KeyDirectory, "public_key.xml");

        public static void EnsureKeys()
        {
            Directory.CreateDirectory(KeyDirectory);
            if (File.Exists(PrivateKeyPath) && File.Exists(PublicKeyPath)) return;
            using (var rsa = RSA.Create(2048))
            {
                WriteAtomic(PrivateKeyPath, rsa.ToXmlString(true));
                WriteAtomic(PublicKeyPath, rsa.ToXmlString(false));
            }
        }

        public static string LoadPrivateKey() { EnsureKeys(); return File.ReadAllText(PrivateKeyPath); }
        public static string LoadPublicKey() { EnsureKeys(); return File.ReadAllText(PublicKeyPath); }

        public static string GetCurrentMachineCode()
        {
            var raw = GetWmi("Win32_Processor", "ProcessorId") + "|" +
                      GetWmi("Win32_BaseBoard", "SerialNumber") + "|" +
                      GetWmi("Win32_LogicalDisk", "VolumeSerialNumber", "DeviceID='C:'");
            using (var sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(Encoding.UTF8.GetBytes(raw))).Replace("-", "");
        }

        public static MachineLicenseResult CreateCardKey(string machineCode, int days, string backupDirectory)
        {
            if (string.IsNullOrWhiteSpace(machineCode)) throw new ArgumentException("机器码不能为空", nameof(machineCode));
            if (days <= 0 || days > 36500) throw new ArgumentOutOfRangeException(nameof(days), "授权天数必须为 1–36500");
            EnsureKeys();

            var generatedDate = DateTime.Now.ToString("yyyy-MM-dd");
            var licenseId = CreateLicenseId();
            var signingText = machineCode + "|" + days + "|" + licenseId + "|" + generatedDate;
            string signature;
            using (var rsa = RSA.Create())
            {
                rsa.FromXmlString(LoadPrivateKey());
                signature = Convert.ToBase64String(rsa.SignData(
                    Encoding.UTF8.GetBytes(signingText), HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1));
            }

            var json = "{\"machine\":\"" + Escape(machineCode) + "\",\"days\":\"" + days +
                       "\",\"sign\":\"" + Escape(signature) + "\",\"licId\":\"" + licenseId +
                       "\",\"genDate\":\"" + generatedDate + "\"}";
            var cardKey = EncryptCard(json, machineCode);

            Directory.CreateDirectory(backupDirectory);
            var backupPath = Path.Combine(backupDirectory,
                "license_" + DateTime.Now.ToString("yyyyMMdd_HHmmss") + "_" + licenseId.Substring(0, 8) + ".lic");
            File.WriteAllText(backupPath, cardKey, Encoding.UTF8);
            return new MachineLicenseResult
            {
                MachineCode = machineCode,
                Days = days,
                LicenseId = licenseId,
                GeneratedDate = generatedDate,
                CardKey = cardKey,
                BackupPath = backupPath
            };
        }

        private static string EncryptCard(string json, string machineCode)
        {
            var machinePart = machineCode.Length >= 32 ? machineCode.Substring(0, 32) : machineCode.PadRight(32, '0');
            string key;
            using (var sha = SHA256.Create())
                key = Convert.ToBase64String(sha.ComputeHash(Encoding.UTF8.GetBytes(machinePart))).Substring(0, 32);
            using (var aes = Aes.Create())
            {
                aes.Key = Encoding.UTF8.GetBytes(key);
                aes.GenerateIV();
                byte[] encrypted;
                using (var encryptor = aes.CreateEncryptor())
                    encrypted = encryptor.TransformFinalBlock(Encoding.UTF8.GetBytes(json), 0, Encoding.UTF8.GetByteCount(json));
                var result = new byte[aes.IV.Length + encrypted.Length];
                Buffer.BlockCopy(aes.IV, 0, result, 0, aes.IV.Length);
                Buffer.BlockCopy(encrypted, 0, result, aes.IV.Length, encrypted.Length);
                return Convert.ToBase64String(result);
            }
        }

        private static string CreateLicenseId()
        {
            const string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
            var bytes = new byte[16];
            using (var rng = RandomNumberGenerator.Create()) rng.GetBytes(bytes);
            var result = new StringBuilder(16);
            for (var i = 0; i < bytes.Length; i++) result.Append(alphabet[bytes[i] % alphabet.Length]);
            return result.ToString();
        }

        private static string GetWmi(string className, string property, string? where = null)
        {
            try
            {
                var query = where == null ? "SELECT " + property + " FROM " + className :
                    "SELECT " + property + " FROM " + className + " WHERE " + where;
                // 反射调用让 net48 与 net8-windows 共用同一份实现；项目负责携带对应管理程序集。
                var searcherType = Type.GetType("System.Management.ManagementObjectSearcher, System.Management", false);
                if (searcherType == null) return "";
                using (var searcher = (IDisposable?)Activator.CreateInstance(searcherType, new object[] { query }))
                {
                    var collection = searcherType.GetMethod("Get", Type.EmptyTypes)?.Invoke(searcher, null) as IEnumerable;
                    if (collection == null) return "";
                    foreach (var item in collection)
                    {
                        if (item == null) continue;
                        var value = item.GetType().GetProperty("Item")?.GetValue(item, new object[] { property });
                        return value?.ToString()?.Trim() ?? "";
                    }
                }
            }
            catch { }
            return "";
        }

        private static string Escape(string value) => value.Replace("\\", "\\\\").Replace("\"", "\\\"");

        private static void WriteAtomic(string path, string value)
        {
            var temp = path + ".tmp";
            File.WriteAllText(temp, value, Encoding.UTF8);
            if (File.Exists(path)) File.Delete(path);
            File.Move(temp, path);
        }
    }
}
