#include <QCoreApplication>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QImageWriter>
#include <QTemporaryDir>

#include <iostream>
#include <vector>

#include "core/ImageEffects.h"

static bool equalImages(const QImage& a, const QImage& b) {
  if (a.size() != b.size() || a.format() != b.format()) return false;
  for (int y = 0; y < a.height(); ++y)
    for (int x = 0; x < a.width(); ++x)
      if (a.pixel(x, y) != b.pixel(x, y)) return false;
  return true;
}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  const QString root = "/tmp/encrypttools-image-vectors";
  QTemporaryDir generatedDirectory;
  if (!generatedDirectory.isValid()) throw std::runtime_error("cannot create test directory");
  try {
    if (QFile::exists(root + "/source.png")) {
      QImage source = ImageEffects::loadImage(root + "/source.png");
      QImage encrypted = ImageEffects::loadImage(root + "/encrypted.png");
      QFile metaFile(root + "/encrypted.png.encmeta.json");
      if (!metaFile.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read metadata");
      auto options = ImageEffects::Options::fromJson(QJsonDocument::fromJson(metaFile.readAll()).object());
      QImage decrypted = ImageEffects::decryptPipeline(encrypted, options, "test-password");
      if (!equalImages(source, decrypted)) throw std::runtime_error("legacy image vector decrypt mismatch");
    }

    QImage source(47, 47, QImage::Format_ARGB32);
    for (int y = 0; y < source.height(); ++y)
      for (int x = 0; x < source.width(); ++x)
        source.setPixelColor(x, y, QColor((x * 37 + y * 11) % 256,
                                          (x * 7 + y * 29) % 256,
                                          (x * 19 + y * 17) % 256,
                                          (x * 13 + y * 23) % 256));
    QImage icon(19, 13, QImage::Format_ARGB32);
    icon.fill(QColor(240, 30, 80, 180));
    const QString iconPath = generatedDirectory.filePath("icon.png");
    if (!icon.save(iconPath)) throw std::runtime_error("cannot save test icon");

    QImage densitySource(64, 64, QImage::Format_ARGB32);
    densitySource.fill(Qt::white);
    QImage densityIcon(8, 8, QImage::Format_ARGB32);
    densityIcon.fill(QColor(240, 30, 80, 255));
    const QString densityIconPath = generatedDirectory.filePath("density-icon.png");
    if (!densityIcon.save(densityIconPath))
      throw std::runtime_error("cannot save density test icon");
    ImageEffects::Options densityOptions;
    densityOptions.iconOverlayEnabled = true;
    densityOptions.iconRandomize = true;
    densityOptions.overlayOpacityPercent = 100;
    densityOptions.iconOverlayBlockSizeHint = 8;
    QImage densityEncrypted = densitySource;
    ImageEffects::applyIconOverlay(densityEncrypted, densityOptions, {densityIconPath}, "");
    int densityCoveredPixels = 0;
    for (int y = 0; y < densityEncrypted.height(); ++y) {
      for (int x = 0; x < densityEncrypted.width(); ++x) {
        const QColor color = densityEncrypted.pixelColor(x, y);
        if (color.red() > 200 && color.green() < 60 && color.blue() < 100)
          ++densityCoveredPixels;
      }
    }
    if (densityCoveredPixels * 100 < densityEncrypted.width() * densityEncrypted.height() * 80)
      throw std::runtime_error("randomized icon overlay coverage is too sparse");

    auto options = ImageEffects::Options::fromJson(ImageEffects::Options().toJson());
    options.salt = "image-overlay-test-salt";
    options.pixelationEnabled = true;
    options.iconOverlayEnabled = true;
    options.iconRandomize = true;
    options.overlayOpacityPercent = 80;
    options.iconOverlayBlockSizeHint = 12;
    options.iterations = 10000;
    auto legacyOptions = options;
    legacyOptions.mode = ImageEffects::Mode::Permutation;
    QImage legacyEncrypted = ImageEffects::applyPixelEffect(
        source, legacyOptions, "test-password", true);
    ImageEffects::applyIconOverlay(legacyEncrypted, legacyOptions, {iconPath}, "test-password");
    if (!equalImages(source, ImageEffects::decryptPipeline(
            legacyEncrypted, legacyOptions, "test-password")))
      throw std::runtime_error("legacy icon overlay round-trip mismatch");

    QImage compressibleSource(128, 128, QImage::Format_ARGB32);
    for (int y = 0; y < compressibleSource.height(); ++y)
      for (int x = 0; x < compressibleSource.width(); ++x)
        compressibleSource.setPixelColor(x, y, QColor(x * 2, y * 2, x + y, 255));
    auto sizeOptions = options;
    sizeOptions.mode = ImageEffects::Mode::Permutation;
    QImage sizeEncrypted = ImageEffects::applyPixelEffect(
        compressibleSource, sizeOptions, "test-password", true);
    ImageEffects::applyIconOverlay(sizeEncrypted, sizeOptions, {iconPath}, "test-password",
                                   compressibleSource);
    if (!sizeOptions.iconOverlayStoresSource ||
        sizeOptions.iconOverlayBlocksEncrypted.size() >=
            compressibleSource.width() * compressibleSource.height() * 4)
      throw std::runtime_error("source-backed overlay metadata should be compressed");
    if (!equalImages(compressibleSource, ImageEffects::decryptPipeline(
            sizeEncrypted, sizeOptions, "test-password")))
      throw std::runtime_error("compressed source-backed overlay round-trip mismatch");

    std::vector<int> progressValues;
    int lastProgress = -1;
    auto trackProgress = [&](int percent) {
      if (percent < lastProgress || percent > 100)
        throw std::runtime_error("image progress must be monotonic and bounded");
      if (percent > lastProgress) progressValues.push_back(percent);
      lastProgress = percent;
    };
    QImage progressEncrypted = ImageEffects::applyPixelEffect(
        source, options, "test-password", true, trackProgress);
    if (progressValues.size() < 3 || lastProgress != 100)
      throw std::runtime_error("encryption should report intermediate progress");
    progressValues.clear();
    lastProgress = -1;
    QImage progressDecrypted = ImageEffects::decryptPipeline(
        progressEncrypted, options, "test-password", trackProgress);
    if (progressValues.size() < 3 || lastProgress != 100 ||
        !equalImages(source, progressDecrypted))
      throw std::runtime_error("decryption should report intermediate progress");

    auto overlayProgressOptions = options;
    QImage overlayProgressImage = source;
    std::vector<int> overlayProgressValues;
    int overlayPreviewCount = 0;
    int overlayLastProgress = -1;
    ImageEffects::applyIconOverlay(overlayProgressImage, overlayProgressOptions, {iconPath},
        "test-password", source, [&](int percent) {
      if (percent < overlayLastProgress || percent > 100)
        throw std::runtime_error("overlay progress must be monotonic and bounded");
      if (percent > overlayLastProgress) overlayProgressValues.push_back(percent);
      overlayLastProgress = percent;
    }, [&](const QImage&) {
      ++overlayPreviewCount;
    });
    bool hasLateIntermediateProgress = false;
    for (int percent : overlayProgressValues)
      if (percent > 90 && percent < 100) hasLateIntermediateProgress = true;
    if (!hasLateIntermediateProgress || overlayPreviewCount < 2 || overlayLastProgress != 100 ||
        !equalImages(source, ImageEffects::decryptPipeline(
            overlayProgressImage, overlayProgressOptions, "test-password")))
      throw std::runtime_error("overlay final encryption should report late progress");

    QImage tinyImage(2, 2, QImage::Format_ARGB32);
    tinyImage.fill(Qt::white);
    QJsonObject largeMetadata = options.toJson();
    largeMetadata["Padding"] = QString(4 * 1024 * 1024, 'x');
    const QString largeMetadataPath = generatedDirectory.filePath("large-metadata.png");
    QImageWriter metadataWriter(largeMetadataPath, "PNG");
    metadataWriter.setText("encrypttools.encmeta",
                           QString::fromUtf8(QJsonDocument(largeMetadata).toJson()));
    if (!metadataWriter.write(tinyImage)) throw std::runtime_error("cannot write large metadata");
    if (!ImageEffects::readEmbeddedOptions(largeMetadataPath))
      throw std::runtime_error("large PNG text metadata should be readable");

    for (auto mode : {ImageEffects::Mode::Permutation, ImageEffects::Mode::XorStream,
                      ImageEffects::Mode::IconOverlay,
                      ImageEffects::Mode::BlockShuffle, ImageEffects::Mode::ArnoldCat}) {
      options.mode = mode;
      QImage encrypted = ImageEffects::applyPixelEffect(source, options, "test-password", true);
      ImageEffects::applyIconOverlay(encrypted, options, {iconPath}, "test-password", source);
      auto restoredOptions = ImageEffects::Options::fromJson(options.toJson());
      const QString encryptedPath = generatedDirectory.filePath("encrypted.png");
      const QString metaPath = encryptedPath + ".encmeta.json";
      if (!ImageEffects::savePng(encrypted, encryptedPath, restoredOptions))
        throw std::runtime_error("cannot save encrypted test image");
      auto embeddedOptions = ImageEffects::readEmbeddedOptions(encryptedPath);
      if (!embeddedOptions || embeddedOptions->toJson() != restoredOptions.toJson())
        throw std::runtime_error("embedded image metadata mismatch");
      if (ImageEffects::readEmbeddedOptions(generatedDirectory.filePath("icon.png")))
        throw std::runtime_error("plain image must not contain encryption metadata");
      QFile metaFile(metaPath);
      if (!metaFile.open(QIODevice::WriteOnly)) throw std::runtime_error("cannot write metadata");
      metaFile.write(QJsonDocument(restoredOptions.toJson()).toJson());
      metaFile.close();
      if (!metaFile.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read saved metadata");
      restoredOptions = ImageEffects::Options::fromJson(QJsonDocument::fromJson(metaFile.readAll()).object());
      if (QFile::remove(metaPath)) throw std::runtime_error("cannot remove sidecar metadata");
      QImage reloaded = ImageEffects::loadImage(encryptedPath);
      QImage decrypted = ImageEffects::decryptPipeline(reloaded, restoredOptions, "test-password");
      if (!equalImages(source, decrypted)) throw std::runtime_error("icon overlay image round-trip mismatch");
      bool wrongPasswordFailed = false;
      try {
        ImageEffects::decryptPipeline(reloaded, restoredOptions, "wrong-password");
      } catch (const std::exception&) {
        wrongPasswordFailed = true;
      }
      if (!wrongPasswordFailed) throw std::runtime_error("wrong password should fail overlay decryption");
    }
    std::cout << "C++ image tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
