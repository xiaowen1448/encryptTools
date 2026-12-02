#pragma once

#include <QWidget>
#include <QStringList>
#include <QSet>
#include <QPointer>

#include <atomic>

class QComboBox;
class QCheckBox;
class QGroupBox;
class QPushButton;
class QProgressBar;
class QLabel;
class QDialog;
class QTableWidget;
class QTextEdit;

class FileWorkspace : public QWidget {
  Q_OBJECT
signals:
  void scanProgressChanged(int scanned, int total, const QString& currentPath);
  void scanFinished(const QStringList& files, const QStringList& encryptedFiles);
  void logMessage(const QString& message);
  void fileProgressChanged(const QString& path, int value);
  void fileStatusChanged(const QString& path, const QString& status);
  void overallProgressChanged(int completed, int total, qint64 elapsedMilliseconds);
  void taskFinished();

public:
  explicit FileWorkspace(QWidget* parent = nullptr);
  void refreshPasswords();
  void applyPaths(const QStringList& paths);
  void requestStop();
  void saveSettings();

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;

private slots:
  void addFiles();
  void addFolder();
  void pastePaths();
  void clearList();
  void startEncrypt();
  void startDecrypt();
  void cancel();
  void updateFileProgress(const QString& path, int value);
  void updateFileStatus(const QString& path, const QString& status);
  void updateOverallProgress(int completed, int total, qint64 elapsedMilliseconds);
  void onScanProgress(int scanned, int total, const QString& currentPath);
  void onScanFinished(const QStringList& files, const QStringList& encryptedFiles);
  void previousPage();
  void nextPage();
  void changePageSize(int index);

private:
  void runTask(bool encrypt, bool resume = false);
  QString selectedPassword(QByteArray& fingerprint) const;
  void rebuildTable();
  void appendLog(const QString& message);
  void setBusy(bool busy);
  void updatePager();
  void fitColumnsToViewport();
  void loadSettings();

  QGroupBox* optionsBox_;
  QComboBox* passwordCombo_;
  QComboBox* algorithmCombo_;
  QComboBox* suffixCombo_;
  QCheckBox* overwriteCheck_;
  QCheckBox* recursiveCheck_;
  QCheckBox* randomNameCheck_;
  QPushButton* encryptButton_;
  QPushButton* decryptButton_;
  QPushButton* cancelButton_;
  QProgressBar* totalProgress_;
  QLabel* totalProgressLabel_;
  QPointer<QDialog> scanDialog_;
  QLabel* scanLabel_ = nullptr;
  QProgressBar* scanBar_ = nullptr;
  QComboBox* pageSizeCombo_ = nullptr;
  QWidget* pagerWidget_ = nullptr;
  QPushButton* previousPageButton_ = nullptr;
  QPushButton* nextPageButton_ = nullptr;
  QLabel* pageLabel_ = nullptr;
  QTableWidget* table_;
  QTextEdit* log_;
  QStringList paths_;
  QStringList rowPaths_;
  QSet<QString> encryptedFiles_;
  int currentPage_ = 0;
  int pageSize_ = 100;
  bool scanning_ = false;
  QStringList taskFiles_;
  int taskCompleted_ = 0;
  qint64 taskElapsedMs_ = 0;
  bool busy_ = false;
  bool lastEncrypt_ = true;
  bool resumeAvailable_ = false;
  std::atomic_bool cancelRequested_{false};
  std::atomic_bool scanCanceled_{false};
};
