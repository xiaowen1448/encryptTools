#include "Logger.h"
#include "AppPaths.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QDebug>

namespace Logger {
namespace {
QMutex mutex;
}

void write(const QString& message) {
  if (message.isEmpty()) return;
  QMutexLocker locker(&mutex);
  AppPaths::ensureDirectories();
  QFile file(AppPaths::logDirectory() + "/encryptTools-" + QDate::currentDate().toString("yyyyMMdd") + ".log");
  if (!file.open(QIODevice::Append | QIODevice::Text)) return;
  const QByteArray line = "[" + QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz").toUtf8() + "] " + message.toUtf8() + "\n";
  file.write(line);
  file.flush();
}

void writeInternal(const QString& message) {
  if (message.isEmpty()) return;
  QMutexLocker locker(&mutex);
  AppPaths::ensureDirectories();
  QFile file(AppPaths::logDirectory() + "/internal-" + QDate::currentDate().toString("yyyyMMdd") + ".log");
  if (!file.open(QIODevice::Append | QIODevice::Text)) return;
  const QString line = "[" + QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz") + "] " + message + "\n";
  file.write(line.toUtf8());
  file.flush();
}

void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
  QString prefix;
  switch (type) {
    case QtDebugMsg: prefix = "DEBUG"; break;
    case QtInfoMsg: prefix = "INFO"; break;
    case QtWarningMsg: prefix = "WARNING"; break;
    case QtCriticalMsg: prefix = "CRITICAL"; break;
    case QtFatalMsg: prefix = "FATAL"; break;
  }
  QString location;
  if (context.file) {
    location = QString(" (%1:%2)").arg(context.file).arg(context.line);
    if (context.function) location += QString(" [%1]").arg(context.function);
  }
  writeInternal(QString("[%1] %2%3").arg(prefix, message, location));
}

QStringList logFiles(bool includeInternal) {
  QDir directory(AppPaths::logDirectory());
  QStringList filters{"encryptTools-*.log"};
  if (includeInternal) filters.append("internal-*.log");
  return directory.entryList(filters, QDir::Files, QDir::Name | QDir::Reversed);
}

QString readFile(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
  return QString::fromUtf8(file.readAll());
}
}
