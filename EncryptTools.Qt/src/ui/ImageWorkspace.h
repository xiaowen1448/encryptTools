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
class QToolButton;
class ZoomableImageView;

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
  bool eventFilter(QObject* watched, QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;

private slots:
  void importIcons(bool fromDirectory);
  void encryptImages();
  void decryptImages();
  void saveOutputs();
  void saveImageAs(const QImage& image, const QString& suggestedName);
  void clearImages();

private:
  struct ImageTab {
    QString path;
    QImage source;
    QImage encrypted;
    QImage decrypted;
    ImageEffects::Options options;
    ZoomableImageView* left = nullptr;
    ZoomableImageView* right = nullptr;
  };

  void addImage(const QString& path);
  void refreshPreview(ImageTab& tab);
  void refreshIcons();
  void updateIconSelectionState();
  QString selectedPassword() const;
  void appendLog(const QString& message);
  void setBusy(bool busy);
  void setControlsCollapsed(bool collapsed);
  void runTask(bool encrypt, bool resume = false);

  QComboBox* passwordCombo_;
  QComboBox* modeCombo_;
  QComboBox* blockCombo_;
  QComboBox* iconBlockCombo_;
  QComboBox* iconPreviewCombo_;
  QCheckBox* pixelationCheck_;
  QCheckBox* overlayCheck_;
  QCheckBox* randomizeCheck_;
  QCheckBox* useAllIconsCheck_;
  QLineEdit* opacityEdit_;
  QPushButton* encryptButton_;
  QPushButton* decryptButton_;
  QPushButton* saveButton_;
  QPushButton* cancelButton_;
  QTabWidget* tabs_;
  QTextEdit* log_;
  QWidget* controlsPanel_ = nullptr;
  QToolButton* collapseButton_ = nullptr;
  QList<int> expandedSplitterSizes_;
  bool controlsCollapsed_ = false;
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
