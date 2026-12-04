#include <QApplication>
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
