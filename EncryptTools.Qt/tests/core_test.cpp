#include <QCoreApplication>
#include <QFile>
#include <QString>
#include <QTemporaryDir>

#include <iostream>

#include "core/CryptoService.h"
#include "core/PasswordFile.h"

namespace {
QByteArray read(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read");
  return file.readAll();
}
}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  const QString root = "/tmp/encrypttools-vectors";
  const QString password = "vector-password";
  const QByteArray plaintext = read(root + "/plain.txt");
  try {
    EncryptTools::CryptoService crypto;
    crypto.decryptFile(root + "/gcm.enc2", root + "/gcm.cpp.out", password);
    crypto.decryptFile(root + "/cbc.enc1", root + "/cbc.cpp.out", password);
    if (read(root + "/gcm.cpp.out") != plaintext || read(root + "/cbc.cpp.out") != plaintext)
      throw std::runtime_error("legacy vector decrypt mismatch");
    if (PasswordFile::load(root + "/test.pwd") != password)
      throw std::runtime_error("password file mismatch");

    crypto.encryptFile(root + "/plain.txt", root + "/gcm.cpp.enc2", EncryptTools::Algorithm::AesGcm,
                       password, 100000, 256);
    crypto.encryptFile(root + "/plain.txt", root + "/cbc.cpp.enc1", EncryptTools::Algorithm::AesCbc,
                       password, 100000, 256);
    PasswordFile::save(password, root + "/cpp.pwd");
    std::cout << "C++ core tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
