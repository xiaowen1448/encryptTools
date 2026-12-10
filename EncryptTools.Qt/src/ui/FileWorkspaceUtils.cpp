#include "FileWorkspaceCommon.h"

#include <cstdio>

namespace FileWorkspaceUtils {

double systemCpuLoad() {
#ifdef Q_OS_WIN
  static FILETIME previousIdle{};
  static FILETIME previousKernel{};
  static FILETIME previousUser{};
  static bool initialized = false;
  FILETIME idle{};
  FILETIME kernel{};
  FILETIME user{};
  if (!GetSystemTimes(&idle, &kernel, &user)) return -1.0;
  auto value = [](const FILETIME& time) {
    return (static_cast<quint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
  };
  const quint64 idleTime = value(idle);
  const quint64 kernelTime = value(kernel);
  const quint64 userTime = value(user);
  if (initialized) {
    const quint64 idleDelta = idleTime - value(previousIdle);
    const quint64 totalDelta = (kernelTime - value(previousKernel)) +
        (userTime - value(previousUser));
    if (totalDelta > 0) {
      const double load = 1.0 - static_cast<double>(idleDelta) / totalDelta;
      previousIdle = idle;
      previousKernel = kernel;
      previousUser = user;
      return qBound(0.0, load, 1.0);
    }
  }
  previousIdle = idle;
  previousKernel = kernel;
  previousUser = user;
  initialized = true;
#endif
  return -1.0;
}

QString sizeText(qint64 bytes) {
  if (bytes < 1024) return QString("%1 B").arg(bytes);
  if (bytes < 1024 * 1024) return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
  if (bytes < 1024LL * 1024 * 1024) return QString("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1);
  return QString("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

QString completedTypeText(const QString& status, bool encrypt) {
  if (status == "已完成") return encrypt ? "已加密" : "已解密";
  if (status == "已加密-跳过") return "已加密";
  if (status == "跳过") return "已解密";
  if (status == "临时文件-跳过") return "已跳过";
  if (status == "密码文件错误") return "已跳过";
  if (status == "密码文件缺失") return "已跳过";
  if (status == "解密失败") return "失败";
  return {};
}

QIcon fileTypeIcon(const QString& typeText) {
  if (typeText.contains("已加密") || typeText.contains("旧版") || typeText.contains("已更新"))
    return QIcon(":/icons/locks/locked.svg");
  if (typeText.contains("未加密") || typeText.contains("已解密"))
    return QIcon(":/icons/locks/unlocked.svg");
  return {};
}

QPixmap mixedEncryptionPixmap(int iconSize) {
  return QIcon(":/icons/locks/mixed.svg").pixmap(iconSize * 2, iconSize);
}

QIcon mixedEncryptionIcon() {
  return QIcon(":/icons/locks/mixed.svg");
}

bool hasEncryptionSuffix(const QString& path, const QString& suffix) {
  const QString fileName = QFileInfo(path).fileName();
  auto endsWith = [&fileName](const QString& candidate) {
    return !candidate.isEmpty() && fileName.endsWith(candidate, Qt::CaseInsensitive);
  };
  return endsWith(suffix) || endsWith(".enc1") || endsWith(".enc2");
}

QStringList discover(const QStringList& roots, bool recursive,
                     const std::function<bool()>& cancel) {
  QStringList result;
  for (const QString& root : roots) {
    QFileInfo info(root);
    if (!info.exists()) continue;
    if (info.isFile()) {
      if (isTemporaryEncryptionFile(root)) continue;
      result.append(info.absoluteFilePath());
      continue;
    }
    QDirIterator it(root, QDir::Files | QDir::NoSymLinks,
                    recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
    while (it.hasNext()) {
      const QString path = it.next();
      if (isTemporaryEncryptionFile(path)) continue;
      if (cancel && cancel()) return {};
      result.append(path);
    }
  }
  result.removeDuplicates();
  return result;
}

bool replaceFileAtomically(const QString& temporaryPath, const QString& destinationPath,
                           const std::function<bool()>& cancel) {
  if (cancel && cancel()) return false;
#ifdef Q_OS_WIN
  const QString nativeTemporary = QDir::toNativeSeparators(temporaryPath);
  const QString nativeDestination = QDir::toNativeSeparators(destinationPath);
  if (ReplaceFileW(reinterpret_cast<const wchar_t*>(nativeDestination.utf16()),
      reinterpret_cast<const wchar_t*>(nativeTemporary.utf16()), nullptr,
      REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
    return true;
  if (MoveFileExW(reinterpret_cast<const wchar_t*>(nativeTemporary.utf16()),
      reinterpret_cast<const wchar_t*>(nativeDestination.utf16()),
      MOVEFILE_REPLACE_EXISTING))
    return true;
#else
  if (std::rename(temporaryPath.toLocal8Bit().constData(),
                 destinationPath.toLocal8Bit().constData()) == 0)
    return true;
#endif
  QFile source(temporaryPath);
  if (!source.open(QIODevice::ReadOnly)) return false;
  QSaveFile destination(destinationPath);
  if (!destination.open(QIODevice::WriteOnly)) return false;
  QByteArray buffer(64 * 1024, '\0');
  while (!source.atEnd()) {
    if (cancel && cancel()) return false;
    const qint64 count = source.read(buffer.data(), buffer.size());
    if (count < 0) { destination.cancelWriting(); return false; }
    if (count > 0 && destination.write(buffer.constData(), count) != count) {
      destination.cancelWriting();
      return false;
    }
  }
  if (!destination.commit()) return false;
  source.close();
  QFile::remove(temporaryPath);
  return true;
}

bool filesIdentical(const QString& firstPath, const QString& secondPath) {
  QFile first(firstPath);
  QFile second(secondPath);
  if (!first.open(QIODevice::ReadOnly) || !second.open(QIODevice::ReadOnly)) return false;
  if (first.size() != second.size()) return false;
  while (!first.atEnd()) {
    const QByteArray firstBlock = first.read(64 * 1024);
    const QByteArray secondBlock = second.read(64 * 1024);
    if (firstBlock != secondBlock) return false;
  }
  return true;
}

bool removeFileAllowingReadOnly(const QString& path) {
  QFile file(path);
  if (!file.exists()) return true;
  if (file.remove()) return true;

  const QFile::Permissions originalPermissions = file.permissions();
  const QFile::Permissions writablePermissions = originalPermissions |
      QFileDevice::WriteOwner | QFileDevice::WriteUser |
      QFileDevice::WriteGroup | QFileDevice::WriteOther;
  if (!file.setPermissions(writablePermissions)) return false;
  Logger::writeInternal(QString("Cleared read-only attribute before deleting: %1").arg(path));
  if (file.remove()) return true;
  file.setPermissions(originalPermissions);
  return false;
}

QString decryptedDestinationPath(const QString& source, const QString& suffix) {
  QFileInfo info(source);
  const QString originalName = EncryptTools::CryptoService::originalFileName(source);
  if (!originalName.isEmpty()) return info.absolutePath() + "/" + originalName;
  QString fileName = info.fileName();
  auto stripSuffix = [&fileName](const QString& candidate) {
    if (candidate.isEmpty() || !fileName.endsWith(candidate, Qt::CaseInsensitive)) return false;
    fileName.chop(candidate.size());
    return true;
  };
  if (!stripSuffix(suffix)) {
    if (!stripSuffix(".enc1")) stripSuffix(".enc2");
  }
  if (fileName.isEmpty() || fileName == info.fileName())
    return info.absoluteFilePath() + ".decrypted";
  return info.absolutePath() + "/" + fileName;
}

bool isTemporaryEncryptionFile(const QString& path) {
  const QString fileName = QFileInfo(path).fileName();
  return fileName.contains(".decrypting.tmp", Qt::CaseInsensitive) ||
         fileName.contains(".encrypting.tmp", Qt::CaseInsensitive) ||
         fileName.contains(".header-updating.tmp", Qt::CaseInsensitive);
}

QString outputPath(const QString& source, bool encrypt, bool inPlace, const QString& suffix,
                   bool randomName, bool stackSuffix) {
  QFileInfo info(source);
  if (encrypt && stackSuffix) {
    QString name = info.fileName();
    if (!suffix.isEmpty()) name.append(suffix);
    return info.absolutePath() + "/" + name;
  }
  if (!inPlace) {
    if (!encrypt) {
      const QString base = decryptedDestinationPath(source, suffix);
      QString candidate = base;
      int index = 1;
      while (QFileInfo::exists(candidate)) candidate = base + QString("_%1").arg(index++);
      return candidate;
    }
  }
  if (encrypt) {
    QString name = randomName ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                              : info.fileName();
    if (!suffix.isEmpty()) {
      if (!randomName) {
        while (name.endsWith(suffix, Qt::CaseInsensitive)) name.chop(suffix.size());
      }
      if (name.isEmpty()) name = info.fileName();
      name.append(suffix);
      if (name == info.fileName())
        return inPlace ? source + ".encrypting.tmp" : source + ".encrypted";
    }
    return info.absolutePath() + "/" + name;
  }
  return source + ".decrypting.tmp";
}

}
