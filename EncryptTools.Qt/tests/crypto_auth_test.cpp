#include <QCryptographicHash>
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

#include <iostream>
#include <stdexcept>

#include "core/CryptoService.h"
#include "core/PasswordFile.h"
#include "core/PasswordService.h"

namespace {

const QByteArray plaintext = "wrong-password-regression-test";

void writeFile(const QString& path, const QByteArray& data) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
    throw std::runtime_error("cannot write test file");
}

QByteArray readFile(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read test file");
  return file.readAll();
}

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

void expectDecryptFailure(EncryptTools::CryptoService& crypto, const QString& input,
                          const QString& output, const QString& password,
                          const QList<QByteArray>& passwordFileHashes) {
  bool failed = false;
  try {
    crypto.decryptFile(input, output, password, passwordFileHashes);
  } catch (const std::exception&) {
    failed = true;
  }
  require(failed, "wrong credentials should fail decryption");
  require(!QFile::exists(output), "failed decryption should remove partial output");
}

}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  try {
    QTemporaryDir directory;
    require(directory.isValid(), "cannot create temporary directory");
    const QString source = directory.filePath("plain.txt");
    writeFile(source, plaintext);

    const QByteArray hashA = QCryptographicHash::hash("password-file-a",
                                                      QCryptographicHash::Sha256);
    const QByteArray hashB = QCryptographicHash::hash("password-file-b",
                                                      QCryptographicHash::Sha256);
    EncryptTools::CryptoService crypto;

    const QString gcmFile = directory.filePath("gcm.enc2");
    crypto.encryptFile(source, gcmFile, EncryptTools::Algorithm::AesGcm,
                       "correct-password", 100000, 256, {hashA}, {}, {}, {},
                       {"a.pwd"});
    require(EncryptTools::CryptoService::matchesPasswordFile(gcmFile, hashA),
            "matching password file should be accepted");
    require(!EncryptTools::CryptoService::matchesPasswordFile(gcmFile, hashB),
            "different password file should be rejected");
    require(EncryptTools::CryptoService::passwordFileHash(gcmFile) == hashA,
            "encrypted header should carry the password file fingerprint");
    require(EncryptTools::CryptoService::passwordFileNames(gcmFile) ==
                QList<QString>{"a.pwd"},
            "encrypted header should carry the password file name");
    require(EncryptTools::CryptoService::algorithm(gcmFile) ==
                EncryptTools::Algorithm::AesGcm &&
            EncryptTools::CryptoService::iterations(gcmFile) == 100000 &&
            EncryptTools::CryptoService::keySizeBits(gcmFile) == 256 &&
            EncryptTools::CryptoService::encryptionTime(gcmFile).isValid(),
            "encrypted header should carry algorithm and encryption metadata");
    expectDecryptFailure(crypto, gcmFile, directory.filePath("wrong-gcm.out"),
                         "correct-password", {hashB});

    const QString cbcFile = directory.filePath("cbc.enc1");
    crypto.encryptFile(source, cbcFile, EncryptTools::Algorithm::AesCbc,
                       "correct-password", 100000, 256);
    expectDecryptFailure(crypto, cbcFile, directory.filePath("wrong-cbc.out"),
                         "wrong-password", {});

    const QString output = directory.filePath("correct.out");
    crypto.decryptFile(gcmFile, output, "correct-password", {hashA});
    require(readFile(output) == plaintext, "correct credentials should decrypt");

    const QString innerFile = directory.filePath("layered.txt.enc2");
    const QString outerFile = directory.filePath("layered.txt.enc2.enc2");
    crypto.encryptFile(source, innerFile, EncryptTools::Algorithm::AesGcm,
                       "inner-password", 100000, 256, {hashA}, {}, {}, {},
                       {"a.pwd"});
    crypto.encryptFile(innerFile, outerFile, EncryptTools::Algorithm::AesGcm,
                       "outer-password", 100000, 256, {hashB}, {}, {}, {},
                       {"b.pwd"});
    const QList<QByteArray> outerHashes =
        EncryptTools::CryptoService::passwordFileHashes(outerFile);
    require(outerHashes.size() == 2 && outerHashes.at(0) == hashB &&
                outerHashes.at(1) == hashA,
            "multi-layer header should carry every password file fingerprint");
    require(EncryptTools::CryptoService::passwordFileNames(outerFile) ==
                QList<QString>{"b.pwd", "a.pwd"},
            "multi-layer header should carry every password file name");
    const QString firstDecrypt = directory.filePath("layered.once");
    crypto.decryptFile(outerFile, firstDecrypt, "outer-password", {hashB});
    require(EncryptTools::CryptoService::isWxEncryptedFile(firstDecrypt),
            "first decryption should reveal the inner encrypted layer");
    require(EncryptTools::CryptoService::passwordFileHash(firstDecrypt) == hashA,
            "inner layer should carry its own password file fingerprint");
    const QString secondDecrypt = directory.filePath("layered.twice");
    crypto.decryptFile(firstDecrypt, secondDecrypt, "inner-password", {hashA});
    require(readFile(secondDecrypt) == plaintext,
            "second decryption should restore the original file");

    const QString multiFile = directory.filePath("multi-password.enc2");
    const QString multiOutput = directory.filePath("multi-password.out");
    crypto.encryptFile(source, multiFile, EncryptTools::Algorithm::AesGcm,
                       "combined-secret", 100000, 256, {hashA, hashB}, {}, {}, {},
                       {"a.pwd", "b.pwd"});
    expectDecryptFailure(crypto, multiFile, directory.filePath("multi-missing-a.out"),
                         "combined-secret", {hashB});
    expectDecryptFailure(crypto, multiFile, directory.filePath("multi-missing-b.out"),
                         "combined-secret", {hashA});
    crypto.decryptFile(multiFile, multiOutput, "combined-secret", {hashB, hashA});
    require(readFile(multiOutput) == plaintext,
            "all password files should be required for decryption");

    const QString passwordFile = directory.filePath("imported.password");
    PasswordFile::save("imported-password", passwordFile);
    require(PasswordService::validate(readFile(passwordFile)),
            "valid password file should pass import validation");
    require(!PasswordService::validate("not-a-password-file"),
            "invalid password file should fail import validation");

    QByteArray tamperedPasswordFile = readFile(passwordFile);
    tamperedPasswordFile[tamperedPasswordFile.size() - 1] ^= 0x01;
    require(!PasswordService::validate(tamperedPasswordFile),
            "tampered password file must fail authentication");

    std::cout << "Crypto auth tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
