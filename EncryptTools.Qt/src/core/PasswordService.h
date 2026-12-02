#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace PasswordService {
QStringList listFiles();
QString generatePassword(int length = 32);
QString generateSystemPassword();
QString generateFileName();
bool validateComplexity(const QString& password);
QByteArray fingerprint(const QString& filePath);
QString load(const QString& filePath);
void save(const QString& password, const QString& filePath);
}
