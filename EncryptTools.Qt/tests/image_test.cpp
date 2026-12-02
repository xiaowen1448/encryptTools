#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>

#include <iostream>

#include "core/ImageEffects.h"

static bool equalImages(const QImage& a, const QImage& b) {
  if (a.size() != b.size() || a.format() != b.format()) return false;
  for (int y = 0; y < a.height(); ++y)
    for (int x = 0; x < a.width(); ++x)
      if (a.pixel(x, y) != b.pixel(x, y)) return false;
  return true;
}

int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  const QString root = "/tmp/encrypttools-image-vectors";
  try {
    QImage source = ImageEffects::loadImage(root + "/source.png");
    QImage encrypted = ImageEffects::loadImage(root + "/encrypted.png");
    QFile metaFile(root + "/encrypted.png.encmeta.json");
    if (!metaFile.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read metadata");
    auto options = ImageEffects::Options::fromJson(QJsonDocument::fromJson(metaFile.readAll()).object());
    QImage decrypted = ImageEffects::decryptPipeline(encrypted, options, "test-password");
    if (!equalImages(source, decrypted)) throw std::runtime_error("legacy image vector decrypt mismatch");

    for (auto mode : {ImageEffects::Mode::Permutation, ImageEffects::Mode::XorStream,
                      ImageEffects::Mode::BlockShuffle, ImageEffects::Mode::ArnoldCat}) {
      auto testOptions = options;
      testOptions.mode = mode;
      QImage encryptedCpp = ImageEffects::applyPixelEffect(source, testOptions, "test-password", true);
      QImage decryptedCpp = ImageEffects::decryptPipeline(encryptedCpp, testOptions, "test-password");
      if (!equalImages(source, decryptedCpp)) throw std::runtime_error("C++ image round-trip mismatch");
    }
    ImageEffects::savePng(encrypted, root + "/encrypted.cpp.png");
    QFile outputMeta(root + "/encrypted.cpp.png.encmeta.json");
    if (!outputMeta.open(QIODevice::WriteOnly)) throw std::runtime_error("cannot write metadata");
    outputMeta.write(QJsonDocument(options.toJson()).toJson());
    outputMeta.close();
    std::cout << "C++ image tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
