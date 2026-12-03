#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>
#include <stdexcept>

#include "core/CryptoService.h"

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

bool cancelAfter(qint64& processed, qint64 threshold) {
  return processed >= threshold;
}

void testAlgorithm(EncryptTools::CryptoService& crypto, const QString& directory,
                   EncryptTools::Algorithm algorithm, const QByteArray& plaintext) {
  const QString name = algorithm == EncryptTools::Algorithm::AesGcm ? "gcm" : "cbc";
  const QString source = QDir(directory).filePath(name + "-resume-source.bin");
  const QString encrypted = QDir(directory).filePath(name + "-resume.enc2");
  writeFile(source, plaintext);

  qint64 encryptProcessed = 0;
  bool encryptCanceled = false;
  try {
    crypto.encryptFile(source, encrypted, algorithm, "resume-password", 100000, 256,
                       {}, [&](qint64 bytes) { encryptProcessed += bytes; }, {},
                       [&] { return cancelAfter(encryptProcessed, plaintext.size() / 2); });
  } catch (const std::exception&) {
    encryptCanceled = true;
  }
  require(encryptCanceled, "large encryption should stop at the requested checkpoint");
  require(QFileInfo::exists(encrypted), "stopped encryption must preserve its partial output");

  const EncryptTools::ResumeSnapshot encryptSnapshot =
      EncryptTools::CryptoService::prepareResume(source, encrypted, true);
  require(encryptSnapshot.valid, "partial encryption should produce a valid resume snapshot");
  require(!encryptSnapshot.complete, "encryption checkpoint should not be complete");
  require(encryptSnapshot.processedBytes >= plaintext.size() / 2 &&
              encryptSnapshot.processedBytes < plaintext.size(),
          "encryption resume offset should remain near the stopping point");

  qint64 resumedEncryptProcessed = 0;
  crypto.encryptFile(source, encrypted, algorithm, "resume-password", 100000, 256,
                     {}, [&](qint64 bytes) { resumedEncryptProcessed += bytes; }, {}, {},
                     {}, true);
  require(resumedEncryptProcessed == plaintext.size() - encryptSnapshot.processedBytes,
          "resumed encryption should only process the remaining bytes");

  const QString decrypted = QDir(directory).filePath(name + "-resume.out");
  crypto.decryptFile(encrypted, decrypted, "resume-password");
  require(readFile(decrypted) == plaintext, "resumed encryption must round-trip correctly");

  const QString partialDecrypted = QDir(directory).filePath(name + "-partial.out");
  const qint64 encryptedSize = QFileInfo(encrypted).size();
  qint64 decryptProcessed = 0;
  bool decryptCanceled = false;
  try {
    crypto.decryptFile(encrypted, partialDecrypted, "resume-password", {},
                       [&](qint64 bytes) { decryptProcessed += bytes; }, {},
                       [&] { return cancelAfter(decryptProcessed, encryptedSize / 2); });
  } catch (const std::exception&) {
    decryptCanceled = true;
  }
  require(decryptCanceled, "large decryption should stop at the requested checkpoint");
  require(QFileInfo::exists(partialDecrypted),
          "stopped decryption must preserve its partial output");

  const EncryptTools::ResumeSnapshot decryptSnapshot =
      EncryptTools::CryptoService::prepareResume(encrypted, partialDecrypted, false);
  require(decryptSnapshot.valid, "partial decryption should produce a valid resume snapshot");
  require(!decryptSnapshot.complete, "decryption checkpoint should not be complete");
  require(decryptSnapshot.processedBytes >= encryptedSize / 2 &&
              decryptSnapshot.processedBytes < encryptedSize,
          "decryption resume offset should remain near the stopping point");

  qint64 resumedDecryptProcessed = 0;
  crypto.decryptFile(encrypted, partialDecrypted, "resume-password", {},
                     [&](qint64 bytes) { resumedDecryptProcessed += bytes; }, {}, {}, true);
  require(readFile(partialDecrypted) == plaintext,
          "resumed decryption must restore the original file");
}

}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  try {
    QTemporaryDir directory;
    require(directory.isValid(), "cannot create temporary directory");
    QByteArray plaintext(EncryptTools::CryptoService::BufferSize * 2 + 12345, '\0');
    for (qsizetype index = 0; index < plaintext.size(); ++index)
      plaintext[index] = static_cast<char>((index * 31 + 7) & 0xFF);

    EncryptTools::CryptoService crypto;
    testAlgorithm(crypto, directory.path(), EncryptTools::Algorithm::AesGcm, plaintext);
    testAlgorithm(crypto, directory.path(), EncryptTools::Algorithm::AesCbc, plaintext);
    std::cout << "Crypto resume tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
