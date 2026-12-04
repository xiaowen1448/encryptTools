#include "core/AppPaths.h"
#include "core/PasswordFile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) {
  QTemporaryDir temporary;
  if (!temporary.isValid()) throw std::runtime_error("temporary directory unavailable");
  qputenv("XDG_DATA_HOME", temporary.path().toUtf8());
  QCoreApplication application(argc, argv);

  const QString expected = QDir(application.applicationDirPath()).filePath("pwd");
  if (AppPaths::passwordDirectory() != expected)
    throw std::runtime_error("password directory must be inside the program installation directory");

  AppPaths::ensureDirectories();
  const QString passwordPath = QDir(expected).filePath("test.pwd");
  PasswordFile::save("test-password", passwordPath);
  if (!QFile::exists(passwordPath) || PasswordFile::load(passwordPath) != "test-password")
    throw std::runtime_error("password file could not be created in the program installation directory");

  const QString expectedIcons = QDir(application.applicationDirPath()).filePath("ico");
  if (AppPaths::iconDirectory() != expectedIcons)
    throw std::runtime_error("icon directory must be inside the program installation directory");
  QFile icon(AppPaths::iconDirectory() + "/test.ico");
  if (!icon.open(QIODevice::WriteOnly) || icon.write("icon") != 4)
    throw std::runtime_error("icon directory is not writable");
  icon.close();

  const QString expectedProgress = QDir(temporary.path()).filePath("encryptTools/task-progress.json");
  if (AppPaths::taskProgressPath() != expectedProgress)
    throw std::runtime_error("task progress must be inside the user data directory");
  QFile progress(AppPaths::taskProgressPath());
  if (!progress.open(QIODevice::WriteOnly) || progress.write("{}") != 2)
    throw std::runtime_error("task progress directory is not writable");

  const QString expectedLogs = QDir(application.applicationDirPath()).filePath("log");
  if (AppPaths::logDirectory() != expectedLogs)
    throw std::runtime_error("log directory must be inside the program installation directory");

  std::cout << "application directories test passed\n";
  return 0;
}
