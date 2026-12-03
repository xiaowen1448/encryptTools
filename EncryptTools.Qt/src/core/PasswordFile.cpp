#include "PasswordFile.h"
#include "CryptoUtils.h"

#include <QFile>
#include <QSaveFile>
#include <openssl/crypto.h>

#include <stdexcept>

namespace PasswordFile {
namespace {
constexpr QByteArrayView MagicV4{"WXPWD004", 8};
constexpr QByteArrayView MagicV3{"WXPWD003", 8};
constexpr int SaltSize = 16;
constexpr int NonceSize = 12;
constexpr int TagSize = 16;
constexpr int KeySize = 32;

void fail(const QString& message) { throw std::runtime_error(message.toUtf8().constData()); }

QByteArray readAll(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) fail("无法打开密码文件。");
  return file.readAll();
}

void writeAll(const QString& path, const QByteArray& data) {
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) fail("无法写入密码文件。");
  if (file.write(data) != data.size() || !file.commit()) fail("写入密码文件失败。");
}

bool startsWith(const QByteArray& data, QByteArrayView prefix) {
  return data.size() >= prefix.size() &&
         data.left(prefix.size()) == QByteArray(prefix.constData(), prefix.size());
}

quint32 readBe32(const QByteArray& data, int offset) {
  if (offset < 0 || offset + 4 > data.size()) fail("密码文件格式不正确。");
  return (static_cast<quint32>(static_cast<unsigned char>(data[offset]))) << 24 |
         (static_cast<quint32>(static_cast<unsigned char>(data[offset + 1]))) << 16 |
         (static_cast<quint32>(static_cast<unsigned char>(data[offset + 2]))) << 8 |
         static_cast<quint32>(static_cast<unsigned char>(data[offset + 3]));
}

QString loadV4(const QByteArray& data) {
  const int minimum = MagicV4.size() + KeySize + NonceSize + TagSize;
  if (data.size() <= minimum) fail("密码文件格式不正确。");
  const QByteArray key = data.mid(MagicV4.size(), KeySize);
  const QByteArray nonce = data.mid(MagicV4.size() + KeySize, NonceSize);
  const QByteArray tag = data.mid(MagicV4.size() + KeySize + NonceSize, TagSize);
  const QByteArray ciphertext = data.mid(minimum);
  QByteArray plaintext;
  if (!CryptoUtils::gcmDecrypt(key, nonce, ciphertext, tag, MagicV4, plaintext))
    fail("密码文件解密失败。");
  return QString::fromUtf8(plaintext);
}

QString loadV3(const QByteArray& data, const QString& masterPassword) {
  const int headerSize = MagicV3.size() + 8 + SaltSize;
  const int minimum = headerSize + NonceSize + TagSize;
  if (data.size() <= minimum) fail("密码文件格式不正确。");
  if (masterPassword.isEmpty()) fail("旧版主密码保护文件需要主密码。");
  const quint32 iterations = readBe32(data, MagicV3.size());
  const quint32 saltLength = readBe32(data, MagicV3.size() + 4);
  if (iterations < 100000 || iterations > 10000000 || saltLength != SaltSize)
    fail("密码文件参数无效。");
  const QByteArray salt = data.mid(MagicV3.size() + 8, SaltSize);
  const QByteArray nonce = data.mid(headerSize, NonceSize);
  const QByteArray tag = data.mid(headerSize + NonceSize, TagSize);
  const QByteArray ciphertext = data.mid(headerSize + NonceSize + TagSize);
  const QByteArray key = CryptoUtils::deriveKey(masterPassword.toUtf8(), salt, iterations, KeySize);
  QByteArray plaintext;
  if (!CryptoUtils::gcmDecrypt(key, nonce, ciphertext, tag, data.left(headerSize), plaintext))
    fail("密码文件解密失败。");
  return QString::fromUtf8(plaintext);
}

QString loadLegacy(const QByteArray& data) {
  if (data.size() < 2) fail("密码文件格式不正确。");
  if (static_cast<unsigned char>(data[0]) == 2) {
    const int prefix = 1 + KeySize + 16;
    if (data.size() <= prefix) fail("密码文件格式不正确。");
    const QByteArray key = data.mid(1, KeySize);
    const QByteArray iv = data.mid(1 + KeySize, 16);
    const QByteArray plaintext = CryptoUtils::cbcDecrypt(key, iv, data.mid(prefix));
    if (plaintext.isEmpty()) fail("旧版密码文件解密失败。");
    return QString::fromUtf8(plaintext);
  }
  const int prefix = static_cast<unsigned char>(data[0]) == 1 ? 1 : 0;
  const int minimum = prefix + KeySize + NonceSize + TagSize;
  if (data.size() < minimum) fail("密码文件格式不正确。");
  const QByteArray key = data.mid(prefix, KeySize);
  const QByteArray nonce = data.mid(prefix + KeySize, NonceSize);
  const QByteArray tag = data.mid(prefix + KeySize + NonceSize, TagSize);
  const QByteArray ciphertext = data.mid(minimum);
  QByteArray plaintext;
  if (!CryptoUtils::gcmDecrypt(key, nonce, ciphertext, tag, {}, plaintext))
    fail("旧版密码文件解密失败。");
  return QString::fromUtf8(plaintext);
}
}

void save(const QString& password, const QString& filePath) {
  if (password.isEmpty()) fail("密码不能为空。");
  const QByteArray key = CryptoUtils::randomBytes(KeySize);
  const QByteArray nonce = CryptoUtils::randomBytes(NonceSize);
  const QByteArray passwordBytes = password.toUtf8();
  QByteArray ciphertext;
  QByteArray tag;
  if (!CryptoUtils::gcmEncrypt(key, nonce, passwordBytes, MagicV4, ciphertext, tag))
    fail("密码文件加密失败。");
  QByteArray data;
  data.append(MagicV4.constData(), MagicV4.size());
  data.append(key);
  data.append(nonce);
  data.append(tag);
  data.append(ciphertext);
  writeAll(filePath, data);
  OPENSSL_cleanse(const_cast<char*>(key.constData()), key.size());
  OPENSSL_cleanse(const_cast<char*>(passwordBytes.constData()), passwordBytes.size());
}

QString load(const QString& filePath, const QString& masterPassword) {
  return loadFromData(readAll(filePath), masterPassword);
}

QString loadFromData(const QByteArray& data, const QString& masterPassword) {
  if (startsWith(data, MagicV4)) return loadV4(data);
  if (startsWith(data, MagicV3)) return loadV3(data, masterPassword);
  return loadLegacy(data);
}

bool requiresMasterPassword(const QString& filePath) {
  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) return false;
  return file.read(MagicV3.size()) == MagicV3;
}
}
