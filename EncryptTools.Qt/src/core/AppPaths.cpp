#include "AppPaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>

namespace AppPaths {
QString programDirectory() { return QDir::cleanPath(QCoreApplication::applicationDirPath()); }

QString dataDirectory() {
  QString base;
#ifdef Q_OS_WIN
  base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  if (base.isEmpty())
    base = QDir::homePath() + "/AppData/Local";
#elif defined(Q_OS_MACOS)
  base = QDir::homePath() + "/Library/Application Support";
#else
  base = qEnvironmentVariable("XDG_DATA_HOME");
  if (base.isEmpty())
    base = QDir::homePath() + "/.local/share";
#endif
  return QDir::cleanPath(base + "/encryptTools");
}

QString passwordDirectoryFor(const QString& programDirectory, const QString& dataDirectory) {
  const QString local = QDir(programDirectory).filePath("pwd");
  if (QDir().mkpath(local) && QFileInfo(local).isWritable()) return local;
  const QString user = QDir(dataDirectory).filePath("password");
  QDir().mkpath(user);
  return user;
}

QString passwordDirectory() {
  return passwordDirectoryFor(programDirectory(), dataDirectory());
}
QString iconDirectory() { return QDir(programDirectory()).filePath("ico"); }

QString logDirectoryFor(const QString& programDirectory, const QString& dataDirectory) {
  const QString preferred = QDir::cleanPath(QDir(programDirectory).filePath("log"));
  const QFileInfo preferredInfo(preferred);
  if (preferredInfo.isDir() && preferredInfo.isWritable()) return preferred;

  const QFileInfo programInfo(programDirectory);
  if (!preferredInfo.exists() && programInfo.isDir() && programInfo.isWritable() &&
      QDir().mkpath(preferred) && QFileInfo(preferred).isWritable())
    return preferred;

  return QDir::cleanPath(QDir(dataDirectory).filePath("log"));
}

QString logDirectory() { return logDirectoryFor(programDirectory(), dataDirectory()); }
QString tempDirectory() { return QDir(dataDirectory()).filePath("temp"); }
QString taskProgressPath() { return QDir(dataDirectory()).filePath("task-progress.json"); }

void ensureDirectories() {
  QDir().mkpath(dataDirectory());
  QDir().mkpath(passwordDirectory());
  QDir().mkpath(iconDirectory());
  QDir().mkpath(logDirectory());
  QDir().mkpath(tempDirectory());
}
}
