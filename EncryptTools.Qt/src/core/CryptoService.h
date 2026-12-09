#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

#include <functional>

namespace EncryptTools {
enum class Algorithm { AesCbc = 1, AesGcm = 2 };

struct ResumeSnapshot {
  bool valid = false;
  bool complete = false;
  qint64 processedBytes = 0;
  qint64 totalBytes = 0;
};

class CryptoService {
public:
  static constexpr int DefaultIterations = 600000;
  static constexpr int DefaultKeySizeBits = 256;
  static constexpr int BufferSize = 4 * 1024 * 1024;

  static bool isWxEncryptedFile(const QString& path);
  static QString originalFileName(const QString& path);
  static Algorithm algorithm(const QString& path);
  static int iterations(const QString& path);
  static int keySizeBits(const QString& path);
  static int kdfId(const QString& path);
  static qint64 plaintextLength(const QString& path);
  static QString contentType(const QString& path);
  static QDateTime encryptionTime(const QString& path);
  static QList<QList<QByteArray>> passwordFileLayers(const QString& path);
  static QList<QByteArray> passwordFileHashes(const QString& path);
  static QList<QString> passwordFileNames(const QString& path);
  static QByteArray passwordFileHash(const QString& path);
  static bool matchesPasswordFile(const QString& path, const QByteArray& passwordFileHash);
  static int headerVersion(const QString& path);
  static qint64 headerSize(const QString& path);
  static bool needsHeaderUpdate(const QString& path);
  static bool updateHeaderInfo(const QString& path,
                               const QHash<QByteArray, QString>& passwordFilesByHash,
                               QString* error = nullptr,
                               std::function<void(int)> progress = {},
                               std::function<bool()> cancel = {},
                               const QString& temporaryPath = {});
  static ResumeSnapshot prepareResume(const QString& inputPath, const QString& outputPath,
                                      bool encrypt);

  void encryptFile(const QString& inputPath, const QString& outputPath,
                   Algorithm algorithm, const QString& password, int iterations,
                   int aesKeySizeBits, const QList<QByteArray>& passwordFileHashes = {},
                   std::function<void(qint64)> progress = {},
                   std::function<void(const QString&)> log = {},
                   std::function<bool()> cancel = {},
                   const QList<QString>& passwordFileNames = {},
                   bool resume = false,
                   int headerVersionOverride = 0);

  void decryptFile(const QString& inputPath, const QString& outputPath,
                   const QString& password, const QList<QByteArray>& passwordFileHashes = {},
                   std::function<void(qint64)> progress = {},
                   std::function<void(const QString&)> log = {},
                   std::function<bool()> cancel = {},
                   bool resume = false);
};
}
