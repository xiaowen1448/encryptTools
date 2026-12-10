#include "core/AppPaths.h"
#include "core/CryptoService.h"
#include "core/PasswordService.h"
#include "ui/FileWorkspace.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QListView>
#include <QMetaObject>
#include <QMouseEvent>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTimer>

#include <iostream>
#include <stdexcept>

namespace {
QByteArray readFile(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read file");
  return file.readAll();
}

void writeFile(const QString& path, const QByteArray& data) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
    throw std::runtime_error("cannot write file");
}
}

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QTemporaryDir temporary;
  if (!temporary.isValid()) throw std::runtime_error("temporary directory unavailable");
  qputenv("XDG_DATA_HOME", (temporary.path() + "/data").toUtf8());
  qputenv("XDG_CONFIG_HOME", (temporary.path() + "/config").toUtf8());

  QApplication application(argc, argv);
  QApplication::setOrganizationName("encryptToolsTest");
  QApplication::setApplicationName("file-workspace-decrypt-test");
  AppPaths::ensureDirectories();

  const QString passwordPath = QDir(AppPaths::passwordDirectory()).filePath("auto-match.pwd");
  const QString password = "auto-match-password";
  PasswordService::save(password, passwordPath);
  const QByteArray fingerprint = PasswordService::fingerprint(passwordPath);
  if (fingerprint.isEmpty()) throw std::runtime_error("password fingerprint unavailable");

  const QString plaintextPath = QDir(temporary.path()).filePath("plain.txt");
  const QByteArray plaintext = "automatic password matching regression\n";
  writeFile(plaintextPath, plaintext);
  const QString encryptedPath = QDir(temporary.path()).filePath("plain.txt.enc2");
  EncryptTools::CryptoService crypto;
  crypto.encryptFile(plaintextPath, encryptedPath, EncryptTools::Algorithm::AesGcm,
                     password, 100000, 256, {fingerprint});
  if (!QFile::remove(plaintextPath)) throw std::runtime_error("cannot remove plaintext fixture");

  {
    FileWorkspace workspace;
    QEventLoop scanLoop;
    QTimer scanTimer;
    scanTimer.setSingleShot(true);
    bool scanned = false;
    QObject::connect(&workspace, &FileWorkspace::scanFinished, &scanLoop,
        [&](const QStringList&, const QStringList&) {
      scanned = true;
      scanLoop.quit();
    });
    QObject::connect(&scanTimer, &QTimer::timeout, &scanLoop, &QEventLoop::quit);
    scanTimer.start(5000);
    workspace.applyPaths({encryptedPath});
    scanLoop.exec();
    if (!scanned || !workspace.hasPreviewFiles())
      throw std::runtime_error("encrypted fixture was not loaded");

    bool autoSelected = false;
    QComboBox* passwordCombo = nullptr;
    for (QComboBox* combo : workspace.findChildren<QComboBox*>()) {
      if (combo->currentText().contains("auto-match.pwd")) {
        autoSelected = true;
        passwordCombo = combo;
        break;
      }
    }
    if (!autoSelected || !passwordCombo)
      throw std::runtime_error("matching password file was not selected in the dropdown");
    workspace.show();
    QApplication::processEvents();
    passwordCombo->showPopup();
    QApplication::processEvents();
    if (!passwordCombo->view()->isVisible())
      throw std::runtime_error("password dropdown did not open");
    auto* passwordModel = qobject_cast<QStandardItemModel*>(passwordCombo->model());
    if (!passwordModel || passwordModel->rowCount() < 2)
      throw std::runtime_error("password dropdown model was not populated");
    const QModelIndex passwordIndex = passwordModel->index(1, 0);
    const Qt::CheckState initialCheckState = passwordModel->item(1)->checkState();
    passwordCombo->view()->doItemsLayout();
    const QRect passwordRect = passwordCombo->view()->visualRect(passwordIndex);
    if (passwordRect.isEmpty())
      throw std::runtime_error("password dropdown item has no visual rect");
    const QPoint passwordPos = passwordRect.center();
    QMouseEvent passwordRelease(QEvent::MouseButtonRelease, passwordPos,
        passwordCombo->view()->viewport()->mapToGlobal(passwordPos),
        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(passwordCombo->view()->viewport(), &passwordRelease);
    QApplication::processEvents();
    const Qt::CheckState toggledCheckState = initialCheckState == Qt::Checked
        ? Qt::Unchecked : Qt::Checked;
    if (passwordModel->item(1)->checkState() != toggledCheckState)
      throw std::runtime_error("password dropdown item did not toggle");
    if (!passwordCombo->view()->isVisible())
      throw std::runtime_error("password dropdown multi-select popup closed unexpectedly");
    passwordModel->item(1)->setCheckState(initialCheckState);
    passwordCombo->hidePopup();

    QEventLoop taskLoop;
    QTimer taskTimer;
    taskTimer.setSingleShot(true);
    bool finished = false;
    QObject::connect(&workspace, &FileWorkspace::taskFinished, &taskLoop,
        [&] { finished = true; taskLoop.quit(); });
    QObject::connect(&taskTimer, &QTimer::timeout, &taskLoop, &QEventLoop::quit);
    taskTimer.start(10000);
    QMetaObject::invokeMethod(&workspace, "startDecrypt", Qt::DirectConnection);
    taskLoop.exec();
    if (!finished) throw std::runtime_error("decrypt task did not start without manual selection");
  }

  if (readFile(plaintextPath) != plaintext)
    throw std::runtime_error("automatic password matching did not restore the plaintext");

  QFile::remove(passwordPath);
  QDir().rmdir(AppPaths::passwordDirectory());
  std::cout << "file workspace automatic decrypt test passed\n";
  return 0;
}
