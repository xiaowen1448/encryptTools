#include <QCryptographicHash>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>
#include <stdexcept>

#include "core/CryptoService.h"
#include "core/PasswordFile.h"

namespace {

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

void testAlgorithm(EncryptTools::CryptoService& crypto, const QTemporaryDir& directory,
                   EncryptTools::Algorithm algorithm, const QByteArray& plaintext) {
  const QString name = algorithm == EncryptTools::Algorithm::AesGcm ? "gcm" : "cbc";
  const QString source = directory.filePath(name + "-header-source.bin");
  const QString encrypted = directory.filePath(name + "-header.enc2");
  writeFile(source, plaintext);

  const QString passwordPath = directory.filePath("header.pwd");
  PasswordFile::save("header-password", passwordPath);
  const QByteArray hash = QCryptographicHash::hash(readFile(passwordPath), QCryptographicHash::Sha256);
  crypto.encryptFile(source, encrypted, algorithm, "header-password", 100000, 256,
                     {hash}, {}, {}, {}, {"header.pwd"}, false, 7);
  const int legacyVersion = EncryptTools::CryptoService::headerVersion(encrypted);
  if (legacyVersion != 7)
    throw std::runtime_error(("expected legacy v7 header, got " + std::to_string(legacyVersion)).c_str());

  QHash<QByteArray, QString> passwordFiles;
  passwordFiles.insert(hash, passwordPath);
  QString error;
  require(EncryptTools::CryptoService::updateHeaderInfo(encrypted, passwordFiles, &error),
          "matching password file should allow header migration");
  require(EncryptTools::CryptoService::headerVersion(encrypted) == 10,
          "matching old file should be migrated to the authenticated v10 header format");
  require(EncryptTools::CryptoService::kdfId(encrypted) == 1,
          "migrated header should identify PBKDF2-HMAC-SHA256");
  require(EncryptTools::CryptoService::plaintextLength(encrypted) == plaintext.size(),
          "migrated header should record the exact plaintext length");
  require(!EncryptTools::CryptoService::contentType(encrypted).isEmpty(),
          "migrated header should record the file content type");

  const QString output = directory.filePath(name + "-header.out");
  crypto.decryptFile(encrypted, output, "header-password", {hash});
  require(readFile(output) == plaintext,
          "migrated header must preserve the original encrypted payload");

  const QString partial = directory.filePath(name + "-header-partial.out");
  const qint64 encryptedSize = QFileInfo(encrypted).size();
  qint64 processed = 0;
  bool canceled = false;
  try {
    crypto.decryptFile(encrypted, partial, "header-password", {hash},
                       [&](qint64 bytes) { processed += bytes; }, {},
                       [&] { return processed >= encryptedSize / 2; });
  } catch (const std::exception&) {
    canceled = true;
  }
  require(canceled, "migrated file should support checkpointed decryption");
  require(EncryptTools::CryptoService::prepareResume(encrypted, partial, false).valid,
          "migrated file should produce a valid resume snapshot");
  crypto.decryptFile(encrypted, partial, "header-password", {hash}, {}, {}, {}, true);
  require(readFile(partial) == plaintext,
          "resumed decryption must work with the migrated authentication header");

  require(EncryptTools::CryptoService::updateHeaderInfo(encrypted, passwordFiles, &error),
          "updating an already migrated file should be harmless");

  const QString paused = directory.filePath(name + "-header-paused.enc2");
  const QString pausedTemp = paused + ".header-updating.tmp";
  crypto.encryptFile(source, paused, algorithm, "header-password", 100000, 256,
                     {hash}, {}, {}, {}, {"header.pwd"}, false, 7);
  int pausedProgress = 0;
  const bool pausedResult = EncryptTools::CryptoService::updateHeaderInfo(
      paused, passwordFiles, &error,
      [&](int percent) { pausedProgress = percent; },
      [&] { return pausedProgress >= 30; }, pausedTemp);
  require(!pausedResult, "header update should stop when cancellation is requested");
  require(EncryptTools::CryptoService::headerVersion(paused) == 7,
          "paused header update must leave the source header unchanged");
  require(QFileInfo::exists(pausedTemp) && QFileInfo(pausedTemp).size() > 0,
          "paused header update should keep a partial temporary file");
  require(EncryptTools::CryptoService::updateHeaderInfo(
              paused, passwordFiles, &error, {}, {}, pausedTemp),
          "header update should resume from its partial temporary file");
  require(!QFileInfo::exists(pausedTemp),
          "successful header update should remove its temporary file");
  const QString pausedOutput = directory.filePath(name + "-header-paused.out");
  crypto.decryptFile(paused, pausedOutput, "header-password", {hash});
  require(readFile(pausedOutput) == plaintext,
          "resumed header update must preserve the encrypted payload");

  const QString mismatched = directory.filePath(name + "-mismatched.enc2");
  const QString otherPasswordPath = directory.filePath("other.pwd");
  PasswordFile::save("other-password", otherPasswordPath);
  const QByteArray otherHash = QCryptographicHash::hash(readFile(otherPasswordPath), QCryptographicHash::Sha256);
  crypto.encryptFile(source, mismatched, algorithm, "other-password", 100000, 256,
                     {otherHash}, {}, {}, {}, {"other.pwd"}, false, 7);
  require(!EncryptTools::CryptoService::updateHeaderInfo(mismatched, passwordFiles, &error),
          "files without matching password files must not be migrated");
  require(EncryptTools::CryptoService::headerVersion(mismatched) == 7,
          "mismatched file header must remain unchanged");

  const QString modern = directory.filePath(name + "-modern.enc2");
  crypto.encryptFile(source, modern, algorithm, "modern-password", 100000, 256);
  require(EncryptTools::CryptoService::headerVersion(modern) == 10,
          "new files should use the complete v10 header");
  require(EncryptTools::CryptoService::plaintextLength(modern) == plaintext.size(),
          "new files should record the plaintext length");
  require(!EncryptTools::CryptoService::contentType(modern).isEmpty(),
          "new files should record the file content type");

  QByteArray tampered = readFile(modern);
  const qint64 headerSize = EncryptTools::CryptoService::headerSize(modern);
  require(headerSize > 0, "encrypted file should expose its header size");
  tampered[headerSize - 1] = static_cast<char>(static_cast<unsigned char>(tampered[headerSize - 1]) ^ 0x01);
  const QString tamperedPath = directory.filePath(name + "-tampered.enc2");
  writeFile(tamperedPath, tampered);
  bool rejected = false;
  try {
    crypto.decryptFile(tamperedPath, directory.filePath(name + "-tampered.out"),
                       "modern-password");
  } catch (const std::exception&) {
    rejected = true;
  }
  require(rejected, "tampered header metadata must be rejected");
}

}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  try {
    QTemporaryDir directory;
    require(directory.isValid(), "cannot create temporary directory");
    QByteArray plaintext(EncryptTools::CryptoService::BufferSize * 2 + 123, '\0');
    for (qsizetype index = 0; index < plaintext.size(); ++index)
      plaintext[index] = static_cast<char>((index * 17 + 3) & 0xFF);

    EncryptTools::CryptoService crypto;
    testAlgorithm(crypto, directory, EncryptTools::Algorithm::AesGcm, plaintext);
    testAlgorithm(crypto, directory, EncryptTools::Algorithm::AesCbc, plaintext);
    std::cout << "Crypto header update tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
