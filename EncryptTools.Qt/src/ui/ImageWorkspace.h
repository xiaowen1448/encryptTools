#pragma once

#include <QWidget>
#include <QStringList>

#include <atomic>

#include "core/ImageEffects.h"

class QComboBox;
class QCheckBox;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTextEdit;
class QLabel;
class QSplitter;

class ImageWorkspace : public QWidget {
  Q_OBJECT
signals:
  void logMessage(const QString& message);
  void taskFinished();
  void taskPositionChanged(int nextIndex);

public:
  explicit ImageWorkspace(QWidget* parent = nullptr);
  ~ImageWorkspace() override;
  void refreshPasswords();
  void requestStop();

protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;

private slots:
  void selectImages();
  void importIcons(bool fromDirectory);
  void encryptImages();
  void decryptImages();
  void saveOutputs();
  void clearImages();

private:
  struct ImageTab {
    QString path;
    QImage source;
    QImage encrypted;
    QImage decrypted;
    ImageEffects::Options options;
    QLabel* left = nullptr;
    QLabel* right = nullptr;
  };

  void addImage(const QString& path);
  void refreshPreview(ImageTab& tab);
  void refreshIcons();
  QString selectedPassword() const;
  void appendLog(const QString& message);
  void setBusy(bool busy);
  void runTask(bool encrypt, bool resume = false);

  QComboBox* passwordCombo_;
  QComboBox* modeCombo_;
  QComboBox* blockCombo_;
  QComboBox* iconBlockCombo_;
  QComboBox* iconPreviewCombo_;
  QCheckBox* pixelationCheck_;
  QCheckBox* overlayCheck_;
  QCheckBox* randomizeCheck_;
  QLineEdit* opacityEdit_;
  QPushButton* encryptButton_;
  QPushButton* decryptButton_;
  QPushButton* saveButton_;
  QPushButton* cancelButton_;
  QTabWidget* tabs_;
  QTextEdit* log_;
  QSplitter* workspaceSplitter_ = nullptr;
  QSplitter* contentSplitter_ = nullptr;
  QStringList iconPaths_;
  QList<ImageTab> images_;
  std::atomic_bool cancelRequested_{false};
  bool resumeAvailable_ = false;
  bool taskRunning_ = false;
  bool lastEncrypt_ = false;
  int nextImageIndex_ = 0;
};
