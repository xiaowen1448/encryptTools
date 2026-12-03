#pragma once

#include <QByteArray>
#include <QString>

namespace PasswordFile {
void save(const QString& password, const QString& filePath);
QString load(const QString& filePath, const QString& masterPassword = {});
QString loadFromData(const QByteArray& data, const QString& masterPassword = {});
bool requiresMasterPassword(const QString& filePath);
}
