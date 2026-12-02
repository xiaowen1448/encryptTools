#pragma once

#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace ImageEffects {
enum class Mode { Mosaic = 0, Permutation = 1, XorStream = 2, BlockShuffle = 3, ArnoldCat = 4 };

struct Options {
  int version = 1;
  Mode mode = Mode::Permutation;
  int blockSize = 16;
  int iterations = 600000;
  QByteArray salt;
  QString passwordFileName;
  bool pixelationEnabled = false;
  bool iconOverlayEnabled = false;
  int overlayOpacityPercent = 80;
  int iconOverlayBlockSizeHint = 32;
  QByteArray iconOverlayBlocksEncrypted;
  int iconOverlayBlockSize = 0;
  bool iconRandomize = false;
  int pixelXorVersion = 2;

  QJsonObject toJson() const;
  static Options fromJson(const QJsonObject& object);
};

QImage loadImage(const QString& path);
bool savePng(const QImage& image, const QString& path);
QImage applyPixelEffect(const QImage& source, const Options& options, const QString& password, bool encrypt);
void applyIconOverlay(QImage& target, Options& options, const QStringList& iconPaths, const QString& password);
QImage decryptPipeline(const QImage& encryptedImage, const Options& options, const QString& password);
}
