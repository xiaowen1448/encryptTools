#include "CryptoUtils.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

namespace CryptoUtils {
QByteArray randomBytes(int size) {
  QByteArray result(size, '\0');
  if (size > 0 && RAND_bytes(reinterpret_cast<unsigned char*>(result.data()), size) != 1)
    result.clear();
  return result;
}

QByteArray deriveKey(QByteArrayView password, QByteArrayView salt, int iterations, int keyLength) {
  QByteArray result(keyLength, '\0');
  if (password.isEmpty() || salt.isEmpty() || iterations < 1 || keyLength <= 0)
    return {};
  if (PKCS5_PBKDF2_HMAC(password.constData(), static_cast<int>(password.size()),
                        reinterpret_cast<const unsigned char*>(salt.constData()),
                        static_cast<int>(salt.size()), iterations, EVP_sha256(), keyLength,
                        reinterpret_cast<unsigned char*>(result.data())) != 1)
    return {};
  return result;
}

QByteArray hmacSha256(QByteArrayView key, QByteArrayView data) {
  QByteArray result(SHA256_DIGEST_LENGTH, '\0');
  unsigned int length = 0;
  if (HMAC(EVP_sha256(), key.constData(), static_cast<int>(key.size()),
           reinterpret_cast<const unsigned char*>(data.constData()), data.size(),
           reinterpret_cast<unsigned char*>(result.data()), &length) == nullptr)
    return {};
  result.resize(static_cast<int>(length));
  return result;
}

bool constantTimeEquals(QByteArrayView a, QByteArrayView b) {
  if (a.size() != b.size())
    return false;
  return a.isEmpty() || CRYPTO_memcmp(a.constData(), b.constData(), static_cast<size_t>(a.size())) == 0;
}

static const EVP_CIPHER* gcmCipher(int keyLength) {
  switch (keyLength) {
    case 16: return EVP_aes_128_gcm();
    case 24: return EVP_aes_192_gcm();
    case 32: return EVP_aes_256_gcm();
    default: return nullptr;
  }
}

bool gcmEncrypt(QByteArrayView key, QByteArrayView nonce, QByteArrayView plaintext,
                QByteArrayView aad, QByteArray& ciphertext, QByteArray& tag) {
  const EVP_CIPHER* cipher = gcmCipher(static_cast<int>(key.size()));
  if (!cipher || nonce.size() != 12)
    return false;
  EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
  if (!ctx)
    return false;
  ciphertext.resize(plaintext.size() + 16);
  tag.resize(16);
  int length = 0;
  bool ok = EVP_EncryptInit_ex(ctx, cipher, nullptr, nullptr, nullptr) == 1;
  if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1;
  if (ok) ok = EVP_EncryptInit_ex(ctx, nullptr, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(nonce.constData())) == 1;
  if (ok && !aad.isEmpty())
    ok = EVP_EncryptUpdate(ctx, nullptr, &length,
        reinterpret_cast<const unsigned char*>(aad.constData()), static_cast<int>(aad.size())) == 1;
  if (ok && !plaintext.isEmpty())
    ok = EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char*>(ciphertext.data()), &length,
        reinterpret_cast<const unsigned char*>(plaintext.constData()), static_cast<int>(plaintext.size())) == 1;
  int finalLength = 0;
  if (ok) ok = EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(ciphertext.data()) + length, &finalLength) == 1;
  if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16,
      reinterpret_cast<unsigned char*>(tag.data())) == 1;
  EVP_CIPHER_CTX_free(ctx);
  if (!ok) {
    ciphertext.clear();
    tag.clear();
    return false;
  }
  ciphertext.resize(length + finalLength);
  return true;
}

bool gcmDecrypt(QByteArrayView key, QByteArrayView nonce, QByteArrayView ciphertext,
                QByteArrayView tag, QByteArrayView aad, QByteArray& plaintext) {
  const EVP_CIPHER* cipher = gcmCipher(static_cast<int>(key.size()));
  if (!cipher || nonce.size() != 12 || tag.size() != 16)
    return false;
  EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
  if (!ctx)
    return false;
  plaintext.resize(ciphertext.size() + 16);
  int length = 0;
  bool ok = EVP_DecryptInit_ex(ctx, cipher, nullptr, nullptr, nullptr) == 1;
  if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1;
  if (ok) ok = EVP_DecryptInit_ex(ctx, nullptr, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(nonce.constData())) == 1;
  if (ok && !aad.isEmpty())
    ok = EVP_DecryptUpdate(ctx, nullptr, &length,
        reinterpret_cast<const unsigned char*>(aad.constData()), static_cast<int>(aad.size())) == 1;
  if (ok && !ciphertext.isEmpty())
    ok = EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(plaintext.data()), &length,
        reinterpret_cast<const unsigned char*>(ciphertext.constData()), static_cast<int>(ciphertext.size())) == 1;
  if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16,
      const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(tag.constData()))) == 1;
  int finalLength = 0;
  if (ok) ok = EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(plaintext.data()) + length, &finalLength) == 1;
  EVP_CIPHER_CTX_free(ctx);
  if (!ok) {
    plaintext.clear();
    return false;
  }
  plaintext.resize(length + finalLength);
  return true;
}

static const EVP_CIPHER* cbcCipher(int keyLength) {
  switch (keyLength) {
    case 16: return EVP_aes_128_cbc();
    case 24: return EVP_aes_192_cbc();
    case 32: return EVP_aes_256_cbc();
    default: return nullptr;
  }
}

QByteArray cbcEncrypt(QByteArrayView key, QByteArrayView iv, QByteArrayView plaintext,
                      const std::function<void(int)>& progress) {
  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher || iv.size() != 16)
    return {};
  EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
  if (!ctx)
    return {};
  QByteArray result(plaintext.size() + 32, '\0');
  int length = 0;
  auto report = [&progress](int percent) {
    if (progress) progress(qBound(0, percent, 100));
  };
  report(0);
  bool ok = EVP_EncryptInit_ex(ctx, cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(iv.constData())) == 1;
  constexpr int chunkSize = 1024 * 1024;
  for (int offset = 0; ok && offset < plaintext.size(); offset += chunkSize) {
    const int chunk = qMin(chunkSize, plaintext.size() - offset);
    int outputLength = 0;
    ok = EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char*>(result.data()) + length,
        &outputLength, reinterpret_cast<const unsigned char*>(plaintext.constData()) + offset,
        chunk) == 1;
    length += outputLength;
    report((offset + chunk) * 100 / plaintext.size());
  }
  int finalLength = 0;
  if (ok) ok = EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(result.data()) + length, &finalLength) == 1;
  EVP_CIPHER_CTX_free(ctx);
  if (!ok) return {};
  result.resize(length + finalLength);
  report(100);
  return result;
}

QByteArray cbcDecrypt(QByteArrayView key, QByteArrayView iv, QByteArrayView ciphertext,
                      const std::function<void(int)>& progress) {
  const EVP_CIPHER* cipher = cbcCipher(static_cast<int>(key.size()));
  if (!cipher || iv.size() != 16 || ciphertext.isEmpty() || ciphertext.size() % 16 != 0)
    return {};
  EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
  if (!ctx)
    return {};
  QByteArray result(ciphertext.size() + 32, '\0');
  int length = 0;
  auto report = [&progress](int percent) {
    if (progress) progress(qBound(0, percent, 100));
  };
  report(0);
  bool ok = EVP_DecryptInit_ex(ctx, cipher, nullptr,
      reinterpret_cast<const unsigned char*>(key.constData()),
      reinterpret_cast<const unsigned char*>(iv.constData())) == 1;
  constexpr int chunkSize = 1024 * 1024;
  for (int offset = 0; ok && offset < ciphertext.size(); offset += chunkSize) {
    const int chunk = qMin(chunkSize, ciphertext.size() - offset);
    int outputLength = 0;
    ok = EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(result.data()) + length,
        &outputLength, reinterpret_cast<const unsigned char*>(ciphertext.constData()) + offset,
        chunk) == 1;
    length += outputLength;
    report((offset + chunk) * 100 / ciphertext.size());
  }
  int finalLength = 0;
  if (ok) ok = EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(result.data()) + length, &finalLength) == 1;
  EVP_CIPHER_CTX_free(ctx);
  if (!ok) return {};
  result.resize(length + finalLength);
  report(100);
  return result;
}
}
