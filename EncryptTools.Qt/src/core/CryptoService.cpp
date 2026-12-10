#include "CryptoService.h"
#include "CryptoUtils.h"
#include "PasswordFile.h"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/params.h>

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QMimeDatabase>
#include <QCryptographicHash>
#include <QString>

#include <memory>
#include <algorithm>
#include <stdexcept>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace EncryptTools {
namespace {
constexpr QByteArrayView HeaderMagic{"WXENC001", 8};
constexpr quint8 HeaderVersion = 10;
constexpr quint8 MetadataHeaderVersion = 9;
constexpr quint8 AuthHeaderVersion = 8;
constexpr quint8 UpdatedHeaderVersion = 10;
constexpr quint8 EncryptTypeCbc = 1;
constexpr quint8 EncryptTypeGcm = 2;
constexpr quint16 KdfPbkdf2HmacSha256 = 1;
constexpr quint32 HeaderFlagPlaintextLengthKnown = 0x00000001;
constexpr int HeaderMetadataTagSize = 32;

struct HeaderInfo {
  quint8 version = 0;
  quint8 cryptoVersion = 0;
  Algorithm algorithm = Algorithm::AesCbc;
  quint32 iterations = 0;
  QByteArray salt;
  quint32 keySizeBits = 256;
  quint16 kdfId = KdfPbkdf2HmacSha256;
  quint32 flags = 0;
  qint64 plaintextLength = 0;
  QString contentType;
  QString originalFileName;
  QList<QByteArray> passwordFileHashes;
  QList<QString> passwordFileNames;
  QList<QList<QByteArray>> previousPasswordFileLayers;
  QList<QList<QString>> previousPasswordFileLayersNames;
  qint64 encryptedAtMs = 0;
  QByteArray raw;
  QByteArray authRaw;
  QByteArray metadataTag;

  QByteArray authenticationHeader() const {
    return authRaw.isEmpty() ? raw : authRaw;
  }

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

[[noreturn]] void fail(const QString& message) { throw std::runtime_error(message.toUtf8().constData()); }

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

QByteArray headerMetadataTag(const QByteArray& header, const QByteArray& key) {
  HmacSha256 hmac(key);
  hmac.update("WXENC001:header-metadata");
  hmac.update(header);
  return hmac.final();
}

void sealHeaderMetadata(QByteArray& header, const QByteArray& key) {
  if (header.size() < HeaderMetadataTagSize) fail("文件头长度不足。");
  const QByteArray tag = headerMetadataTag(header.left(header.size() - HeaderMetadataTagSize), key);
  header.replace(header.size() - HeaderMetadataTagSize, HeaderMetadataTagSize, tag);
}

bool verifyHeaderMetadata(const HeaderInfo& header, const QByteArray& key) {
  if (header.version < HeaderVersion) return true;
  if (header.metadataTag.size() != HeaderMetadataTagSize) return false;
  const QByteArray expected = headerMetadataTag(
      header.raw.left(header.raw.size() - HeaderMetadataTagSize), key);
  return CryptoUtils::constantTimeEquals(expected, header.metadataTag);
}

QString combinePasswords(const QStringList& passwords) {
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

void appendInt16(QByteArray& data, quint16 value) {
  data.append(static_cast<char>(value & 0xFF));
  data.append(static_cast<char>((value >> 8) & 0xFF));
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

quint16 readInt16(const QByteArray& data, int offset) {
  if (offset < 0 || offset + 2 > data.size()) fail("文件头不完整。");
  return static_cast<quint16>(static_cast<unsigned char>(data[offset])) |
      (static_cast<quint16>(static_cast<unsigned char>(data[offset + 1])) << 8);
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
                       const QList<QList<QString>>& previousPasswordFileLayersNames,
                       qint64 plaintextLength, const QString& contentType,
                       quint8 formatVersion) {
  QByteArray header;
  header.append(HeaderMagic.constData(), HeaderMagic.size());
  header.append(static_cast<char>(formatVersion));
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
  if (formatVersion >= MetadataHeaderVersion) {
    appendInt16(header, KdfPbkdf2HmacSha256);
    appendInt32(header, HeaderFlagPlaintextLengthKnown);
    appendInt64(header, static_cast<quint64>(plaintextLength));
    const QByteArray mimeType = contentType.toUtf8();
    appendInt32(header, static_cast<quint32>(mimeType.size()));
    header.append(mimeType);
    header.append(static_cast<char>(3));
    appendInt32(header, 0);
  }
  if (formatVersion >= HeaderVersion) header.append(HeaderMetadataTagSize, '\0');
  return header;
}

QByteArray buildUpdatedHeader(const HeaderInfo& info, const QList<QString>& passwordFileNames,
                              const QList<QList<QString>>& previousPasswordFileLayersNames,
                              qint64 encryptedAtMs) {
  QByteArray header;
  header.append(HeaderMagic.constData(), HeaderMagic.size());
  header.append(static_cast<char>(UpdatedHeaderVersion));
  header.append(static_cast<char>(info.algorithm == Algorithm::AesGcm ? EncryptTypeGcm : EncryptTypeCbc));
  header.append(6, '\0');
  appendInt32(header, info.iterations);
  appendInt32(header, static_cast<quint32>(info.salt.size()));
  header.append(info.salt);
  appendInt32(header, info.keySizeBits);
  const QByteArray name = QFileInfo(info.originalFileName).fileName().toUtf8();
  appendInt32(header, static_cast<quint32>(name.size()));
  header.append(name);
  appendHashList(header, info.passwordFileHashes, passwordFileNames);
  appendInt32(header, static_cast<quint32>(info.previousPasswordFileLayers.size()));
  for (int index = 0; index < info.previousPasswordFileLayers.size(); ++index)
    appendHashList(header, info.previousPasswordFileLayers.at(index),
                   previousPasswordFileLayersNames.value(index));
  appendInt64(header, static_cast<quint64>(encryptedAtMs));
  appendInt16(header, info.kdfId);
  appendInt32(header, info.flags);
  appendInt64(header, static_cast<quint64>(info.plaintextLength));
  const QByteArray mimeType = info.contentType.toUtf8();
  appendInt32(header, static_cast<quint32>(mimeType.size()));
  header.append(mimeType);
  header.append(static_cast<char>(info.cryptoVersion));
  const QByteArray authHeader = info.authenticationHeader();
  appendInt32(header, static_cast<quint32>(authHeader.size()));
  header.append(authHeader);
  header.append(HeaderMetadataTagSize, '\0');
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
  info.cryptoVersion = version;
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
  if (version >= MetadataHeaderVersion) {
    info.kdfId = readInt16(readBytes(2), 0);
    if (info.kdfId != KdfPbkdf2HmacSha256) fail("文件头 KDF 参数无效。");
    info.flags = readInt32(readBytes(4), 0);
    info.plaintextLength = static_cast<qint64>(readInt64(readBytes(8), 0));
    if (info.plaintextLength < 0) fail("文件头明文长度无效。");
    const quint32 contentTypeLength = readInt32(readBytes(4), 0);
    if (contentTypeLength > 4096) fail("文件头文件类型无效。");
    info.contentType = contentTypeLength > 0
        ? QString::fromUtf8(readBytes(contentTypeLength)) : QString();
  }
  if (version >= AuthHeaderVersion) {
    info.cryptoVersion = static_cast<unsigned char>(readBytes(1)[0]);
    if (info.cryptoVersion < 1 || info.cryptoVersion > version)
      fail("文件头加密版本无效。");
    const quint32 authHeaderLength = readInt32(readBytes(4), 0);
    if (authHeaderLength > 1024 * 1024 ||
        (version < HeaderVersion && authHeaderLength < 1))
      fail("文件头认证数据长度无效。");
    info.authRaw = readBytes(authHeaderLength);
  }
  if (version >= HeaderVersion)
    info.metadataTag = readBytes(HeaderMetadataTagSize);
  info.raw = raw;
  return info;
}

qint64 cbcCiphertextLength(qint64 plaintextLength) {
  return (plaintextLength / 16 + 1) * 16;
}

bool resizeOutput(QFile& output, qint64 size) {
  if (output.resize(size)) return true;
  fail("无法修正续传临时文件。");
}

const EVP_CIPHER* cbcCipher(int keyLength) {
  switch (keyLength) {
    case 16: return EVP_aes_128_cbc();
    case 24: return EVP_aes_192_cbc();
    case 32: return EVP_aes_256_cbc();
    default: return nullptr;
  }
}

bool verifyCbcHmac(QFile& input, const HeaderInfo& header, const QByteArray& macKey,
                   std::function<bool()> cancel = {}) {
  input.seek(header.raw.size());
  const QByteArray iv = readExact(input, 16);
  const qint64 cipherLength = input.size() - input.pos() - 32;
  if (cipherLength <= 0 || cipherLength % 16 != 0) fail("CBC 密文长度无效。");
  input.seek(input.size() - 32);
  const QByteArray expectedMac = readExact(input, 32);
  HmacSha256 hmac(macKey);
  hmac.update(header.authenticationHeader());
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
  return CryptoUtils::constantTimeEquals(expectedMac, hmac.final());
}

bool decryptCbcBlockNoPadding(const QByteArray& key, const QByteArray& iv,
                              const QByteArray& ciphertext, QByteArray& plaintext) {
  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher || iv.size() != 16 || ciphertext.size() != 16) return false;
  CipherCtx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  if (!ctx || EVP_DecryptInit_ex(ctx.get(), cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(iv.constData())) != 1)
    return false;
  if (EVP_CIPHER_CTX_set_padding(ctx.get(), 0) != 1) return false;
  plaintext.resize(32, '\0');
  int length = 0;
  if (EVP_DecryptUpdate(ctx.get(), reinterpret_cast<unsigned char*>(plaintext.data()), &length,
      reinterpret_cast<const unsigned char*>(ciphertext.constData()), ciphertext.size()) != 1)
    return false;
  int finalLength = 0;
  if (EVP_DecryptFinal_ex(ctx.get(), reinterpret_cast<unsigned char*>(plaintext.data()) + length,
      &finalLength) != 1)
    return false;
  plaintext.resize(length + finalLength);
  return plaintext.size() == 16;
}

bool cbcPlaintextLength(QFile& input, const HeaderInfo& header, const QByteArray& key,
                        qint64* plaintextLength) {
  input.seek(header.raw.size());
  const QByteArray iv = readExact(input, 16);
  const qint64 cipherLength = input.size() - input.pos() -
      (header.cryptoVersion >= 3 ? 32 : 0);
  if (cipherLength <= 0 || cipherLength % 16 != 0) fail("CBC 密文长度无效。");
  const qint64 lastBlockOffset = header.raw.size() + iv.size() + cipherLength - 16;
  input.seek(lastBlockOffset);
  const QByteArray lastBlock = readExact(input, 16);
  QByteArray previousBlock = iv;
  if (cipherLength > 16) {
    input.seek(lastBlockOffset - 16);
    previousBlock = readExact(input, 16);
  }
  QByteArray lastPlaintext;
  if (!decryptCbcBlockNoPadding(key, previousBlock, lastBlock, lastPlaintext))
    return false;
  const unsigned char padding = static_cast<unsigned char>(lastPlaintext.at(lastPlaintext.size() - 1));
  if (padding < 1 || padding > 16) return false;
  for (int index = 16 - padding; index < 16; ++index)
    if (static_cast<unsigned char>(lastPlaintext[index]) != padding) return false;
  *plaintextLength = cipherLength - padding;
  return true;
}

void encryptGcmV3(QFile& input, QFile& output, const QByteArray& header,
                  const QByteArray& key, std::function<void(qint64)> progress,
                  std::function<void(const QString&)> log,
                  std::function<bool()> cancel,
                  const ResumeSnapshot& snapshot) {
  QByteArray headerNonce;
  QByteArray headerTag;
  QByteArray sizeBuffer;
  QByteArray headerAad;
  qint64 processedPlaintext = 0;
  quint32 blockIndex = 0;
  if (snapshot.valid) {
    output.seek(header.size());
    headerNonce = readExact(output, 12);
    headerTag = readExact(output, 16);
    sizeBuffer = readExact(output, 12);
    headerAad = header + sizeBuffer;
    QByteArray ignored;
    if (!CryptoUtils::gcmDecrypt(key, headerNonce, {}, headerTag, headerAad, ignored))
      fail("GCM 文件头认证失败，密码错误或文件已被篡改。");
    const quint64 plaintextLength = readInt64(sizeBuffer, 4);
    if (plaintextLength != static_cast<quint64>(input.size()))
      fail("续传文件与原始文件大小不一致。");
    processedPlaintext = snapshot.processedBytes;
    blockIndex = static_cast<quint32>(processedPlaintext / CryptoService::BufferSize +
        (processedPlaintext % CryptoService::BufferSize != 0 ? 1 : 0));
    input.seek(processedPlaintext);
    output.seek(output.size());
    if (log) log(QString("从 %1 字节处继续 GCM 加密。").arg(processedPlaintext));
  } else {
    headerNonce = CryptoUtils::randomBytes(12);
    QByteArray headerCipher;
    sizeBuffer.clear();
    appendInt32(sizeBuffer, CryptoService::BufferSize);
    appendInt64(sizeBuffer, input.size());
    headerAad = header + sizeBuffer;
    if (!CryptoUtils::gcmEncrypt(key, headerNonce, {}, headerAad, headerCipher, headerTag))
      fail("GCM 文件头认证失败。");
    writeExact(output, headerNonce + headerTag + sizeBuffer);
    input.seek(0);
    if (log) log("GCM 文件头认证完成。");
  }

  QByteArray blockAad = headerAad;
  blockAad.append(4, '\0');
  while (!input.atEnd()) {
    if (cancel && cancel()) fail("任务已取消。");
    const QByteArray plaintext = input.read(CryptoService::BufferSize);
    if (plaintext.isEmpty()) break;
    const QByteArray nonce = CryptoUtils::randomBytes(12);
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
                  std::function<bool()> cancel,
                  const ResumeSnapshot& snapshot) {
  const QByteArray headerNonce = readExact(input, 12);
  const QByteArray headerTag = readExact(input, 16);
  const QByteArray sizeBuffer = readExact(input, 12);
  const QByteArray headerAad = header.authenticationHeader() + sizeBuffer;
  QByteArray ignored;
  if (!CryptoUtils::gcmDecrypt(key, headerNonce, {}, headerTag, headerAad, ignored))
    fail("GCM 文件头认证失败，密码错误或文件已被篡改。");
  const quint32 chunkSize = readInt32(sizeBuffer, 0);
  const quint64 plaintextLength = readInt64(sizeBuffer, 4);
  if (chunkSize < 1 || chunkSize > 64 * 1024 * 1024) fail("GCM 分块参数无效。");
  qint64 processedPlaintext = 0;
  quint32 blockIndex = 0;
  if (snapshot.valid) {
    processedPlaintext = output.size();
    if (processedPlaintext < 0 || processedPlaintext > static_cast<qint64>(plaintextLength))
      fail("GCM 续传输出长度无效。");
    blockIndex = static_cast<quint32>(processedPlaintext / chunkSize +
        (processedPlaintext % chunkSize != 0 ? 1 : 0));
    input.seek(snapshot.processedBytes);
    output.seek(output.size());
    if (log) log(QString("从 %1 字节处继续 GCM 解密。").arg(processedPlaintext));
  } else if (progress) {
    progress(headerNonce.size() + headerTag.size() + sizeBuffer.size());
  }
  QByteArray blockAad = headerAad;
  blockAad.append(4, '\0');
  quint64 remaining = plaintextLength - static_cast<quint64>(processedPlaintext);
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
                  std::function<bool()> cancel,
                  const ResumeSnapshot& snapshot) {
  QByteArray iv;
  QByteArray resumeIv;
  qint64 existingCiphertext = 0;
  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher) fail("不支持的 AES 密钥长度。");
  if (snapshot.valid) {
    output.seek(header.size());
    iv = readExact(output, 16);
    existingCiphertext = output.size() - output.pos();
    if (existingCiphertext < 0 || existingCiphertext % 16 != 0)
      fail("CBC 续传临时文件长度无效。");
    if (existingCiphertext > cbcCiphertextLength(input.size()))
      fail("CBC 续传临时文件超出预期长度。");
    input.seek(snapshot.processedBytes);
    if (existingCiphertext > 0) {
      output.seek(output.size() - 16);
      resumeIv = readExact(output, 16);
    } else {
      resumeIv = iv;
    }
    output.seek(output.size());
    if (log) log(QString("从 %1 字节处继续 CBC 加密。").arg(snapshot.processedBytes));
  } else {
    iv = CryptoUtils::randomBytes(16);
    writeExact(output, iv);
    resumeIv = iv;
    input.seek(0);
  }
  CipherCtx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  if (!ctx || EVP_EncryptInit_ex(ctx.get(), cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(resumeIv.constData())) != 1)
    fail("CBC 初始化失败。");

  HmacSha256 hmac(macKey);
  hmac.update(header);
  hmac.update(iv);
  if (snapshot.valid && existingCiphertext > 0) {
    output.seek(header.size() + iv.size());
    qint64 remaining = existingCiphertext;
    while (remaining > 0) {
      const QByteArray ciphertext = output.read(qMin<qint64>(CryptoService::BufferSize, remaining));
      if (ciphertext.isEmpty()) fail("读取 CBC 续传数据失败。");
      hmac.update(ciphertext);
      remaining -= ciphertext.size();
    }
    output.seek(output.size());
  }

  if (snapshot.valid && existingCiphertext == cbcCiphertextLength(input.size())) {
    writeExact(output, hmac.final());
    if (log) log("CBC 加密完成，HMAC-SHA256 已写入。");
    return;
  }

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
                  std::function<bool()> cancel,
                  const ResumeSnapshot& snapshot) {
  const QByteArray iv = readExact(input, 16);
  const qint64 cipherLength = input.size() - input.pos() - 32;
  if (cipherLength <= 0 || cipherLength % 16 != 0) fail("CBC 密文长度无效。");
  input.seek(input.size() - 32);
  const QByteArray expectedMac = readExact(input, 32);

  HmacSha256 hmac(macKey);
  hmac.update(header.authenticationHeader());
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
  qint64 processedCiphertext = 0;
  QByteArray resumeIv = iv;
  if (snapshot.valid) {
    processedCiphertext = output.size();
    if (processedCiphertext < 0 || processedCiphertext % 16 != 0 ||
        processedCiphertext > cipherLength - 16)
      fail("CBC 续传输出长度无效。");
    input.seek(header.raw.size() + iv.size() + processedCiphertext);
    if (processedCiphertext > 0) {
      input.seek(header.raw.size() + iv.size() + processedCiphertext - 16);
      resumeIv = readExact(input, 16);
      input.seek(header.raw.size() + iv.size() + processedCiphertext);
    }
    output.seek(output.size());
    if (log) log(QString("从 %1 字节处继续 CBC 解密。").arg(processedCiphertext));
  } else {
    if (progress) progress(iv.size() + expectedMac.size());
    input.seek(header.raw.size() + iv.size());
  }

  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher) fail("不支持的 AES 密钥长度。");
  CipherCtx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  if (!ctx || EVP_DecryptInit_ex(ctx.get(), cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(resumeIv.constData())) != 1)
    fail("CBC 初始化失败。");
  QByteArray buffer(CryptoService::BufferSize + 32, '\0');
  if (!snapshot.valid) input.seek(header.raw.size() + iv.size());
  remaining = cipherLength - processedCiphertext;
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

int CryptoService::kdfId(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return 0;
  try {
    return readHeader(file).kdfId;
  } catch (...) {
    return 0;
  }
}

qint64 CryptoService::plaintextLength(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return -1;
  try {
    const HeaderInfo header = readHeader(file);
    return header.flags & HeaderFlagPlaintextLengthKnown ? header.plaintextLength : -1;
  } catch (...) {
    return -1;
  }
}

QString CryptoService::contentType(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  try {
    const HeaderInfo header = readHeader(file);
    if (!header.contentType.isEmpty()) return header.contentType;
    return QMimeDatabase().mimeTypeForFile(header.originalFileName).name();
  } catch (...) {
    return {};
  }
}

int CryptoService::headerVersion(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return 0;
  try {
    return readHeader(file).version;
  } catch (...) {
    return 0;
  }
}

qint64 CryptoService::headerSize(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return 0;
  try {
    return readHeader(file).raw.size();
  } catch (...) {
    return 0;
  }
}

bool CryptoService::needsHeaderUpdate(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return false;
  try {
    const HeaderInfo header = readHeader(file);
    return header.version < HeaderVersion ||
        !(header.flags & HeaderFlagPlaintextLengthKnown) || header.contentType.isEmpty();
  } catch (...) {
    return false;
  }
}

bool CryptoService::updateHeaderInfo(const QString& path,
                                     const QHash<QByteArray, QString>& passwordFilesByHash,
                                     QString* error, std::function<void(int)> progress,
                                     std::function<bool()> cancel,
                                     const QString& temporaryPath) {
  auto reportProgress = [&progress](int percent) {
    if (progress) progress(qBound(0, percent, 100));
  };
  reportProgress(0);
  if (cancel && cancel()) {
    if (error) *error = "任务已暂停。";
    return false;
  }
  auto setError = [&](const QString& message) {
    if (error) *error = message;
    return false;
  };

  QFile input(path);
  if (!input.open(QIODevice::ReadOnly)) return setError("无法打开加密文件。");
  HeaderInfo header;
  try {
    header = readHeader(input);
  } catch (const std::exception& exception) {
    return setError(QString::fromUtf8(exception.what()));
  }
  if (header.version >= HeaderVersion &&
      (header.flags & HeaderFlagPlaintextLengthKnown) && !header.contentType.isEmpty())
  {
    reportProgress(100);
    return true;
  }
  if (cancel && cancel()) {
    if (error) *error = "任务已暂停。";
    return false;
  }

  header.flags = 0;
  header.plaintextLength = 0;
  header.contentType = QMimeDatabase().mimeTypeForFile(
      header.originalFileName.isEmpty() ? path : header.originalFileName).name();
  if (header.cryptoVersion >= 3 && header.algorithm == Algorithm::AesGcm) {
    try {
      input.seek(header.raw.size());
      readExact(input, 12);
      readExact(input, 16);
      const QByteArray sizeBuffer = readExact(input, 12);
      const qint64 plaintextLength = static_cast<qint64>(readInt64(sizeBuffer, 4));
      if (plaintextLength >= 0) {
        header.plaintextLength = plaintextLength;
        header.flags |= HeaderFlagPlaintextLengthKnown;
      }
    } catch (...) {
      header.flags &= ~HeaderFlagPlaintextLengthKnown;
    }
  } else if (header.algorithm == Algorithm::AesGcm) {
    const qint64 payloadSize = input.size() - header.raw.size() - 12;
    const qint64 blockSize = static_cast<qint64>(CryptoService::BufferSize) + 16;
    if (payloadSize >= 0) {
      const qint64 fullBlocks = payloadSize / blockSize;
      const qint64 remainder = payloadSize % blockSize;
      if (remainder == 0 || remainder > 16) {
        header.plaintextLength = fullBlocks * CryptoService::BufferSize +
            (remainder == 0 ? 0 : remainder - 16);
        header.flags |= HeaderFlagPlaintextLengthKnown;
      }
    }
  }
  reportProgress(15);

  const QList<QList<QByteArray>> layers = header.passwordFileLayers();
  if (layers.isEmpty()) return setError("文件没有可匹配的密码文件信息。");
  QList<QList<QString>> matchedNames;
  for (const QList<QByteArray>& layer : layers) {
    if (layer.isEmpty()) return setError("文件存在空的密码文件层。");
    QList<QString> names;
    for (const QByteArray& hash : layer) {
      const auto matched = passwordFilesByHash.constFind(hash);
      if (matched == passwordFilesByHash.cend())
        return setError("密码文件不匹配，已跳过。");
      names.append(QFileInfo(matched.value()).fileName());
    }
    matchedNames.append(names);
  }

  QList<QString> currentNames;
  QList<QList<QString>> previousNames;
  if (!header.passwordFileHashes.isEmpty()) {
    currentNames = matchedNames.takeFirst();
    previousNames = matchedNames;
  } else {
    previousNames = matchedNames;
  }

  const qint64 encryptedAtMs = header.encryptedAtMs > 0
      ? header.encryptedAtMs
      : QFileInfo(path).lastModified().toMSecsSinceEpoch();
  const auto permissions = QFileInfo(path).permissions();
  QByteArray updatedHeaderBuffer;

  try {
    const QList<QByteArray>& outerHashes = header.passwordFileHashes.isEmpty()
        ? layers.constFirst() : header.passwordFileHashes;
    QStringList passwords;
    for (const QByteArray& hash : outerHashes)
      passwords.append(PasswordFile::load(passwordFilesByHash.value(hash)));
    const QByteArray passwordBytes = combinePasswords(passwords).toUtf8();
    if (header.algorithm == Algorithm::AesGcm) {
      const QByteArray key = CryptoUtils::deriveKey(
          passwordBytes, header.salt, header.iterations, header.keySizeBits / 8);
      if (header.cryptoVersion >= 3) {
        input.seek(header.raw.size());
        const QByteArray nonce = readExact(input, 12);
        const QByteArray tag = readExact(input, 16);
        const QByteArray sizeBuffer = readExact(input, 12);
        QByteArray ignored;
        if (!CryptoUtils::gcmDecrypt(key, nonce, {}, tag,
            header.authenticationHeader() + sizeBuffer, ignored))
          fail("GCM 文件头认证失败。");
      }
      QByteArray updatedHeader = buildUpdatedHeader(
          header, currentNames, previousNames, encryptedAtMs);
      sealHeaderMetadata(updatedHeader, key);
      updatedHeaderBuffer = updatedHeader;
      OPENSSL_cleanse(const_cast<char*>(key.constData()), key.size());
    } else {
      const QByteArray material = CryptoUtils::deriveKey(
          passwordBytes, header.salt, header.iterations, header.keySizeBits / 8 + 32);
      const QByteArray key = material.left(header.keySizeBits / 8);
      const QByteArray macKey = material.mid(header.keySizeBits / 8);
      if (header.cryptoVersion >= 3) {
        if (header.version >= HeaderVersion) {
          if (!verifyHeaderMetadata(header, macKey))
            fail("CBC 文件头认证失败。");
        } else if (!verifyCbcHmac(input, header, macKey, cancel)) {
          fail("CBC 文件完整性校验失败。");
        }
      }
      qint64 plaintextLength = 0;
      if (!cbcPlaintextLength(input, header, key, &plaintextLength))
        fail("CBC 明文长度校验失败。");
      header.plaintextLength = plaintextLength;
      header.flags |= HeaderFlagPlaintextLengthKnown;
      QByteArray updatedHeader = buildUpdatedHeader(
          header, currentNames, previousNames, encryptedAtMs);
      sealHeaderMetadata(updatedHeader, material.mid(header.keySizeBits / 8));
      updatedHeaderBuffer = updatedHeader;
      OPENSSL_cleanse(const_cast<char*>(material.constData()), material.size());
    }
    OPENSSL_cleanse(const_cast<char*>(passwordBytes.constData()), passwordBytes.size());
  } catch (const std::exception& exception) {
    return setError(QString("密码文件验证失败：%1").arg(QString::fromUtf8(exception.what())));
  }

  const QString tempPath = temporaryPath.isEmpty()
      ? path + ".header-updating.tmp" : temporaryPath;
  QFile output(tempPath);
  qint64 copied = 0;
  bool resumeValid = false;
  if (QFileInfo::exists(tempPath) && output.open(QIODevice::ReadWrite)) {
    if (output.size() >= updatedHeaderBuffer.size()) {
      const QByteArray existingHeader = output.read(updatedHeaderBuffer.size());
      output.seek(0);
      if (existingHeader == updatedHeaderBuffer) {
        copied = output.size() - updatedHeaderBuffer.size();
        const qint64 payloadSize = input.size() - header.raw.size();
        if (copied <= payloadSize) resumeValid = true;
      }
    }
    if (!resumeValid) {
      output.close();
      if (!QFile::remove(tempPath)) return setError("无法重置头信息更新临时文件。");
    }
  }
  if (!resumeValid) {
    if (!output.open(QIODevice::WriteOnly)) return setError("无法创建头信息更新临时文件。");
    if (output.write(updatedHeaderBuffer) != updatedHeaderBuffer.size())
      return setError("写入新文件头失败。");
  } else {
    output.seek(output.size());
  }
  input.seek(header.raw.size());
  const qint64 payloadSize = input.size() - header.raw.size();
  if (resumeValid) input.seek(header.raw.size() + copied);
  reportProgress(payloadSize > 0 ? 15 + static_cast<int>(copied * 80 / payloadSize) : 95);
  QByteArray buffer(CryptoService::BufferSize, '\0');
  while (!input.atEnd()) {
    if (cancel && cancel()) {
      output.flush();
      output.close();
      input.close();
      if (error) *error = "任务已暂停。";
      return false;
    }
    const qint64 count = input.read(buffer.data(), buffer.size());
    if (count < 0) {
      QFile::remove(tempPath);
      return setError("读取原加密文件失败。");
    }
    if (count > 0 && output.write(buffer.constData(), count) != count) {
      QFile::remove(tempPath);
      return setError("复制原加密数据失败。");
    }
    if (count > 0) {
      copied += count;
      reportProgress(payloadSize > 0 ? 15 + static_cast<int>(copied * 80 / payloadSize) : 95);
    }
  }
  input.close();
  output.flush();
  output.close();
  bool replaced = false;
#ifdef Q_OS_WIN
  replaced = ReplaceFileW(reinterpret_cast<const wchar_t*>(path.utf16()),
      reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(tempPath).utf16()),
      nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) != 0;
#else
  if (QFile::remove(path)) replaced = QFile::rename(tempPath, path);
#endif
  if (!replaced) return setError("替换加密文件失败。");
  QFile::setPermissions(path, permissions);
  reportProgress(100);
  return true;
}

ResumeSnapshot CryptoService::prepareResume(const QString& inputPath,
                                            const QString& outputPath, bool encrypt) {
  ResumeSnapshot snapshot;
  const QFileInfo inputInfo(inputPath);
  if (!inputInfo.exists() || !inputInfo.isFile()) return snapshot;
  snapshot.totalBytes = inputInfo.size();

  QFile output(outputPath);
  if (!QFileInfo::exists(outputPath) || QFileInfo(outputPath).size() == 0) return snapshot;
  if (!output.open(QIODevice::ReadWrite)) return snapshot;

  try {
    if (encrypt) {
      output.seek(0);
      const HeaderInfo header = readHeader(output);
      if (header.algorithm == Algorithm::AesGcm) {
        const qint64 payloadOffset = header.raw.size() + 12 + 16 + 12;
        if (output.size() < payloadOffset) return snapshot;
        output.seek(header.raw.size());
        readExact(output, 12);
        readExact(output, 16);
        const QByteArray sizeBuffer = readExact(output, 12);
        const quint32 chunkSize = readInt32(sizeBuffer, 0);
        const quint64 plaintextLength = readInt64(sizeBuffer, 4);
        if (chunkSize < 1 || chunkSize > 64 * 1024 * 1024 ||
            plaintextLength != static_cast<quint64>(inputInfo.size()))
          return snapshot;

        const qint64 payloadSize = output.size() - payloadOffset;
        qint64 consumed = 0;
        qint64 processed = 0;
        quint64 remaining = plaintextLength;
        while (remaining > 0) {
          const qint64 length = static_cast<qint64>(qMin<quint64>(chunkSize, remaining));
          const qint64 blockSize = 12 + length + 16;
          if (consumed + blockSize > payloadSize) break;
          consumed += blockSize;
          processed += length;
          remaining -= length;
        }
        if (consumed < payloadSize) resizeOutput(output, payloadOffset + consumed);
        snapshot.valid = true;
        snapshot.processedBytes = processed;
        snapshot.complete = remaining == 0;
        return snapshot;
      }

      const qint64 cipherLength = cbcCiphertextLength(inputInfo.size());
      const qint64 expectedSize = header.raw.size() + 16 + cipherLength + 32;
      if (output.size() < header.raw.size() + 16 || output.size() > expectedSize)
        return snapshot;
      const qint64 existingCiphertext = output.size() - header.raw.size() - 16;
      if (existingCiphertext % 16 != 0) return snapshot;
      snapshot.valid = true;
      snapshot.processedBytes = qMin<qint64>(inputInfo.size(), existingCiphertext);
      snapshot.complete = output.size() == expectedSize;
      return snapshot;
    }

    QFile input(inputPath);
    if (!input.open(QIODevice::ReadOnly)) return snapshot;
    const HeaderInfo header = readHeader(input);
    if (header.cryptoVersion < 3) return snapshot;
    if (header.algorithm == Algorithm::AesGcm) {
      const QByteArray headerNonce = readExact(input, 12);
      const QByteArray headerTag = readExact(input, 16);
      const QByteArray sizeBuffer = readExact(input, 12);
      (void)headerNonce;
      (void)headerTag;
      const quint32 chunkSize = readInt32(sizeBuffer, 0);
      const quint64 plaintextLength = readInt64(sizeBuffer, 4);
      if (chunkSize < 1 || chunkSize > 64 * 1024 * 1024) return snapshot;

      const qint64 outputSize = output.size();
      qint64 processedPlaintext = 0;
      qint64 processedInput = header.raw.size() + 12 + 16 + 12;
      quint64 remaining = plaintextLength;
      while (remaining > 0) {
        const qint64 length = static_cast<qint64>(qMin<quint64>(chunkSize, remaining));
        if (processedPlaintext + length > outputSize) break;
        processedPlaintext += length;
        processedInput += 12 + length + 16;
        remaining -= length;
      }
      if (processedPlaintext < outputSize) resizeOutput(output, processedPlaintext);
      snapshot.valid = true;
      snapshot.processedBytes = processedInput;
      snapshot.complete = remaining == 0;
      return snapshot;
    }

    const QByteArray iv = readExact(input, 16);
    (void)iv;
    const qint64 cipherLength = input.size() - input.pos() - 32;
    if (cipherLength <= 0 || cipherLength % 16 != 0) return snapshot;
    const qint64 outputSize = output.size();
    if (outputSize % 16 != 0 || outputSize > cipherLength - 16) return snapshot;
    snapshot.valid = true;
    snapshot.processedBytes = header.raw.size() + 16 + 32 + outputSize;
    snapshot.complete = false;
    return snapshot;
  } catch (...) {
    return ResumeSnapshot{};
  }
}

void CryptoService::encryptFile(const QString& inputPath, const QString& outputPath,
                                Algorithm algorithm, const QString& password,
                                int iterations, int aesKeySizeBits,
                                const QList<QByteArray>& passwordFileHashes,
                                std::function<void(qint64)> progress,
                                std::function<void(const QString&)> log,
                                 std::function<bool()> cancel,
                                 const QList<QString>& passwordFileNames,
                                 bool resume, int headerVersionOverride) {
  if (algorithm != Algorithm::AesCbc && algorithm != Algorithm::AesGcm)
    fail("仅支持 AES-CBC 与 AES-GCM。");
  if (password.isEmpty()) fail("密码不能为空。");
  if (iterations < 100000) fail("PBKDF2 迭代次数不能低于 100000。");
  if (aesKeySizeBits != 128 && aesKeySizeBits != 192 && aesKeySizeBits != 256)
    fail("AES 密钥长度仅支持 128/192/256 位。");
  const quint8 formatVersion = headerVersionOverride == 0
      ? HeaderVersion : static_cast<quint8>(headerVersionOverride);
  if (formatVersion != 7 && formatVersion != HeaderVersion)
    fail("不支持的文件头版本。");
  QFile input(inputPath);
  QFile output(outputPath);
  if (!input.open(QIODevice::ReadOnly)) fail("无法打开输入文件。");
  const ResumeSnapshot snapshot = resume ? prepareResume(inputPath, outputPath, true)
                                          : ResumeSnapshot{};
  if (!output.open(snapshot.valid ? QIODevice::ReadWrite
                                  : QIODevice::ReadWrite | QIODevice::Truncate))
    fail("无法创建输出文件。");

  QByteArray salt;
  QByteArray header;
  HeaderInfo existingHeader;
  if (snapshot.valid) {
    output.seek(0);
    existingHeader = readHeader(output);
    if (existingHeader.algorithm != algorithm || existingHeader.iterations != static_cast<quint32>(iterations) ||
        existingHeader.keySizeBits != static_cast<quint32>(aesKeySizeBits) ||
        existingHeader.passwordFileHashes != passwordFileHashes ||
        existingHeader.passwordFileNames != passwordFileNames ||
        existingHeader.originalFileName != QFileInfo(inputPath).fileName())
      fail("续传参数与已存在的任务不一致。");
    salt = existingHeader.salt;
    header = existingHeader.raw;
  } else {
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
    salt = CryptoUtils::randomBytes(16);
    const QString contentType = QMimeDatabase().mimeTypeForFile(inputPath).name();
    header = buildHeader(algorithm, iterations, salt, aesKeySizeBits,
                         inputPath, passwordFileHashes, passwordFileNames,
                         previousPasswordFileLayers, previousPasswordFileLayersNames,
                         input.size(), contentType, formatVersion);
    writeExact(output, header);
  }
  const QByteArray passwordBytes = password.toUtf8();
  if (algorithm == Algorithm::AesGcm) {
    const QByteArray key = CryptoUtils::deriveKey(passwordBytes, salt, iterations, aesKeySizeBits / 8);
    if (snapshot.valid) {
      if (!verifyHeaderMetadata(existingHeader, key)) fail("文件头完整性校验失败。");
      if (snapshot.complete) {
        output.flush();
        OPENSSL_cleanse(const_cast<char*>(key.constData()), key.size());
        OPENSSL_cleanse(const_cast<char*>(passwordBytes.constData()), passwordBytes.size());
        return;
      }
    } else if (formatVersion >= HeaderVersion) {
      sealHeaderMetadata(header, key);
      output.seek(0);
      writeExact(output, header);
      output.seek(header.size());
    }
    encryptGcmV3(input, output, header, key, progress, log, cancel, snapshot);
    OPENSSL_cleanse(const_cast<char*>(key.constData()), key.size());
  } else {
    const QByteArray material = CryptoUtils::deriveKey(passwordBytes, salt, iterations, aesKeySizeBits / 8 + 32);
    const QByteArray key = material.left(aesKeySizeBits / 8);
    const QByteArray macKey = material.mid(aesKeySizeBits / 8);
    if (snapshot.valid) {
      if (!verifyHeaderMetadata(existingHeader, macKey)) fail("文件头完整性校验失败。");
      if (snapshot.complete) {
        output.flush();
        OPENSSL_cleanse(const_cast<char*>(material.constData()), material.size());
        OPENSSL_cleanse(const_cast<char*>(passwordBytes.constData()), passwordBytes.size());
        return;
      }
    } else if (formatVersion >= HeaderVersion) {
      sealHeaderMetadata(header, macKey);
      output.seek(0);
      writeExact(output, header);
      output.seek(header.size());
    }
    encryptCbcV3(input, output, header, key, macKey, progress, log, cancel, snapshot);
    OPENSSL_cleanse(const_cast<char*>(material.constData()), material.size());
  }
  OPENSSL_cleanse(const_cast<char*>(passwordBytes.constData()), passwordBytes.size());
  output.flush();
}

void CryptoService::decryptFile(
    const QString& inputPath, const QString& outputPath, const QString& password,
    const QList<QByteArray>& passwordFileHashes, std::function<void(qint64)> progress,
    std::function<void(const QString&)> log,
    std::function<bool()> cancel, bool resume) {
  QFile input(inputPath);
  QFile output(outputPath);
  if (!input.open(QIODevice::ReadOnly)) fail("无法打开加密文件。");
  const ResumeSnapshot snapshot = resume ? prepareResume(inputPath, outputPath, false)
                                          : ResumeSnapshot{};
  if (!output.open(snapshot.valid ? QIODevice::ReadWrite
                                  : QIODevice::WriteOnly | QIODevice::Truncate))
    fail("无法创建输出文件。");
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
    if (!snapshot.valid && progress) progress(header.raw.size());
    const QByteArray passwordBytes = password.toUtf8();
    const QByteArray key = CryptoUtils::deriveKey(passwordBytes, header.salt, header.iterations,
                                                  header.keySizeBits / 8);
    if (cancel && cancel()) fail("任务已取消。");
    if (header.cryptoVersion >= 3) {
      if (header.algorithm == Algorithm::AesGcm) {
        if (!verifyHeaderMetadata(header, key)) fail("文件头完整性校验失败，密码错误或文件已被篡改。");
        decryptGcmV3(input, output, header, key, progress, log, cancel, snapshot);
      } else {
        const QByteArray material = CryptoUtils::deriveKey(passwordBytes, header.salt, header.iterations,
                                                            header.keySizeBits / 8 + 32);
        if (!verifyHeaderMetadata(header, material.mid(header.keySizeBits / 8)))
          fail("文件头完整性校验失败，密码错误或文件已被篡改。");
        decryptCbcV3(input, output, header, material.left(header.keySizeBits / 8),
                     material.mid(header.keySizeBits / 8), progress, log, cancel, snapshot);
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
    const bool canceled = cancel && cancel();
    if (canceled) output.flush();
    output.close();
    if (!canceled) QFile::remove(outputPath);
    throw;
  }
}
}
