#pragma once

#include <QByteArray>
#include <QString>

#include <functional>

namespace EncryptTools {
enum class Algorithm { AesCbc = 1, AesGcm = 2 };

class CryptoService {
public:
  static constexpr int DefaultIterations = 600000;
  static constexpr int DefaultKeySizeBits = 256;
  static constexpr int BufferSize = 4 * 1024 * 1024;

  static bool isWxEncryptedFile(const QString& path);
  static QString originalFileName(const QString& path);

  void encryptFile(const QString& inputPath, const QString& outputPath,
                   Algorithm algorithm, const QString& password, int iterations,
                   int aesKeySizeBits, const QByteArray& passwordFileHash = {},
                   std::function<void(qint64)> progress = {},
                   std::function<void(const QString&)> log = {},
                   std::function<bool()> cancel = {});

  void decryptFile(const QString& inputPath, const QString& outputPath,
                   const QString& password, const QByteArray& passwordFileHash = {},
                   std::function<void(qint64)> progress = {},
                   std::function<void(const QString&)> log = {},
                   std::function<bool()> cancel = {});
};
}
