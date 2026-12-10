#pragma once

#include <QWidget>
#include <QStringList>
#include <QSet>
#include <QPointer>
#include <QHash>
#include <QList>
#include <QPair>
#include <QVector>

#include <atomic>

class QComboBox;
class QCheckBox;
class QFrame;
class QGroupBox;
class QPushButton;
class QProgressBar;
class QLabel;
class QDialog;
class QTableWidget;
class QModelIndex;
class QSplitter;
class QToolButton;
class QShortcut;
class QTimer;
class QProgressDialog;
class QKeySequence;

class FileWorkspace : public QWidget {
  Q_OBJECT
signals:
  void scanProgressChanged(int scanned, int total, const QString& currentPath);
  void scanFinished(const QStringList& files, const QStringList& encryptedFiles);
  void logMessage(const QString& message);
  void fileProgressChanged(int index, int value);
  void fileStatusChanged(int index, const QString& status);
  void fileSkipBatchChanged(const QList<int>& indices, const QString& status);
  void filePathChanged(int index, const QString& sourcePath, const QString& outputPath);
  void fileActiveOutputChanged(int index, const QString& outputPath);
  void overallProgressChanged(int completed, int total, int completedDataFiles,
                              qint64 completedBytes,
                              qint64 totalBytes, qint64 elapsedMilliseconds,
                              qint64 remainingMilliseconds);
  void taskFinished();
  void taskPositionChanged(int processedFiles);

public:
  explicit FileWorkspace(QWidget* parent = nullptr);
  void refreshPasswords();
  void updatePasswordSelectionText();
  void applyPaths(const QStringList& paths);
  void requestStop();
  void saveSettings();
  void postLog(const QString& message);
  bool hasActiveTask() const;
  bool hasPreviewFiles() const;
  bool saveTaskProgress(const QString& filePath) const;
  bool loadTaskProgress(const QString& filePath);
  bool recoverInterruptedTask(const QStringList& roots);
  void setShortcuts(const QKeySequence& encrypt, const QKeySequence& decrypt,
                    const QKeySequence& import, const QKeySequence& clear,
                    const QKeySequence& toggleControls, const QKeySequence& pause,
                    const QKeySequence& start);

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;

private slots:
  void importFiles();
  void pauseTask();
  void startTask();
  void pastePaths();
  void clearList();
  void refreshWorkspace();
  void startEncrypt();
  void startDecrypt();
  void updateHeaderInfos();
  void runHeaderUpdateTask(bool resume = false);
  void cancel();
  void updateFileProgress(int index, int value);
  void updateFileStatus(int index, const QString& status);
  void updateFilePath(int index, const QString& sourcePath, const QString& outputPath);
  void updateFileActiveOutput(int index, const QString& outputPath);
  void updateOverallProgress(int completed, int total, int completedDataFiles,
                             qint64 completedBytes,
                             qint64 totalBytes, qint64 elapsedMilliseconds,
                             qint64 remainingMilliseconds);
  void onScanProgress(int scanned, int total, const QString& currentPath);
  void onScanFinished(const QStringList& files, const QStringList& encryptedFiles);
  void onFileDoubleClicked(const QModelIndex& index);
  void previousPage();
  void nextPage();
  void changePageSize(int index);
  void sortByColumn(int column);

private:
  struct DisplayRow {
    QString path;
    bool isDirectory = false;
    QList<int> fileIndices;
  };

  void runTask(bool encrypt, bool resume = false, bool allowEncrypted = false);
  QString selectedPasswords(QList<QByteArray>& fingerprints, QStringList& names) const;
  void rebuildTable();
  void rebuildDisplayRows();
  void updateLoadProgress(int value, int processed, int total, const QString& text);
  int displayRowForFile(int fileIndex) const;
  int displayProgress(int displayIndex) const;
  QString displayStatus(int displayIndex) const;
  qint64 displaySize(int displayIndex) const;
  int displayEncryptedCount(int displayIndex) const;
  QString displayEncryptionStatus(int displayIndex) const;
  QIcon displayEncryptionIcon(int displayIndex) const;
  bool displayEncryptionMixed(int displayIndex) const;
  QString displayValidation(int displayIndex) const;
  void appendLog(const QString& message);
  void setBusy(bool busy);
  void updatePager();
  void fitColumnsToViewport();
  void updateColumnWeights();
  void updateFileCounts();
  void updateLoadedFileCounts();
  void refreshPasswordFileValidation();
  void autoSelectMatchedPasswords();
  void refreshWorkspaceAfterTask();
  QString cellDisplayText(int row, int column) const;
  void copyCellText(int row, int column);
  void copyRowText(int row);
  void showFileDetails(int row);
  void showPasswordFileDetails(int row);
  void updatePasswordDetailsPopupPosition();
  void showFolderProgress(int row);
  void updateFolderProgressPopupPosition();
  bool loadNextFolderProgressRows();
  void updateFolderProgressRow(int fileIndex, bool updateMetadata = false);
  void refreshFolderProgressPopup();
  void loadSettings();
  void setControlsCollapsed(bool collapsed);

  QGroupBox* optionsBox_;
  QWidget* controlsPanel_ = nullptr;
  QToolButton* collapseButton_ = nullptr;
  QList<int> expandedSplitterSizes_;
  bool controlsCollapsed_ = false;
  bool showLoadedFileCounts_ = false;
  bool taskDirty_ = false;
  QSplitter* workspaceSplitter_ = nullptr;
  QSplitter* contentSplitter_ = nullptr;
  QComboBox* passwordCombo_;
  QStringList selectedPasswordPaths_;
  QComboBox* algorithmCombo_;
  QComboBox* suffixCombo_;
  QCheckBox* overwriteCheck_;
  QCheckBox* recursiveCheck_;
  QCheckBox* randomNameCheck_;
  QPushButton* encryptButton_;
  QPushButton* decryptButton_;
  QPushButton* updateHeaderButton_;
  QPushButton* cancelButton_;
  QPointer<QDialog> passwordDetailsPopup_;
  QPoint passwordDetailsPopupPosition_;
  QPointer<QDialog> folderProgressPopup_;
  QPointer<QTableWidget> folderProgressTable_;
  QHash<int, int> folderProgressRows_;
  QList<int> folderProgressFileIndices_;
  QList<int> folderProgressLoadIndices_;
  int folderProgressLoadOffset_ = 0;
  bool folderProgressLoading_ = false;
  int folderProgressDisplayIndex_ = -1;
  qint64 lastFolderProgressUpdateMs_ = 0;
  QLabel* completionLabel_ = nullptr;
  QLabel* fileCountLabel_ = nullptr;
  QLabel* loadedFileCountLabel_ = nullptr;
  QFrame* progressPanel_ = nullptr;
  QLabel* taskStateLabel_ = nullptr;
  QProgressBar* totalProgress_;
  QLabel* totalProgressLabel_;
  QPointer<QDialog> scanDialog_;
  QTimer* taskAutosaveTimer_ = nullptr;
  QProgressDialog* loadProgressDialog_ = nullptr;
  qint64 lastLoadProgressUpdateMs_ = -1;
  QLabel* scanLabel_ = nullptr;
  QProgressBar* scanBar_ = nullptr;
  QShortcut* encryptShortcut_ = nullptr;
  QShortcut* decryptShortcut_ = nullptr;
  QShortcut* importShortcut_ = nullptr;
  QShortcut* clearShortcut_ = nullptr;
  QShortcut* toggleControlsShortcut_ = nullptr;
  QShortcut* pauseShortcut_ = nullptr;
  QShortcut* startShortcut_ = nullptr;
  QComboBox* pageSizeCombo_ = nullptr;
  QWidget* pagerWidget_ = nullptr;
  QPushButton* previousPageButton_ = nullptr;
  QPushButton* nextPageButton_ = nullptr;
  QLabel* pageLabel_ = nullptr;
  QTableWidget* table_;
  QVector<qreal> columnWeights_{160.0, 220.0, 90.0, 70.0, 90.0, 120.0, 150.0};
  bool fittingColumns_ = false;
  QStringList paths_;
  QStringList rowPaths_;
  QList<DisplayRow> displayRows_;
  QSet<QString> encryptedFiles_;
  QSet<QString> decryptedFiles_;
  QSet<QString> updatedHeaderFiles_;
  QSet<QString> legacyHeaderFiles_;
  QHash<QByteArray, QString> passwordIndex_;
  QHash<int, QString> fileValidation_;
  QHash<int, QPair<int, QString>> fileStates_;
  QHash<int, QString> fileActiveOutputs_;
  int currentPage_ = 0;
  int pageSize_ = 100;
  int sortColumn_ = -1;
  Qt::SortOrder sortOrder_ = Qt::AscendingOrder;
  bool scanning_ = false;
  QStringList taskFiles_;
  QVector<qint64> taskFileSizes_;
  int taskCompleted_ = 0;
  qint64 taskElapsedMs_ = 0;
  bool busy_ = false;
  bool lastEncrypt_ = true;
  bool lastAllowEncrypted_ = false;
  bool resumeAvailable_ = false;
  enum class TaskKind { FileCrypto, HeaderUpdate };
  TaskKind taskKind_ = TaskKind::FileCrypto;
  std::atomic_bool cancelRequested_{false};
  std::atomic_bool scanCanceled_{false};
};
