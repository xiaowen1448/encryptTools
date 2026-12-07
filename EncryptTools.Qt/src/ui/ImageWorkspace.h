#pragma once

#include <QWidget>
#include <QStringList>

#include <atomic>

#include "core/ImageEffects.h"

class QComboBox;
class QCheckBox;
class QSlider;
class QPushButton;
class QTabWidget;
class QLabel;
class QProgressBar;
class QFrame;
class QSplitter;
class QToolButton;
class QShortcut;
class QKeySequence;
class ZoomableImageView;

class ImageWorkspace : public QWidget {
  Q_OBJECT
signals:
  void logMessage(const QString& message);
  void taskFinished();
  void taskPositionChanged(int nextIndex);
  void imageProgressChanged(int index, int percent);
  void imagePreviewChanged(int index, const QImage& preview);
  void saveProgressChanged(int completed, int total, const QString& currentPath);
  void saveFinished(int completed, int total);

public:
  explicit ImageWorkspace(QWidget* parent = nullptr);
  ~ImageWorkspace() override;
  void refreshPasswords();
  void saveSettings();
  void requestStop();
  void setShortcuts(const QKeySequence& encrypt, const QKeySequence& decrypt,
                    const QKeySequence& import, const QKeySequence& clear,
                    const QKeySequence& toggleControls, const QKeySequence& pause,
                    const QKeySequence& start);

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

private slots:
  void importFiles();
  void pauseTask();
  void startTask();
  void importIcons(bool fromDirectory);
  void encryptImages();
  void decryptImages();
  void saveOutputs();
  void pastePaths();
  void saveImageAs(const QImage& image, const QString& suggestedName,
                   const ImageEffects::Options* options = nullptr, int tabIndex = -1,
                   bool rightSide = true);
  void clearImages();
  void closeImageTab(int index);
  void closeOtherImageTabs(int index);
  void closeAllImageTabs();

private:
  void loadSettings();
  struct ImageTab {
    QString path;
    QImage source;
    QImage encrypted;
    QImage decrypted;
    ImageEffects::Options options;
    ZoomableImageView* left = nullptr;
    ZoomableImageView* right = nullptr;
    QString leftSavedPath;
    QString rightSavedPath;
    QString rightTempPath;
  };

  void addImage(const QString& path);
  void applyPaths(const QStringList& paths);
  void resetImageViews(int index);
  void zoomCurrentAtCursor(qreal factor);
  void refreshPreview(int index);
  void refreshIcons();
  void updateIconSelectionState();
  QString selectedPassword() const;
  void appendLog(const QString& message);
  void setBusy(bool busy);
  void setControlsCollapsed(bool collapsed);
  void runTask(bool encrypt, bool resume = false);
  void beginProgress(const QString& title, int total);
  void updateProgress(int completed, int total, const QString& detail);
  void finishProgress(const QString& message);

  QComboBox* passwordCombo_;
  QComboBox* modeCombo_;
  QComboBox* blockCombo_;
  QComboBox* iconPreviewCombo_;
  QPushButton* importIconsButton_;
  QCheckBox* randomizeCheck_;
  QCheckBox* useAllIconsCheck_;
  QSlider* opacitySlider_;
  QLabel* opacityLabel_;
  QLabel* opacityValueLabel_;
  QPushButton* encryptButton_;
  QPushButton* decryptButton_;
  QPushButton* saveButton_;
  QPushButton* cancelButton_;
  QTabWidget* tabs_;
  QFrame* progressPanel_ = nullptr;
  QShortcut* encryptShortcut_ = nullptr;
  QShortcut* decryptShortcut_ = nullptr;
  QShortcut* importShortcut_ = nullptr;
  QShortcut* clearShortcut_ = nullptr;
  QShortcut* toggleControlsShortcut_ = nullptr;
  QShortcut* pauseShortcut_ = nullptr;
  QShortcut* startShortcut_ = nullptr;
  QLabel* taskStateLabel_ = nullptr;
  QProgressBar* totalProgress_ = nullptr;
  QLabel* totalProgressLabel_ = nullptr;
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
  bool savingOutputs_ = false;
  bool clearRequested_ = false;
  int progressTotal_ = 0;
  int pausedImagePercent_ = 0;
  bool lastEncrypt_ = false;
  int nextImageIndex_ = 0;
};
