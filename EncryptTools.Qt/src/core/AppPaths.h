#pragma once

#include <QString>

namespace AppPaths {
QString programDirectory();
QString dataDirectory();
QString passwordDirectory();
QString passwordDirectoryFor(const QString& programDirectory, const QString& dataDirectory);
QString iconDirectory();
QString logDirectory();
QString tempDirectory();
QString taskProgressPath();
void ensureDirectories();
}
