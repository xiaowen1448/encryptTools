#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace PasswordService {
QStringList listFiles();
QString generatePassword(int length = 32);
QString generateSystemPassword();
QString generateFileName();
bool validateComplexity(const QString& password);
QByteArray fingerprint(const QString& filePath);
void rememberPasswordFile(const QByteArray& hash, const QString& name);
QString knownPasswordName(const QByteArray& hash);
QHash<QByteArray, QString> fingerprintIndex();
QString combinePasswords(const QList<QString>& passwords);
bool validate(const QByteArray& data);
QString load(const QString& filePath);
void save(const QString& password, const QString& filePath);
}
