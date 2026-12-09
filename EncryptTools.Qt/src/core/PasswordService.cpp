#include "PasswordService.h"
#include "AppPaths.h"
#include "CryptoUtils.h"
#include "PasswordFile.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QSysInfo>
#include <QSettings>

namespace PasswordService {
QStringList listFiles() {
  AppPaths::ensureDirectories();
  QStringList directories{AppPaths::passwordDirectory()};
  const QString legacy = QDir(AppPaths::programDirectory()).filePath("pwd");
  if (legacy != directories.first() && QDir(legacy).exists()) directories.append(legacy);
  QStringList files;
  for (const QString& directory : directories) {
    QDirIterator it(directory, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) files.append(it.next());
  }
  files.removeDuplicates();
  files.sort(Qt::CaseInsensitive);
  return files;
}

QString generatePassword(int length) {
  if (length < 12) length = 32;
  const QString lower = "abcdefghijklmnopqrstuvwxyz";
  const QString upper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  const QString digits = "0123456789";
  const QString symbols = "!@#$%^&*()-_=+[]{};:,.<>?";
  const QString all = lower + upper + digits + symbols;
  const QByteArray random = CryptoUtils::randomBytes(length);
  if (random.size() != length) return {};
  QString result;
  result.append(lower.at(static_cast<unsigned char>(random[0]) % lower.size()));
  result.append(upper.at(static_cast<unsigned char>(random[1]) % upper.size()));
  result.append(digits.at(static_cast<unsigned char>(random[2]) % digits.size()));
  result.append(symbols.at(static_cast<unsigned char>(random[3]) % symbols.size()));
  for (int i = 4; i < length; ++i)
    result.append(all.at(static_cast<unsigned char>(random[i]) % all.size()));
  return result;
}

QString generateSystemPassword() {
  const QByteArray random = CryptoUtils::randomBytes(32);
  const QString raw = QSysInfo::machineHostName() + "|" + qEnvironmentVariable("USER") + "|" + random.toBase64();
  const QByteArray hash = QCryptographicHash::hash(raw.toUtf8(), QCryptographicHash::Sha256);
  QString result = hash.toBase64();
  result.replace('=', "");
  result.replace('+', '-');
  result.replace('/', '_');
  return "Aa1!" + result;
}

QString generateFileName() {
  return CryptoUtils::randomBytes(12).toHex() + ".pwd";
}

bool validateComplexity(const QString& password) {
  if (password.size() < 12) return false;
  bool lower = false, upper = false, digit = false, symbol = false;
  for (QChar character : password) {
    if (character.isLower()) lower = true;
    if (character.isUpper()) upper = true;
    if (character.isDigit()) digit = true;
    if (!character.isLetter() && !character.isDigit()) symbol = true;
  }
  return lower && upper && digit && symbol;
}

QByteArray fingerprint(const QString& filePath) {
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256);
}

void rememberPasswordFile(const QByteArray& hash, const QString& name) {
  if (hash.isEmpty() || name.isEmpty()) return;
  QSettings settings;
  settings.setValue("PasswordFileNames/" + QString::fromLatin1(hash.toHex()), name);
}

QString knownPasswordName(const QByteArray& hash) {
  if (hash.isEmpty()) return {};
  QSettings settings;
  return settings.value("PasswordFileNames/" + QString::fromLatin1(hash.toHex())).toString();
}

QHash<QByteArray, QString> fingerprintIndex() {
  QHash<QByteArray, QString> index;
  for (const QString& path : listFiles()) {
    const QByteArray hash = fingerprint(path);
    if (!hash.isEmpty()) {
      index.insert(hash, path);
      rememberPasswordFile(hash, QFileInfo(path).fileName());
    }
  }
  return index;
}

QString combinePasswords(const QList<QString>& passwords) {
  if (passwords.isEmpty()) return {};
  if (passwords.size() == 1) return passwords.constFirst();
  QCryptographicHash hash(QCryptographicHash::Sha256);
  for (const QString& password : passwords) {
    const QByteArray bytes = password.toUtf8();
    const quint32 length = static_cast<quint32>(bytes.size());
    for (int shift = 24; shift >= 0; shift -= 8)
      hash.addData(QByteArray(1, static_cast<char>((length >> shift) & 0xFF)));
    hash.addData(bytes);
  }
  return QString::fromLatin1(hash.result().toHex());
}

bool validate(const QByteArray& data) {
  try {
    return !PasswordFile::loadFromData(data).isEmpty();
  } catch (...) {
    return false;
  }
}

QString load(const QString& filePath) { return PasswordFile::load(filePath); }
void save(const QString& password, const QString& filePath) { PasswordFile::save(password, filePath); }
}
