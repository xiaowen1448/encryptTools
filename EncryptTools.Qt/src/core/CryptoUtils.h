#pragma once

#include <QByteArray>
#include <QByteArrayView>

#include <functional>

namespace CryptoUtils {
QByteArray randomBytes(int size);
QByteArray deriveKey(QByteArrayView password, QByteArrayView salt, int iterations, int keyLength);
QByteArray hmacSha256(QByteArrayView key, QByteArrayView data);
bool constantTimeEquals(QByteArrayView a, QByteArrayView b);
bool gcmEncrypt(QByteArrayView key, QByteArrayView nonce, QByteArrayView plaintext,
                QByteArrayView aad, QByteArray& ciphertext, QByteArray& tag);
bool gcmDecrypt(QByteArrayView key, QByteArrayView nonce, QByteArrayView ciphertext,
                QByteArrayView tag, QByteArrayView aad, QByteArray& plaintext);
QByteArray cbcEncrypt(QByteArrayView key, QByteArrayView iv, QByteArrayView plaintext,
                      const std::function<void(int)>& progress = {});
QByteArray cbcDecrypt(QByteArrayView key, QByteArrayView iv, QByteArrayView ciphertext,
                      const std::function<void(int)>& progress = {});
}
