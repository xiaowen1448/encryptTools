#include "ImageEffects.h"
#include "CryptoUtils.h"

#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace ImageEffects {
namespace {
void fail(const QString& message) { throw std::runtime_error(message.toUtf8().constData()); }

QByteArray decodeSalt(const QByteArray& saltBase64) {
  QByteArray salt = QByteArray::fromBase64(saltBase64);
  if (salt.size() < 8) salt = "IconOverlayBlocks";
  return salt;
}

class LegacyRandom {
public:
  explicit LegacyRandom(qint32 seed) {
    constexpr qint32 MBIG = 2147483647;
    constexpr qint32 MSEED = 161803398;
    qint32 subtraction = seed == std::numeric_limits<qint32>::min() ? MBIG : std::abs(seed);
    qint32 mj = MSEED - subtraction;
    seedArray_[55] = mj;
    qint32 mk = 1;
    for (int i = 1; i < 55; ++i) {
      int ii = (21 * i) % 55;
      seedArray_[ii] = mk;
      mk = mj - mk;
      if (mk < 0) mk += MBIG;
      mj = seedArray_[ii];
    }
    for (int k = 1; k < 5; ++k) {
      for (int i = 1; i < 56; ++i) {
        seedArray_[i] -= seedArray_[1 + (i + 30) % 55];
        if (seedArray_[i] < 0) seedArray_[i] += MBIG;
      }
    }
    inext_ = 0;
    inextp_ = 21;
  }

  int next(int maxValue) {
    constexpr double MBIG = 2147483647.0;
    return static_cast<int>(internalSample() * (1.0 / MBIG) * maxValue);
  }

  double nextDouble() { return internalSample() * (1.0 / 2147483647.0); }

private:
  qint32 internalSample() {
    constexpr qint32 MBIG = 2147483647;
    if (++inext_ >= 56) inext_ = 1;
    if (++inextp_ >= 56) inextp_ = 1;
    qint32 value = seedArray_[inext_] - seedArray_[inextp_];
    if (value == MBIG) --value;
    if (value < 0) value += MBIG;
    seedArray_[inext_] = value;
    return value;
  }

  qint32 seedArray_[56]{};
  int inext_ = 0;
  int inextp_ = 21;
};

QImage normalize(const QImage& source) {
  QImage image = source.convertToFormat(QImage::Format_ARGB32);
  if (image.isNull()) fail("图片格式转换失败。");
  return image;
}

void copyToBgra(const QImage& image, QByteArray& buffer) {
  const int stride = image.bytesPerLine();
  buffer.resize(stride * image.height());
  for (int y = 0; y < image.height(); ++y) {
    const auto* line = reinterpret_cast<const unsigned char*>(image.constScanLine(y));
    std::memcpy(buffer.data() + y * stride, line, static_cast<size_t>(image.width() * 4));
  }
}

void copyFromBgra(const QByteArray& buffer, QImage& image) {
  const int stride = image.bytesPerLine();
  for (int y = 0; y < image.height(); ++y)
    std::memcpy(image.scanLine(y), buffer.constData() + y * stride, static_cast<size_t>(image.width() * 4));
}

QImage mosaic(QImage image, int block) {
  if (block < 1) block = 1;
  for (int y = 0; y < image.height(); y += block) {
    for (int x = 0; x < image.width(); x += block) {
      quint64 r = 0, g = 0, b = 0, n = 0;
      for (int dy = 0; dy < block && y + dy < image.height(); ++dy)
        for (int dx = 0; dx < block && x + dx < image.width(); ++dx) {
          QColor c = image.pixelColor(x + dx, y + dy);
          r += c.red(); g += c.green(); b += c.blue(); ++n;
        }
      if (n == 0) continue;
      QColor avg(static_cast<int>(r / n), static_cast<int>(g / n), static_cast<int>(b / n), 255);
      for (int dy = 0; dy < block && y + dy < image.height(); ++dy)
        for (int dx = 0; dx < block && x + dx < image.width(); ++dx)
          image.setPixelColor(x + dx, y + dy, avg);
    }
  }
  return image;
}

QImage permutePixels(QImage image, qint32 seed, bool encrypt) {
  const int w = image.width(), h = image.height();
  QByteArray input, output;
  copyToBgra(image, input);
  output.resize(input.size());
  const int stride = image.bytesPerLine();
  std::vector<int> perm(static_cast<size_t>(w * h));
  for (size_t i = 0; i < perm.size(); ++i) perm[i] = static_cast<int>(i);
  LegacyRandom random(seed);
  for (int i = static_cast<int>(perm.size()) - 1; i > 0; --i) {
    int j = random.next(i + 1);
    std::swap(perm[static_cast<size_t>(i)], perm[static_cast<size_t>(j)]);
  }
  if (!encrypt) {
    std::vector<int> inverse(perm.size());
    for (size_t i = 0; i < perm.size(); ++i) inverse[static_cast<size_t>(perm[i])] = static_cast<int>(i);
    perm.swap(inverse);
  }
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      int source = perm[static_cast<size_t>(y * w + x)];
      std::memcpy(output.data() + y * stride + x * 4,
                  input.constData() + (source / w) * stride + (source % w) * 4, 4);
    }
  copyFromBgra(output, image);
  return image;
}

QImage xorPixels(QImage image, const QByteArray& key, int version) {
  QByteArray buffer;
  copyToBgra(image, buffer);
  quint64 counter = 0;
  if (version >= 2) {
    QByteArray block;
    int position = 0;
    for (int y = 0; y < image.height(); ++y)
      for (int x = 0; x < image.width(); ++x)
        for (int channel = 0; channel < 3; ++channel) {
          if (position >= block.size()) {
            QByteArray counterBytes(8, '\0');
            for (int i = 0; i < 8; ++i) counterBytes[i] = static_cast<char>((counter >> (i * 8)) & 0xFF);
            ++counter;
            block = CryptoUtils::hmacSha256(key, counterBytes);
            position = 0;
          }
          int offset = y * image.bytesPerLine() + x * 4 + channel;
          buffer[offset] = static_cast<char>(static_cast<unsigned char>(buffer[offset]) ^
                                               static_cast<unsigned char>(block[position++]));
        }
  } else {
    int offset = 0;
    while (offset < buffer.size()) {
      QByteArray counterBytes(8, '\0');
      for (int i = 0; i < 8; ++i) counterBytes[i] = static_cast<char>((counter >> (i * 8)) & 0xFF);
      ++counter;
      const QByteArray mac = CryptoUtils::hmacSha256(key, counterBytes);
      const int count = std::min(mac.size(), buffer.size() - offset);
      for (int i = 0; i < count; ++i)
        buffer[offset + i] = static_cast<char>(static_cast<unsigned char>(buffer[offset + i]) ^
                                                 static_cast<unsigned char>(mac[i]));
      offset += count;
    }
  }
  copyFromBgra(buffer, image);
  return image;
}

QImage shuffleBlocks(QImage image, int block, qint32 seed, bool encrypt) {
  if (block < 1) block = 1;
  const int w = image.width(), h = image.height();
  const int bx = (w + block - 1) / block;
  const int by = (h + block - 1) / block;
  const int count = bx * by;
  std::vector<int> permutation(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) permutation[static_cast<size_t>(i)] = i;
  QHash<QPair<int, int>, QList<int>> groups;
  for (int index = 0; index < count; ++index) {
    int x0 = (index % bx) * block;
    int y0 = (index / bx) * block;
    groups[{std::min(block, w - x0), std::min(block, h - y0)}].append(index);
  }
  for (auto it = groups.begin(); it != groups.end(); ++it) {
    QList<int> indices = it.value();
    if (indices.size() <= 1) continue;
    quint32 subSeed = static_cast<quint32>(seed) ^
                      (static_cast<quint32>(it.key().first) * 73856093U) ^
                      (static_cast<quint32>(it.key().second) * 19349663U);
    LegacyRandom random(static_cast<qint32>(subSeed));
    QList<int> shuffled = indices;
    for (int i = shuffled.size() - 1; i > 0; --i) {
      int j = random.next(i + 1);
      std::swap(shuffled[i], shuffled[j]);
    }
    for (int i = 0; i < indices.size(); ++i)
      permutation[static_cast<size_t>(indices[i])] = shuffled[i];
  }
  if (!encrypt) {
    std::vector<int> inverse(permutation.size());
    for (size_t i = 0; i < permutation.size(); ++i)
      inverse[static_cast<size_t>(permutation[i])] = static_cast<int>(i);
    permutation.swap(inverse);
  }
  QByteArray input, output;
  copyToBgra(image, input);
  output.resize(input.size());
  const int stride = image.bytesPerLine();
  for (int yb = 0; yb < by; ++yb)
    for (int xb = 0; xb < bx; ++xb) {
      int index = yb * bx + xb;
      int source = permutation[static_cast<size_t>(index)];
      int sx0 = (source % bx) * block;
      int sy0 = (source / bx) * block;
      int x0 = xb * block;
      int y0 = yb * block;
      int bw = std::min(block, w - x0);
      int bh = std::min(block, h - y0);
      for (int dy = 0; dy < bh; ++dy)
        std::memcpy(output.data() + (y0 + dy) * stride + x0 * 4,
                    input.constData() + (sy0 + dy) * stride + sx0 * 4,
                    static_cast<size_t>(bw * 4));
    }
  copyFromBgra(output, image);
  return image;
}

QImage arnoldScramble(QImage image, bool encrypt, int iterations) {
  const int n = image.width();
  if (n != image.height()) fail("Arnold 仅支持正方形图片。");
  QImage output = image;
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      int nx = x, ny = y;
      for (int k = 0; k < iterations; ++k) {
        if (encrypt) {
          int tx = (nx + ny) % n;
          int ty = (nx + 2 * ny) % n;
          nx = tx; ny = ty;
        } else {
          int tx = (2 * nx - ny + n * 2) % n;
          int ty = (-nx + ny + n * 2) % n;
          nx = tx; ny = ty;
        }
      }
      output.setPixel(nx, ny, image.pixel(x, y));
    }
  return output;
}

QImage transformIcon(const QImage& icon, int width, int height, double angle) {
  QImage scaled = icon.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  if (angle == 0.0) return scaled;
  QTransform transform;
  transform.rotate(angle);
  return scaled.transformed(transform, Qt::SmoothTransformation);
}

void blendPixel(QImage& target, int x, int y, const QColor& source, float alpha) {
  QColor destination = target.pixelColor(x, y);
  float sourceAlpha = (source.alpha() / 255.0f) * alpha;
  float inverse = 1.0f - sourceAlpha;
  target.setPixelColor(x, y, QColor(
    static_cast<int>(std::clamp(destination.red() * inverse + source.red() * sourceAlpha, 0.0f, 255.0f)),
    static_cast<int>(std::clamp(destination.green() * inverse + source.green() * sourceAlpha, 0.0f, 255.0f)),
    static_cast<int>(std::clamp(destination.blue() * inverse + source.blue() * sourceAlpha, 0.0f, 255.0f)),
    static_cast<int>(std::clamp(destination.alpha() * inverse + source.alpha() * sourceAlpha, 0.0f, 255.0f))));
}

QJsonObject toJson(const Options& options) {
  QJsonObject object;
  object["Version"] = options.version;
  object["Mode"] = static_cast<int>(options.mode);
  object["BlockSize"] = options.blockSize;
  object["Iterations"] = options.iterations;
  object["SaltBase64"] = QString::fromLatin1(options.salt.toBase64());
  object["PasswordFileName"] = options.passwordFileName;
  object["PixelationEnabled"] = options.pixelationEnabled;
  object["IconOverlayEnabled"] = options.iconOverlayEnabled;
  object["OverlayOpacityPercent"] = options.overlayOpacityPercent;
  object["IconOverlayBlockSizeHint"] = options.iconOverlayBlockSizeHint;
  object["IconOverlayBlocksEncryptedBase64"] = QString::fromLatin1(options.iconOverlayBlocksEncrypted.toBase64());
  object["IconOverlayBlockSize"] = options.iconOverlayBlockSize;
  object["IconRandomize"] = options.iconRandomize;
  object["PixelXorVersion"] = options.pixelXorVersion;
  return object;
}

Options fromJson(const QJsonObject& object) {
  Options options;
  options.version = object["Version"].toInt(1);
  options.mode = static_cast<Mode>(object["Mode"].toInt(1));
  options.blockSize = object["BlockSize"].toInt(16);
  options.iterations = object["Iterations"].toInt(600000);
  options.salt = QByteArray::fromBase64(object["SaltBase64"].toString().toLatin1());
  options.passwordFileName = object["PasswordFileName"].toString();
  options.pixelationEnabled = object["PixelationEnabled"].toBool(false);
  options.iconOverlayEnabled = object["IconOverlayEnabled"].toBool(false);
  options.overlayOpacityPercent = object["OverlayOpacityPercent"].toInt(80);
  options.iconOverlayBlockSizeHint = object["IconOverlayBlockSizeHint"].toInt(32);
  options.iconOverlayBlocksEncrypted = QByteArray::fromBase64(object["IconOverlayBlocksEncryptedBase64"].toString().toLatin1());
  options.iconOverlayBlockSize = object["IconOverlayBlockSize"].toInt(0);
  options.iconRandomize = object["IconRandomize"].toBool(false);
  options.pixelXorVersion = object["PixelXorVersion"].toInt(2);
  return options;
}
}

QImage loadImage(const QString& path) {
  QImage image(path);
  if (image.isNull()) fail("无法解码图片。");
  return normalize(image);
}

bool savePng(const QImage& image, const QString& path) {
  return normalize(image).save(path, "PNG");
}

QImage applyPixelEffect(const QImage& source, const Options& options, const QString& password, bool encrypt) {
  QImage image = normalize(source);
  if (!options.pixelationEnabled) return image;
  switch (options.mode) {
    case Mode::Mosaic:
      return mosaic(std::move(image), options.blockSize);
    case Mode::Permutation: {
      if (password.isEmpty()) fail("缺少密码。");
      QByteArray key = CryptoUtils::deriveKey(password.toUtf8(), options.salt, options.iterations, 32);
      // SHA256(key) is required for seed compatibility.
      QByteArray hash = QCryptographicHash::hash(key, QCryptographicHash::Sha256);
      qint32 seed = static_cast<qint32>(static_cast<quint32>(static_cast<unsigned char>(hash[0])) |
                                       (static_cast<quint32>(static_cast<unsigned char>(hash[1])) << 8) |
                                       (static_cast<quint32>(static_cast<unsigned char>(hash[2])) << 16) |
                                       (static_cast<quint32>(static_cast<unsigned char>(hash[3])) << 24));
      return permutePixels(std::move(image), seed, encrypt);
    }
    case Mode::XorStream: {
      if (password.isEmpty()) fail("缺少密码。");
      QByteArray key = CryptoUtils::deriveKey(password.toUtf8(), options.salt, options.iterations, 32);
      return xorPixels(std::move(image), key, options.pixelXorVersion >= 2 ? 2 : 1);
    }
    case Mode::BlockShuffle: {
      if (password.isEmpty()) fail("缺少密码。");
      QByteArray key = CryptoUtils::deriveKey(password.toUtf8(), options.salt, options.iterations, 32);
      QByteArray hash = QCryptographicHash::hash(key, QCryptographicHash::Sha256);
      qint32 seed = static_cast<qint32>(static_cast<quint32>(static_cast<unsigned char>(hash[0])) |
                                       (static_cast<quint32>(static_cast<unsigned char>(hash[1])) << 8) |
                                       (static_cast<quint32>(static_cast<unsigned char>(hash[2])) << 16) |
                                       (static_cast<quint32>(static_cast<unsigned char>(hash[3])) << 24));
      return shuffleBlocks(std::move(image), options.blockSize, seed, encrypt);
    }
    case Mode::ArnoldCat:
      if (password.isEmpty()) fail("缺少密码。");
      return arnoldScramble(std::move(image), encrypt, 10);
  }
  return image;
}

static QByteArray encryptBlockData(const QString& password, const QByteArray& saltBase64, const QByteArray& data) {
  if (password.isEmpty() || data.isEmpty()) return {};
  QByteArray key = CryptoUtils::deriveKey(password.toUtf8(), decodeSalt(saltBase64), 10000, 32);
  QByteArray iv = CryptoUtils::randomBytes(16);
  QByteArray encrypted = CryptoUtils::cbcEncrypt(key, iv, data);
  return iv + encrypted;
}

static QByteArray decryptBlockData(const QString& password, const QByteArray& saltBase64, const QByteArray& data) {
  if (password.isEmpty() || data.size() < 16) return {};
  QByteArray key = CryptoUtils::deriveKey(password.toUtf8(), decodeSalt(saltBase64), 10000, 32);
  return CryptoUtils::cbcDecrypt(key, data.left(16), data.mid(16));
}

void applyIconOverlay(QImage& target, Options& options, const QStringList& iconPaths, const QString& password) {
  if (target.isNull() || !options.iconOverlayEnabled) return;
  QList<QImage> icons;
  for (const QString& path : iconPaths) {
    QImage icon(path);
    if (!icon.isNull()) icons.append(icon.convertToFormat(QImage::Format_ARGB32));
  }
  if (icons.isEmpty()) return;
  target = normalize(target);
  const int w = target.width(), h = target.height();
  int block = std::max(4, options.iconOverlayBlockSizeHint);
  block = ((block + 3) / 4) * 4;
  block = std::min(block, std::min(w, h));
  const int bx = (w + block - 1) / block;
  const int by = (h + block - 1) / block;
  QByteArray originalBlocks;
  for (int index = 0; index < bx * by; ++index) {
    int x0 = (index % bx) * block;
    int y0 = (index / bx) * block;
    int bw = std::min(block, w - x0);
    int bh = std::min(block, h - y0);
    for (int y = 0; y < bh; ++y)
      for (int x = 0; x < bw; ++x) {
        QColor color = target.pixelColor(x0 + x, y0 + y);
        originalBlocks.append(static_cast<char>(color.blue()));
        originalBlocks.append(static_cast<char>(color.green()));
        originalBlocks.append(static_cast<char>(color.red()));
        originalBlocks.append(static_cast<char>(color.alpha()));
      }
  }
  const float alpha = std::clamp(options.overlayOpacityPercent / 100.0f, 0.01f, 1.0f);
  const qint32 seed = static_cast<qint32>(static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) * 397U) ^
                      static_cast<qint32>(static_cast<quint32>(w) ^ (static_cast<quint32>(h) << 16));
  LegacyRandom random(seed);
  for (int index = 0; index < bx * by; ++index) {
    int x0 = (index % bx) * block;
    int y0 = (index / bx) * block;
    int bw = std::min(block, w - x0);
    int bh = std::min(block, h - y0);
    const QImage& icon = icons.at(random.next(icons.size()));
    if (options.iconRandomize) {
      double angle = random.nextDouble() * 360.0;
      double offsetX = (random.nextDouble() - 0.5) * block * 0.6;
      double offsetY = (random.nextDouble() - 0.5) * block * 0.6;
      double scale = 0.8 + random.nextDouble() * 0.6;
      int dw = std::max(1, static_cast<int>(bw * scale));
      int dh = std::max(1, static_cast<int>(bh * scale));
      QImage transformed = transformIcon(icon, dw, dh, angle);
      int sx = x0 + bw / 2 + static_cast<int>(offsetX) - transformed.width() / 2;
      int sy = y0 + bh / 2 + static_cast<int>(offsetY) - transformed.height() / 2;
      for (int y = 0; y < transformed.height(); ++y)
        for (int x = 0; x < transformed.width(); ++x) {
          int px = sx + x, py = sy + y;
          if (px < 0 || px >= w || py < 0 || py >= h) continue;
          QColor color = transformed.pixelColor(x, y);
          if (color.alpha() == 0) continue;
          blendPixel(target, px, py, color, alpha);
        }
    } else {
      QImage scaled = icon.scaled(bw, bh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
      for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x)
          blendPixel(target, x0 + x, y0 + y, scaled.pixelColor(x, y), alpha);
    }
  }
  if (!originalBlocks.isEmpty() && !password.isEmpty()) {
    options.iconOverlayBlocksEncrypted = encryptBlockData(password, options.salt.toBase64(), originalBlocks);
    options.iconOverlayBlockSize = block;
  }
}

QImage decryptPipeline(const QImage& encryptedImage, const Options& options, const QString& password) {
  QImage work = normalize(encryptedImage);
  if (!options.iconOverlayBlocksEncrypted.isEmpty() && options.iconOverlayBlockSize >= 4) {
    QByteArray data = decryptBlockData(password, options.salt.toBase64(), options.iconOverlayBlocksEncrypted);
    int block = options.iconOverlayBlockSize;
    int bx = (work.width() + block - 1) / block;
    int by = (work.height() + block - 1) / block;
    int offset = 0;
    for (int index = 0; index < bx * by && offset < data.size(); ++index) {
      int x0 = (index % bx) * block;
      int y0 = (index / bx) * block;
      int bw = std::min(block, work.width() - x0);
      int bh = std::min(block, work.height() - y0);
      int need = bw * bh * 4;
      if (offset + need > data.size()) break;
      for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x) {
          int p = offset + (y * bw + x) * 4;
          work.setPixelColor(x0 + x, y0 + y, QColor(
            static_cast<unsigned char>(data[p + 2]), static_cast<unsigned char>(data[p + 1]),
            static_cast<unsigned char>(data[p]), static_cast<unsigned char>(data[p + 3])));
        }
      offset += need;
    }
  }
  return ImageEffects::applyPixelEffect(work, options, password, false);
}

QJsonObject Options::toJson() const { return ImageEffects::toJson(*this); }
Options Options::fromJson(const QJsonObject& object) { return ImageEffects::fromJson(object); }
}
