#include "core/AppPaths.h"
#include "core/Logger.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>

#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) {
  QTemporaryDir temporary;
  if (!temporary.isValid()) throw std::runtime_error("temporary directory unavailable");
  qputenv("XDG_DATA_HOME", temporary.path().toUtf8());
  QCoreApplication application(argc, argv);

  const QString expected = QDir(application.applicationDirPath()).filePath("log");
  if (AppPaths::logDirectory() != expected)
    throw std::runtime_error("log directory must be inside the program installation directory");

  Logger::write("regression-log-entry");
  const QStringList files = Logger::logFiles();
  if (files.isEmpty()) throw std::runtime_error("log file was not created");
  const QString content = Logger::readFile(AppPaths::logDirectory() + "/" + files.first());
  if (!content.contains("regression-log-entry"))
    throw std::runtime_error("log file content cannot be read");

  std::cout << "log directory test passed\n";
  return 0;
}
