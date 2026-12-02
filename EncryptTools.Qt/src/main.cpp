#include <QApplication>

#include "core/AppPaths.h"
#include "core/Logger.h"
#include "ui/MainWindow.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setApplicationName("encryptTools");
  QApplication::setOrganizationName("xiaowen1448");
  QApplication::setApplicationVersion("4.5.2");
  AppPaths::ensureDirectories();
  qInstallMessageHandler(Logger::qtMessageHandler);
  Logger::writeInternal("Application started");

  MainWindow window;
  window.show();
  return app.exec();
}
