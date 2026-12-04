#pragma once

#include <QString>
#include <QStringList>
#include <QtGlobal>

class QMessageLogContext;

namespace Logger {
void write(const QString& message);
void writeInternal(const QString& message);
void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message);
QStringList logFiles(bool includeInternal = false);
QString readFile(const QString& path);
}
