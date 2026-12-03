#include "CryptoService.h"
#include "CryptoUtils.h"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/params.h>

#include <QFile>
#include <QFileInfo>
#include <QString>

#include <memory>
#include <algorithm>
#include <stdexcept>

namespace EncryptTools {
namespace {
constexpr QByteArrayView HeaderMagic{"WXENC001", 8};
constexpr quint8 HeaderVersion = 7;
constexpr quint8 EncryptTypeCbc = 1;
constexpr quint8 EncryptTypeGcm = 2;

struct HeaderInfo {
  quint8 version = 0;
  Algorithm algorithm = Algorithm::AesCbc;
  quint32 iterations = 0;
  QByteArray salt;
  quint32 keySizeBits = 256;
  QString originalFileName;
  QList<QByteArray> passwordFileHashes;
  QList<QString> passwordFileNames;
  QList<QList<QByteArray>> previousPasswordFileLayers;
  QList<QList<QString>> previousPasswordFileLayersNames;
  qint64 encryptedAtMs = 0;
  QByteArray raw;

  QList<QList<QByteArray>> passwordFileLayers() const {
    QList<QList<QByteArray>> layers;
    if (!passwordFileHashes.isEmpty()) layers.append(passwordFileHashes);
    layers.append(previousPasswordFileLayers);
    return layers;
  }

  QList<QByteArray> allPasswordFileHashes() const {
    QList<QByteArray> hashes;
    for (const QList<QByteArray>& layer : passwordFileLayers())
      hashes.append(layer);
    return hashes;
  }

  QList<QString> allPasswordFileNames() const {
    QList<QString> names;
    const QList<QList<QByteArray>> hashLayers = passwordFileLayers();
    for (int layerIndex = 0; layerIndex < hashLayers.size(); ++layerIndex) {
      const QList<QByteArray>& hashes = hashLayers.at(layerIndex);
      const QList<QString> layerNames = layerIndex == 0
          ? passwordFileNames
          : previousPasswordFileLayersNames.value(layerIndex - 1);
      for (int index = 0; index < hashes.size(); ++index)
        names.append(layerNames.value(index));
    }
    return names;
  }
};

using CipherCtx = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
using MacCtx = std::unique_ptr<EVP_MAC_CTX, decltype(&EVP_MAC_CTX_free)>;

void fail(const QString& message) { throw std::runtime_error(message.toUtf8().constData()); }

class HmacSha256 {
public:
  explicit HmacSha256(QByteArrayView key) {
    EVP_MAC* mac = EVP_MAC_fetch(nullptr, "HMAC", nullptr);
    if (!mac) fail("HMAC 初始化失败。");
    ctx_.reset(EVP_MAC_CTX_new(mac));
    EVP_MAC_free(mac);
    if (!ctx_) fail("HMAC 初始化失败。");
    char digest[] = "SHA256";
    OSSL_PARAM params[] = {
      OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST, digest, 0),
      OSSL_PARAM_construct_end()
    };
    if (EVP_MAC_init(ctx_.get(), reinterpret_cast<const unsigned char*>(key.constData()),
                     key.size(), params) != 1)
      fail("HMAC 初始化失败。");
  }

  void update(QByteArrayView data) {
    if (!data.isEmpty() && EVP_MAC_update(ctx_.get(),
        reinterpret_cast<const unsigned char*>(data.constData()), data.size()) != 1)
      fail("HMAC 计算失败。");
  }

  QByteArray final() {
    QByteArray result(32, '\0');
    size_t length = 0;
    if (EVP_MAC_final(ctx_.get(), reinterpret_cast<unsigned char*>(result.data()),
                      &length, result.size()) != 1)
      fail("HMAC 计算失败。");
    result.resize(static_cast<int>(length));
    return result;
  }

private:
  MacCtx ctx_{nullptr, EVP_MAC_CTX_free};
};

QByteArray readExact(QFile& file, qint64 size) {
  QByteArray data(size, '\0');
  if (size < 0 || file.read(data.data(), size) != size)
    fail("文件数据不完整。");
  return data;
}

void writeExact(QFile& file, const QByteArray& data) {
  if (file.write(data) != data.size())
    fail("写入文件失败。");
}

void appendInt32(QByteArray& data, quint32 value) {
  for (int i = 0; i < 4; ++i)
    data.append(static_cast<char>((value >> (i * 8)) & 0xFF));
}

void appendInt64(QByteArray& data, quint64 value) {
  for (int i = 0; i < 8; ++i)
    data.append(static_cast<char>((value >> (i * 8)) & 0xFF));
}

quint32 readInt32(const QByteArray& data, int offset) {
  if (offset < 0 || offset + 4 > data.size()) fail("文件头不完整。");
  quint32 value = 0;
  for (int i = 0; i < 4; ++i)
    value |= static_cast<quint32>(static_cast<unsigned char>(data[offset + i])) << (i * 8);
  return value;
}

quint64 readInt64(const QByteArray& data, int offset) {
  if (offset < 0 || offset + 8 > data.size()) fail("文件头不完整。");
  quint64 value = 0;
  for (int i = 0; i < 8; ++i)
    value |= static_cast<quint64>(static_cast<unsigned char>(data[offset + i])) << (i * 8);
  return value;
}

void appendHashList(QByteArray& data, const QList<QByteArray>& hashes,
                    const QList<QString>& names) {
  appendInt32(data, static_cast<quint32>(hashes.size()));
  for (int index = 0; index < hashes.size(); ++index) {
    const QByteArray& hash = hashes.at(index);
    appendInt32(data, static_cast<quint32>(hash.size()));
    data.append(hash);
    const QByteArray name = names.value(index).toUtf8();
    appendInt32(data, static_cast<quint32>(name.size()));
    data.append(name);
  }
}

QByteArray buildHeader(Algorithm algorithm, quint32 iterations, const QByteArray& salt,
                       quint32 keySizeBits, const QString& originalFileName,
                       const QList<QByteArray>& passwordFileHashes,
                       const QList<QString>& passwordFileNames,
                       const QList<QList<QByteArray>>& previousPasswordFileLayers,
                       const QList<QList<QString>>& previousPasswordFileLayersNames) {
  QByteArray header;
  header.append(HeaderMagic.constData(), HeaderMagic.size());
  header.append(static_cast<char>(HeaderVersion));
  header.append(static_cast<char>(algorithm == Algorithm::AesGcm ? EncryptTypeGcm : EncryptTypeCbc));
  header.append(6, '\0');
  appendInt32(header, iterations);
  appendInt32(header, static_cast<quint32>(salt.size()));
  header.append(salt);
  appendInt32(header, keySizeBits);
  const QByteArray name = QFileInfo(originalFileName).fileName().toUtf8();
  appendInt32(header, static_cast<quint32>(name.size()));
  header.append(name);
  appendHashList(header, passwordFileHashes, passwordFileNames);
  appendInt32(header, static_cast<quint32>(previousPasswordFileLayers.size()));
  for (int index = 0; index < previousPasswordFileLayers.size(); ++index)
    appendHashList(header, previousPasswordFileLayers.at(index),
                   previousPasswordFileLayersNames.value(index));
  appendInt64(header, static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
  return header;
}

HeaderInfo readHeader(QFile& file) {
  QByteArray raw;
  auto readBytes = [&](qint64 count) {
    QByteArray part = readExact(file, count);
    raw.append(part);
    return part;
  };
  if (readBytes(HeaderMagic.size()) != HeaderMagic) fail("不是有效加密文件。");
  const quint8 version = static_cast<unsigned char>(readBytes(1)[0]);
  const quint8 type = static_cast<unsigned char>(readBytes(1)[0]);
  if (type != EncryptTypeCbc && type != EncryptTypeGcm) fail("未知加密类型。");
  readBytes(6);
  const quint32 iterations = readInt32(readBytes(4), 0);
  const quint32 saltLength = readInt32(readBytes(4), 0);
  if (iterations < 1 || iterations > 10000000 || saltLength < 8 || saltLength > 256)
    fail("文件头参数无效。");
  const QByteArray salt = readBytes(saltLength);
  quint32 keySizeBits = readInt32(readBytes(4), 0);
  if (keySizeBits == 0) keySizeBits = 256;
  if (keySizeBits != 128 && keySizeBits != 192 && keySizeBits != 256)
    fail("文件头密钥长度无效。");
  const quint32 nameLength = readInt32(readBytes(4), 0);
  if (nameLength > 4096) fail("文件头文件名无效。");
  const QByteArray originalName = nameLength > 0 ? readBytes(nameLength) : QByteArray();
  auto readHashList = [&](bool includeNames, QList<QByteArray>& hashes,
                          QList<QString>& names) {
    const quint32 hashCount = readInt32(readBytes(4), 0);
    if (hashCount > 64) fail("文件头密码文件指纹数量无效。");
    for (quint32 index = 0; index < hashCount; ++index) {
      const quint32 hashLength = readInt32(readBytes(4), 0);
      if (hashLength > 128) fail("文件头密码文件指纹无效。");
      if (hashLength > 0) hashes.append(readBytes(hashLength));
      if (includeNames) {
        const quint32 storedNameLength = readInt32(readBytes(4), 0);
        if (storedNameLength > 4096) fail("文件头密码文件名称无效。");
        names.append(storedNameLength > 0
            ? QString::fromUtf8(readBytes(storedNameLength)) : QString());
      }
    }
  };
  HeaderInfo info;
  info.version = version;
  info.algorithm = type == EncryptTypeGcm ? Algorithm::AesGcm : Algorithm::AesCbc;
  info.iterations = iterations;
  info.salt = salt;
  info.keySizeBits = keySizeBits;
  info.originalFileName = QString::fromUtf8(originalName);
  if (version >= 5) {
    const bool includeNames = version >= 6;
    readHashList(includeNames, info.passwordFileHashes, info.passwordFileNames);
    const quint32 previousLayerCount = readInt32(readBytes(4), 0);
    if (previousLayerCount > 64) fail("文件头加密层数无效。");
    for (quint32 index = 0; index < previousLayerCount; ++index) {
      QList<QByteArray> hashes;
      QList<QString> names;
      readHashList(includeNames, hashes, names);
      info.previousPasswordFileLayers.append(hashes);
      info.previousPasswordFileLayersNames.append(names);
    }
  } else {
    const quint32 hashLength = readInt32(readBytes(4), 0);
    if (hashLength > 128) fail("文件头密码文件指纹无效。");
    if (hashLength > 0) info.passwordFileHashes.append(readBytes(hashLength));
    if (version >= 4) {
      const quint32 previousHashCount = readInt32(readBytes(4), 0);
      if (previousHashCount > 64) fail("文件头密码文件指纹数量无效。");
      for (quint32 index = 0; index < previousHashCount; ++index) {
        const quint32 previousHashLength = readInt32(readBytes(4), 0);
        if (previousHashLength > 128) fail("文件头密码文件指纹无效。");
        if (previousHashLength > 0)
          info.previousPasswordFileLayers.append({readBytes(previousHashLength)});
      }
    }
  }
  if (version >= 7)
    info.encryptedAtMs = static_cast<qint64>(readInt64(readBytes(8), 0));
  info.raw = raw;
  return info;
}

const EVP_CIPHER* cbcCipher(int keyLength) {
  switch (keyLength) {
    case 16: return EVP_aes_128_cbc();
    case 24: return EVP_aes_192_cbc();
    case 32: return EVP_aes_256_cbc();
    default: return nullptr;
  }
}

void encryptGcmV3(QFile& input, QFile& output, const QByteArray& header,
                  const QByteArray& key, std::function<void(qint64)> progress,
                  std::function<void(const QString&)> log,
                  std::function<bool()> cancel) {
  const QByteArray headerNonce = CryptoUtils::randomBytes(12);
  QByteArray headerCipher;
  QByteArray headerTag;
  QByteArray sizeBuffer;
  appendInt32(sizeBuffer, CryptoService::BufferSize);
  appendInt64(sizeBuffer, input.size());
  const QByteArray headerAad = header + sizeBuffer;
  if (!CryptoUtils::gcmEncrypt(key, headerNonce, {}, headerAad, headerCipher, headerTag))
    fail("GCM 文件头认证失败。");
  writeExact(output, headerNonce + headerTag + sizeBuffer);
  if (log) log("GCM 文件头认证完成。");

  QByteArray nonce(12, '\0');
  QByteArray blockAad = headerAad;
  blockAad.append(4, '\0');
  quint32 blockIndex = 0;
  while (!input.atEnd()) {
    if (cancel && cancel()) fail("任务已取消。");
    const QByteArray plaintext = input.read(CryptoService::BufferSize);
    if (plaintext.isEmpty()) break;
    nonce = CryptoUtils::randomBytes(12);
    for (int i = 0; i < 4; ++i)
      blockAad[headerAad.size() + i] = static_cast<char>((blockIndex >> (24 - i * 8)) & 0xFF);
    QByteArray ciphertext;
    QByteArray tag;
    if (!CryptoUtils::gcmEncrypt(key, nonce, plaintext, blockAad, ciphertext, tag))
      fail("GCM 分块加密失败。");
    writeExact(output, nonce + ciphertext + tag);
    if (progress) progress(plaintext.size());
    ++blockIndex;
  }
}

void decryptGcmV3(QFile& input, QFile& output, const HeaderInfo& header,
                  const QByteArray& key, std::function<void(qint64)> progress,
                  std::function<void(const QString&)> log,
                  std::function<bool()> cancel) {
  const QByteArray headerNonce = readExact(input, 12);
  const QByteArray headerTag = readExact(input, 16);
  const QByteArray sizeBuffer = readExact(input, 12);
  const QByteArray headerAad = header.raw + sizeBuffer;
  QByteArray ignored;
  if (!CryptoUtils::gcmDecrypt(key, headerNonce, {}, headerTag, headerAad, ignored))
    fail("GCM 文件头认证失败，密码错误或文件已被篡改。");
  const quint32 chunkSize = readInt32(sizeBuffer, 0);
  const quint64 plaintextLength = readInt64(sizeBuffer, 4);
  if (chunkSize < 1 || chunkSize > 64 * 1024 * 1024) fail("GCM 分块参数无效。");
  if (progress) progress(headerNonce.size() + headerTag.size() + sizeBuffer.size());
  QByteArray blockAad = headerAad;
  blockAad.append(4, '\0');
  quint64 remaining = plaintextLength;
  quint32 blockIndex = 0;
  while (remaining > 0) {
    if (cancel && cancel()) fail("任务已取消。");
    const int length = static_cast<int>(qMin<quint64>(chunkSize, remaining));
    const QByteArray nonce = readExact(input, 12);
    const QByteArray ciphertext = readExact(input, length);
    const QByteArray tag = readExact(input, 16);
    for (int i = 0; i < 4; ++i)
      blockAad[headerAad.size() + i] = static_cast<char>((blockIndex >> (24 - i * 8)) & 0xFF);
    QByteArray plaintext;
    if (!CryptoUtils::gcmDecrypt(key, nonce, ciphertext, tag, blockAad, plaintext))
      fail("GCM 分块认证失败，密码错误或文件已被篡改。");
    writeExact(output, plaintext);
    remaining -= length;
    if (progress) progress(nonce.size() + length + tag.size());
    ++blockIndex;
  }
  if (!input.atEnd()) fail("GCM 文件存在多余数据。");
  if (log) log("GCM 解密完成。");
}

void encryptCbcV3(QFile& input, QFile& output, const QByteArray& header,
                  const QByteArray& key, const QByteArray& macKey,
                  std::function<void(qint64)> progress,
                  std::function<void(const QString&)> log,
                  std::function<bool()> cancel) {
  const QByteArray iv = CryptoUtils::randomBytes(16);
  writeExact(output, iv);
  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher) fail("不支持的 AES 密钥长度。");
  CipherCtx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  if (!ctx || EVP_EncryptInit_ex(ctx.get(), cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(iv.constData())) != 1)
    fail("CBC 初始化失败。");

  HmacSha256 hmac(macKey);
  hmac.update(header);
  hmac.update(iv);

  QByteArray buffer(CryptoService::BufferSize + 32, '\0');
  int length = 0;
  while (!input.atEnd()) {
    if (cancel && cancel()) fail("任务已取消。");
    const QByteArray plaintext = input.read(CryptoService::BufferSize);
    if (plaintext.isEmpty()) break;
    if (EVP_EncryptUpdate(ctx.get(), reinterpret_cast<unsigned char*>(buffer.data()), &length,
        reinterpret_cast<const unsigned char*>(plaintext.constData()), plaintext.size()) != 1)
      fail("CBC 加密失败。");
    const QByteArray ciphertext = buffer.left(length);
    writeExact(output, ciphertext);
    hmac.update(ciphertext);
    if (progress) progress(plaintext.size());
  }
  int finalLength = 0;
  if (EVP_EncryptFinal_ex(ctx.get(), reinterpret_cast<unsigned char*>(buffer.data()) + length, &finalLength) != 1)
    fail("CBC 加密失败。");
  const QByteArray finalBlock = buffer.mid(length, finalLength);
  writeExact(output, finalBlock);
  hmac.update(finalBlock);
  writeExact(output, hmac.final());
  if (log) log("CBC 加密完成，HMAC-SHA256 已写入。");
}

void decryptCbcV3(QFile& input, QFile& output, const HeaderInfo& header,
                  const QByteArray& key, const QByteArray& macKey,
                  std::function<void(qint64)> progress,
                  std::function<void(const QString&)> log,
                  std::function<bool()> cancel) {
  const QByteArray iv = readExact(input, 16);
  const qint64 cipherLength = input.size() - input.pos() - 32;
  if (cipherLength <= 0 || cipherLength % 16 != 0) fail("CBC 密文长度无效。");
  input.seek(input.size() - 32);
  const QByteArray expectedMac = readExact(input, 32);

  HmacSha256 hmac(macKey);
  hmac.update(header.raw);
  hmac.update(iv);
  input.seek(header.raw.size() + iv.size());
  qint64 remaining = cipherLength;
  while (remaining > 0) {
    if (cancel && cancel()) fail("任务已取消。");
    const QByteArray ciphertext = input.read(qMin<qint64>(CryptoService::BufferSize, remaining));
    if (ciphertext.isEmpty()) fail("CBC 密文不完整。");
    hmac.update(ciphertext);
    remaining -= ciphertext.size();
  }
  if (!CryptoUtils::constantTimeEquals(expectedMac, hmac.final()))
    fail("文件完整性校验失败，密码错误或文件已被篡改。");
  if (progress) progress(iv.size() + expectedMac.size());

  input.seek(header.raw.size() + iv.size());
  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher) fail("不支持的 AES 密钥长度。");
  CipherCtx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  if (!ctx || EVP_DecryptInit_ex(ctx.get(), cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(iv.constData())) != 1)
    fail("CBC 初始化失败。");
  QByteArray buffer(CryptoService::BufferSize + 32, '\0');
  remaining = cipherLength;
  while (remaining > 0) {
    if (cancel && cancel()) fail("任务已取消。");
    const QByteArray ciphertext = input.read(qMin<qint64>(CryptoService::BufferSize, remaining));
    if (ciphertext.isEmpty()) fail("CBC 密文不完整。");
    int length = 0;
    if (EVP_DecryptUpdate(ctx.get(), reinterpret_cast<unsigned char*>(buffer.data()), &length,
        reinterpret_cast<const unsigned char*>(ciphertext.constData()), ciphertext.size()) != 1)
      fail("CBC 解密失败。");
    writeExact(output, buffer.left(length));
    if (progress) progress(ciphertext.size());
    remaining -= ciphertext.size();
  }
  int finalLength = 0;
  if (EVP_DecryptFinal_ex(ctx.get(), reinterpret_cast<unsigned char*>(buffer.data()), &finalLength) != 1)
    fail("CBC 解密失败，密码错误或文件已被篡改。");
  writeExact(output, buffer.left(finalLength));
  if (log) log("CBC 解密完成。");
}

void decryptGcmV2(QFile& input, QFile& output, const QByteArray& key,
                  std::function<void(qint64)> progress,
                  std::function<bool()> cancel) {
  const QByteArray nonce = readExact(input, 12);
  if (progress) progress(nonce.size());
  QByteArray buffer(CryptoService::BufferSize + 16, '\0');
  while (!input.atEnd()) {
    if (cancel && cancel()) fail("任务已取消。");
    const QByteArray block = input.read(CryptoService::BufferSize + 16);
    if (block.size() < 16) fail("GCM 数据不完整。");
    const QByteArray ciphertext = block.left(block.size() - 16);
    const QByteArray tag = block.right(16);
    QByteArray plaintext;
    if (!CryptoUtils::gcmDecrypt(key, nonce, ciphertext, tag, {}, plaintext))
      fail("旧版 GCM 解密失败。");
    writeExact(output, plaintext);
    if (progress) progress(block.size());
  }
}

void decryptCbcV2(QFile& input, QFile& output, const QByteArray& key,
                  std::function<void(qint64)> progress,
                  std::function<bool()> cancel) {
  const QByteArray iv = readExact(input, 16);
  if (progress) progress(iv.size());
  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher) fail("不支持的 AES 密钥长度。");
  CipherCtx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  if (!ctx || EVP_DecryptInit_ex(ctx.get(), cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(iv.constData())) != 1)
    fail("CBC 初始化失败。");
  QByteArray buffer(CryptoService::BufferSize + 32, '\0');
  while (!input.atEnd()) {
    if (cancel && cancel()) fail("任务已取消。");
    const QByteArray ciphertext = input.read(CryptoService::BufferSize);
    if (ciphertext.isEmpty()) break;
    int length = 0;
    if (EVP_DecryptUpdate(ctx.get(), reinterpret_cast<unsigned char*>(buffer.data()), &length,
        reinterpret_cast<const unsigned char*>(ciphertext.constData()), ciphertext.size()) != 1)
      fail("旧版 CBC 解密失败。");
    writeExact(output, buffer.left(length));
    if (progress) progress(ciphertext.size());
  }
  int finalLength = 0;
  if (EVP_DecryptFinal_ex(ctx.get(), reinterpret_cast<unsigned char*>(buffer.data()), &finalLength) != 1)
    fail("旧版 CBC 解密失败。");
  writeExact(output, buffer.left(finalLength));
}

}

bool CryptoService::isWxEncryptedFile(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) && file.read(8) == HeaderMagic;
}

bool CryptoService::matchesPasswordFile(const QString& path,
                                        const QByteArray& passwordFileHash) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return false;
  try {
    const HeaderInfo header = readHeader(file);
    return header.passwordFileHashes.isEmpty() || passwordFileHash.isEmpty() ||
        header.passwordFileHashes.contains(passwordFileHash);
  } catch (...) {
    return false;
  }
}

QList<QList<QByteArray>> CryptoService::passwordFileLayers(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  try {
    const HeaderInfo header = readHeader(file);
    return header.passwordFileLayers();
  } catch (...) {
    return {};
  }
}

QList<QByteArray> CryptoService::passwordFileHashes(const QString& path) {
  const QList<QList<QByteArray>> layers = passwordFileLayers(path);
  QList<QByteArray> hashes;
  for (const QList<QByteArray>& layer : layers) hashes.append(layer);
  return hashes;
}

QList<QString> CryptoService::passwordFileNames(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  try {
    const HeaderInfo header = readHeader(file);
    return header.allPasswordFileNames();
  } catch (...) {
    return {};
  }
}

QByteArray CryptoService::passwordFileHash(const QString& path) {
  const QList<QByteArray> hashes = passwordFileHashes(path);
  return hashes.isEmpty() ? QByteArray() : hashes.constFirst();
}

QString CryptoService::originalFileName(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  try {
    const HeaderInfo header = readHeader(file);
    return QFileInfo(header.originalFileName).fileName();
  } catch (...) {
    return {};
  }
}

Algorithm CryptoService::algorithm(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return Algorithm::AesCbc;
  try {
    return readHeader(file).algorithm;
  } catch (...) {
    return Algorithm::AesCbc;
  }
}

int CryptoService::iterations(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return 0;
  try {
    return static_cast<int>(readHeader(file).iterations);
  } catch (...) {
    return 0;
  }
}

int CryptoService::keySizeBits(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return 0;
  try {
    return static_cast<int>(readHeader(file).keySizeBits);
  } catch (...) {
    return 0;
  }
}

QDateTime CryptoService::encryptionTime(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  try {
    const qint64 timestamp = readHeader(file).encryptedAtMs;
    return timestamp > 0 ? QDateTime::fromMSecsSinceEpoch(timestamp) : QDateTime();
  } catch (...) {
    return {};
  }
}

void CryptoService::encryptFile(const QString& inputPath, const QString& outputPath,
                                Algorithm algorithm, const QString& password,
                                int iterations, int aesKeySizeBits,
                                const QList<QByteArray>& passwordFileHashes,
                                std::function<void(qint64)> progress,
                                std::function<void(const QString&)> log,
                                 std::function<bool()> cancel,
                                 const QList<QString>& passwordFileNames) {
  if (algorithm != Algorithm::AesCbc && algorithm != Algorithm::AesGcm)
    fail("仅支持 AES-CBC 与 AES-GCM。");
  if (password.isEmpty()) fail("密码不能为空。");
  if (iterations < 100000) fail("PBKDF2 迭代次数不能低于 100000。");
  if (aesKeySizeBits != 128 && aesKeySizeBits != 192 && aesKeySizeBits != 256)
    fail("AES 密钥长度仅支持 128/192/256 位。");
  QFile input(inputPath);
  QFile output(outputPath);
  if (!input.open(QIODevice::ReadOnly)) fail("无法打开输入文件。");
  if (!output.open(QIODevice::ReadWrite | QIODevice::Truncate)) fail("无法创建输出文件。");
  QList<QList<QByteArray>> previousPasswordFileLayers;
  QList<QList<QString>> previousPasswordFileLayersNames;
  input.seek(0);
  if (input.read(HeaderMagic.size()) == HeaderMagic) {
    input.seek(0);
    const HeaderInfo previousHeader = readHeader(input);
    previousPasswordFileLayers = previousHeader.passwordFileLayers();
    const QList<QString> previousNames = previousHeader.allPasswordFileNames();
    int nameIndex = 0;
    for (const QList<QByteArray>& layer : previousPasswordFileLayers) {
      QList<QString> names;
      for (int index = 0; index < layer.size(); ++index)
        names.append(previousNames.value(nameIndex++));
      previousPasswordFileLayersNames.append(names);
    }
  }
  input.seek(0);
  const QByteArray salt = CryptoUtils::randomBytes(16);
  const QByteArray header = buildHeader(algorithm, iterations, salt, aesKeySizeBits,
                                        inputPath, passwordFileHashes, passwordFileNames,
                                        previousPasswordFileLayers,
                                        previousPasswordFileLayersNames);
  writeExact(output, header);
  const QByteArray passwordBytes = password.toUtf8();
  if (algorithm == Algorithm::AesGcm) {
    const QByteArray key = CryptoUtils::deriveKey(passwordBytes, salt, iterations, aesKeySizeBits / 8);
    encryptGcmV3(input, output, header, key, progress, log, cancel);
    OPENSSL_cleanse(const_cast<char*>(key.constData()), key.size());
  } else {
    const QByteArray material = CryptoUtils::deriveKey(passwordBytes, salt, iterations, aesKeySizeBits / 8 + 32);
    const QByteArray key = material.left(aesKeySizeBits / 8);
    const QByteArray macKey = material.mid(aesKeySizeBits / 8);
    encryptCbcV3(input, output, header, key, macKey, progress, log, cancel);
    OPENSSL_cleanse(const_cast<char*>(material.constData()), material.size());
  }
  OPENSSL_cleanse(const_cast<char*>(passwordBytes.constData()), passwordBytes.size());
  output.flush();
}

void CryptoService::decryptFile(
    const QString& inputPath, const QString& outputPath, const QString& password,
    const QList<QByteArray>& passwordFileHashes, std::function<void(qint64)> progress,
    std::function<void(const QString&)> log,
    std::function<bool()> cancel) {
  QFile input(inputPath);
  QFile output(outputPath);
  if (!input.open(QIODevice::ReadOnly)) fail("无法打开加密文件。");
  if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate)) fail("无法创建输出文件。");
  try {
    const HeaderInfo header = readHeader(input);
    if (!header.passwordFileHashes.isEmpty() && !passwordFileHashes.isEmpty()) {
      QList<QByteArray> expected = header.passwordFileHashes;
      QList<QByteArray> provided = passwordFileHashes;
      std::sort(expected.begin(), expected.end());
      std::sort(provided.begin(), provided.end());
      expected.erase(std::unique(expected.begin(), expected.end()), expected.end());
      provided.erase(std::unique(provided.begin(), provided.end()), provided.end());
      bool matches = expected.size() == provided.size();
      for (int index = 0; matches && index < expected.size(); ++index)
        matches = CryptoUtils::constantTimeEquals(expected.at(index), provided.at(index));
      if (!matches) fail("密码文件不匹配。");
    }
    if (progress) progress(header.raw.size());
    const QByteArray passwordBytes = password.toUtf8();
    const QByteArray key = CryptoUtils::deriveKey(passwordBytes, header.salt, header.iterations,
                                                  header.keySizeBits / 8);
    if (header.version >= 3) {
      if (header.algorithm == Algorithm::AesGcm) {
        decryptGcmV3(input, output, header, key, progress, log, cancel);
      } else {
        const QByteArray material = CryptoUtils::deriveKey(passwordBytes, header.salt, header.iterations,
                                                            header.keySizeBits / 8 + 32);
        decryptCbcV3(input, output, header, material.left(header.keySizeBits / 8),
                     material.mid(header.keySizeBits / 8), progress, log, cancel);
        OPENSSL_cleanse(const_cast<char*>(material.constData()), material.size());
      }
    } else if (header.algorithm == Algorithm::AesGcm) {
      decryptGcmV2(input, output, key, progress, cancel);
    } else {
      decryptCbcV2(input, output, key, progress, cancel);
    }
    OPENSSL_cleanse(const_cast<char*>(key.constData()), key.size());
    OPENSSL_cleanse(const_cast<char*>(passwordBytes.constData()), passwordBytes.size());
    output.flush();
  } catch (...) {
    output.close();
    QFile::remove(outputPath);
    throw;
  }
}
}
