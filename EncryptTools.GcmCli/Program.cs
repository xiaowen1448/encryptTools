using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EncryptTools;

namespace EncryptTools.GcmCli
{
    internal static class Program
    {
        private static async Task<int> Main(string[] args)
        {
            try
            {
                if (Array.IndexOf(args, "--decrypt-pwd") >= 0)
                    return DecryptPasswordCommand(args);
                if (Array.IndexOf(args, "--encrypt-pwd") >= 0)
                    return EncryptPasswordCommand(args);
                return await FileCommandAsync(args);
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine(ex.Message);
                return 1;
            }
        }

        private static int DecryptPasswordCommand(string[] args)
        {
            string? input = GetOption(args, "--input");
            string? masterPassword = GetSecret(args, "--master-password", "--master-password-file");
            if (string.IsNullOrEmpty(input))
            {
                Console.Error.WriteLine("Usage: --decrypt-pwd --input <path> [--master-password <value> | --master-password-file <path>]");
                return 1;
            }

            Console.Out.Write(PasswordFileHelper.LoadPasswordFromFile(input, masterPassword));
            return 0;
        }

        private static int EncryptPasswordCommand(string[] args)
        {
            string? output = GetOption(args, "--output");
            string? passwordFile = GetOption(args, "--password-file");
            if (string.IsNullOrEmpty(output) || string.IsNullOrEmpty(passwordFile))
            {
                Console.Error.WriteLine("Usage: --encrypt-pwd --output <path> --password-file <path>");
                return 1;
            }

            string password = File.ReadAllText(passwordFile).Trim();
            if (string.IsNullOrEmpty(password))
                throw new InvalidDataException("Empty password.");
            PasswordFileHelper.SavePasswordToFile(password, output);
            return 0;
        }

        private static async Task<int> FileCommandAsync(string[] args)
        {
            bool encrypt = Array.IndexOf(args, "--encrypt") >= 0;
            if (!encrypt && Array.IndexOf(args, "--decrypt") < 0)
                throw new ArgumentException("Specify --encrypt or --decrypt.");

            string? input = GetOption(args, "--input");
            string? output = GetOption(args, "--output");
            string? passwordFile = GetOption(args, "--password-file");
            string? passwordHashFile = GetOption(args, "--pwd-hash-file");
            if (string.IsNullOrEmpty(input) || string.IsNullOrEmpty(output) || string.IsNullOrEmpty(passwordFile))
                throw new ArgumentException("Usage: --encrypt|--decrypt --input <path> --output <path> --password-file <path> [--pwd-hash-file <raw-bytes-file>]");

            string password = File.ReadAllText(passwordFile).Trim();
            if (string.IsNullOrEmpty(password))
                throw new InvalidDataException("Empty password.");

            byte[]? passwordHash = null;
            if (!string.IsNullOrEmpty(passwordHashFile))
            {
                passwordHash = File.ReadAllBytes(passwordHashFile);
                if (passwordHash.Length > 128)
                    throw new InvalidDataException("pwd-hash-file: length must be <= 128 bytes.");
            }

            var crypto = new CryptoService();
            if (encrypt)
            {
                await crypto.EncryptFileAsync(
                    input,
                    output,
                    CryptoAlgorithm.AesGcm,
                    password,
                    CryptoService.DefaultIterations,
                    CryptoService.DefaultKeySizeBits,
                    progress: null,
                    CancellationToken.None,
                    passwordHash);
            }
            else
            {
                await crypto.DecryptFileAsync(
                    input,
                    output,
                    password,
                    progress: null,
                    CancellationToken.None,
                    passwordHash);
            }
            return 0;
        }

        private static string? GetOption(string[] args, string name)
        {
            int index = Array.IndexOf(args, name);
            return index >= 0 && index + 1 < args.Length ? args[index + 1] : null;
        }

        private static string? GetSecret(string[] args, string valueOption, string fileOption)
        {
            string? file = GetOption(args, fileOption);
            if (!string.IsNullOrEmpty(file))
                return File.ReadAllText(file).Trim();
            return GetOption(args, valueOption);
        }
    }
}
