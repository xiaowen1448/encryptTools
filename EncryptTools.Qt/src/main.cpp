#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSharedMemory>
#include <QSysInfo>

#include <exception>

#include "core/AppPaths.h"
#include "core/Logger.h"
#include "ui/MainWindow.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setApplicationName("encryptTools");
  QApplication::setOrganizationName("xiaowen1448");
  QApplication::setApplicationVersion("4.5.3");
  const QString instanceId = QCryptographicHash::hash(
      QDir::cleanPath(QCoreApplication::applicationDirPath()).toUtf8(),
      QCryptographicHash::Sha256).toHex().left(16);
  const QString serverName = QString("encryptTools-%1").arg(instanceId);
  auto notifyExistingInstance = [&serverName] {
    QLocalSocket socket;
    socket.connectToServer(serverName);
    if (socket.waitForConnected(1000)) socket.waitForBytesWritten(100);
  };
  QLocalServer instanceServer;
  QSharedMemory instanceLock(QString("encryptTools-lock-%1").arg(instanceId));
  if (instanceLock.attach()) {
    instanceLock.detach();
    notifyExistingInstance();
    return 0;
  }
  if (!instanceLock.create(1)) {
    if (instanceLock.attach()) {
      instanceLock.detach();
      notifyExistingInstance();
      return 0;
    }
#ifndef Q_OS_WIN
    instanceLock.remove();
#endif
    if (!instanceLock.create(1)) return 1;
  }
  if (!instanceServer.listen(serverName)) {
    if (instanceLock.attach()) {
      instanceLock.detach();
      notifyExistingInstance();
      return 0;
    }
    QLocalServer::removeServer(serverName);
    if (!instanceServer.listen(serverName)) {
      qWarning("Could not start single-instance server: %s", qPrintable(instanceServer.errorString()));
      return 1;
    }
  }
  AppPaths::ensureDirectories();
  qInstallMessageHandler(Logger::qtMessageHandler);
  Logger::writeInternal(QString(
      "Application started: version=%1 qt=%2 os=%3 pid=%4 program=%5 log=%6")
      .arg(QCoreApplication::applicationVersion(), qVersion(), QSysInfo::prettyProductName(),
           QString::number(QCoreApplication::applicationPid()),
           AppPaths::programDirectory(), AppPaths::logDirectory()));

  try {
    MainWindow window;
    window.show();
    QObject::connect(&instanceServer, &QLocalServer::newConnection, &app, [&window, &instanceServer]() {
      while (instanceServer.hasPendingConnections()) {
        QLocalSocket* socket = instanceServer.nextPendingConnection();
        socket->deleteLater();
      }
      if (window.isMinimized()) window.showNormal();
      window.show();
      window.raise();
      window.activateWindow();
    });
    const int exitCode = app.exec();
    Logger::writeInternal(QString("Application exited with code %1").arg(exitCode));
    return exitCode;
  } catch (const std::exception& error) {
    Logger::writeInternal(QString("Unhandled C++ exception: %1").arg(error.what()));
    qCritical("Unhandled C++ exception: %s", error.what());
  } catch (...) {
    Logger::writeInternal("Unhandled unknown C++ exception");
    qCritical("Unhandled unknown C++ exception");
  }
  return 1;
}
