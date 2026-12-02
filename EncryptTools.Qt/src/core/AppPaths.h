#pragma once

#include <QString>

namespace AppPaths {
QString programDirectory();
QString dataDirectory();
QString passwordDirectory();
QString iconDirectory();
QString logDirectory();
QString taskProgressPath();
void ensureDirectories();
}
