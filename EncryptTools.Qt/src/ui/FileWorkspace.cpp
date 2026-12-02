#include "FileWorkspace.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QDialog>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSaveFile>
#include <QSplitter>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTextEdit>
#include <QTime>
#include <QVBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QUuid>
#include <QThreadPool>
#include <QTimer>

#include <stdexcept>
#include <functional>

#include "core/AppPaths.h"
#include "core/CryptoService.h"
#include "core/Logger.h"
#include "core/PasswordService.h"

namespace {
QString sizeText(qint64 bytes) {
  if (bytes < 1024) return QString("%1 B").arg(bytes);
  if (bytes < 1024 * 1024) return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
  if (bytes < 1024LL * 1024 * 1024) return QString("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1);
  return QString("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

QStringList discover(const QStringList& roots, bool recursive,
                     const std::function<bool()>& cancel = {}) {
  QStringList result;
  for (const QString& root : roots) {
    QFileInfo info(root);
    if (!info.exists()) continue;
    if (info.isFile()) {
      result.append(info.absoluteFilePath());
      continue;
    }
    QDirIterator it(root, QDir::Files | QDir::NoSymLinks,
                    recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
    while (it.hasNext()) {
      if (cancel && cancel()) return {};
      result.append(it.next());
    }
  }
  result.removeDuplicates();
  return result;
}

bool replaceFileAtomically(const QString& temporaryPath, const QString& destinationPath) {
  QFile source(temporaryPath);
  if (!source.open(QIODevice::ReadOnly)) return false;
  QSaveFile destination(destinationPath);
  if (!destination.open(QIODevice::WriteOnly)) return false;
  QByteArray buffer(64 * 1024, '\0');
  while (!source.atEnd()) {
    const qint64 count = source.read(buffer.data(), buffer.size());
    if (count < 0) { destination.cancelWriting(); return false; }
    if (count > 0 && destination.write(buffer.constData(), count) != count) {
      destination.cancelWriting();
      return false;
    }
  }
  if (!destination.commit()) return false;
  source.close();
  QFile::remove(temporaryPath);
  return true;
}

QString outputPath(const QString& source, bool encrypt, bool inPlace, const QString& suffix, bool randomName) {
  QFileInfo info(source);
  if (!inPlace) {
    if (!encrypt) {
      QString base = info.absolutePath() + "/" + info.completeBaseName();
      if (!suffix.isEmpty() && info.fileName().endsWith(suffix, Qt::CaseInsensitive))
        base = info.absolutePath() + "/" + info.fileName().left(info.fileName().size() - suffix.size());
      else if (info.suffix().compare("enc1", Qt::CaseInsensitive) == 0 ||
               info.suffix().compare("enc2", Qt::CaseInsensitive) == 0)
        base = info.absolutePath() + "/" + info.completeBaseName();
      QString candidate = base;
      int index = 1;
      while (QFileInfo::exists(candidate)) candidate = base + QString("_%1").arg(index++);
      return candidate;
    }
    if (encrypt) {
      QString name = randomName ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                                : info.fileName() + suffix;
      return info.absolutePath() + "/" + name;
    }
    return info.absoluteFilePath() + ".decrypted";
  }
  return source + (encrypt ? ".encrypting.tmp" : ".decrypting.tmp");
}

}

FileWorkspace::FileWorkspace(QWidget* parent) : QWidget(parent) {
  setAcceptDrops(true);
  auto* mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(14, 12, 14, 12);
  mainLayout->setSpacing(10);

  optionsBox_ = new QGroupBox("加密选项", this);
  auto* optionsBox = optionsBox_;
  auto* optionsLayout = new QVBoxLayout(optionsBox);
  optionsLayout->setContentsMargins(12, 10, 12, 12);
  optionsLayout->setSpacing(10);

  auto* primaryRow = new QHBoxLayout;
  primaryRow->setSpacing(10);
  auto* passwordLabel = new QLabel("密码文件", optionsBox);
  passwordLabel->setMinimumWidth(48);
  primaryRow->addWidget(passwordLabel);
  passwordCombo_ = new QComboBox(optionsBox);
  passwordCombo_->setMinimumWidth(160);
  passwordCombo_->setMaximumWidth(240);
  primaryRow->addWidget(passwordCombo_, 1);
  auto* algorithmLabel = new QLabel("算法", optionsBox);
  algorithmLabel->setMinimumWidth(36);
  primaryRow->addWidget(algorithmLabel);
  algorithmCombo_ = new QComboBox(optionsBox);
  algorithmCombo_->setMinimumWidth(160);
  algorithmCombo_->setMaximumWidth(190);
  algorithmCombo_->addItem("AES-256-GCM");
  algorithmCombo_->addItem("AES-256-CBC + HMAC");
  primaryRow->addWidget(algorithmCombo_);
  auto* suffixLabel = new QLabel("后缀", optionsBox);
  suffixLabel->setMinimumWidth(30);
  primaryRow->addWidget(suffixLabel);
  suffixCombo_ = new QComboBox(optionsBox);
  suffixCombo_->setEditable(true);
  suffixCombo_->setMaximumWidth(90);
  for (const char* suffix : {".enc1", ".enc2", ".enc", ".aes", ".bin", ".dat", ".secure"})
    suffixCombo_->addItem(suffix);
  suffixCombo_->setCurrentText(".enc2");
  primaryRow->addWidget(suffixCombo_);
  primaryRow->addStretch();
  optionsLayout->addLayout(primaryRow);
  connect(algorithmCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
    const QString current = suffixCombo_->currentText();
    if (current == ".enc2" || current == ".enc1") suffixCombo_->setCurrentText(index == 0 ? ".enc2" : ".enc1");
  });

  auto* optionsRow = new QHBoxLayout;
  optionsRow->setSpacing(18);
  overwriteCheck_ = new QCheckBox("覆盖原文件", optionsBox);
  overwriteCheck_->setChecked(true);
  recursiveCheck_ = new QCheckBox("递归子目录", optionsBox);
  recursiveCheck_->setChecked(true);
  randomNameCheck_ = new QCheckBox("随机文件名", optionsBox);
  optionsRow->addWidget(overwriteCheck_);
  optionsRow->addWidget(recursiveCheck_);
  optionsRow->addWidget(randomNameCheck_);
  optionsRow->addStretch();
  optionsLayout->addLayout(optionsRow);

  auto* addFilesButton = new QPushButton("添加文件", optionsBox);
  auto* addFolderButton = new QPushButton("添加文件夹", optionsBox);
  auto* pasteButton = new QPushButton("粘贴路径", optionsBox);
  auto* clearButton = new QPushButton("清空列表", optionsBox);
  auto* importButtons = new QHBoxLayout;
  importButtons->setSpacing(10);
  importButtons->addWidget(addFilesButton);
  importButtons->addWidget(addFolderButton);
  importButtons->addWidget(pasteButton);
  importButtons->addWidget(clearButton);
  importButtons->addStretch();
  optionsLayout->addLayout(importButtons);
  connect(addFilesButton, &QPushButton::clicked, this, &FileWorkspace::addFiles);
  connect(addFolderButton, &QPushButton::clicked, this, &FileWorkspace::addFolder);
  connect(pasteButton, &QPushButton::clicked, this, &FileWorkspace::pastePaths);
  connect(clearButton, &QPushButton::clicked, this, &FileWorkspace::clearList);
  connect(recursiveCheck_, &QCheckBox::toggled, this, [this](bool) {
    if (!busy_ && !scanning_) applyPaths({});
  });
  mainLayout->addWidget(optionsBox);

  auto* actionLayout = new QHBoxLayout;
  encryptButton_ = new QPushButton("开始加密", this);
  decryptButton_ = new QPushButton("开始解密", this);
  cancelButton_ = new QPushButton("停止", this);
  cancelButton_->setEnabled(false);
  encryptButton_->setStyleSheet("background:#2563eb;color:white;padding:6px 12px;");
  decryptButton_->setStyleSheet("background:#059669;color:white;padding:6px 12px;");
  cancelButton_->setStyleSheet(
    "background:#f1f5f9;color:#94a3b8;padding:6px 12px;border:1px solid #e2e8f0;");
  actionLayout->addWidget(encryptButton_);
  actionLayout->addWidget(decryptButton_);
  actionLayout->addWidget(cancelButton_);
  totalProgress_ = new QProgressBar(this);
  totalProgress_->setRange(0, 100);
  totalProgress_->setValue(0);
  totalProgress_->setTextVisible(true);
  totalProgress_->setFixedWidth(180);
  totalProgress_->setFixedHeight(20);
  totalProgressLabel_ = new QLabel("总进度 0/0（0%） 预计 --:--", this);
  totalProgressLabel_->setMinimumWidth(190);
  totalProgressLabel_->setStyleSheet("color:#64748b;font-size:12px;");
  totalProgress_->hide();
  totalProgressLabel_->hide();
  actionLayout->addWidget(totalProgress_);
  actionLayout->addWidget(totalProgressLabel_);
  actionLayout->addStretch();
  mainLayout->addLayout(actionLayout);
  connect(encryptButton_, &QPushButton::clicked, this, &FileWorkspace::startEncrypt);
  connect(decryptButton_, &QPushButton::clicked, this, &FileWorkspace::startDecrypt);
  connect(cancelButton_, &QPushButton::clicked, this, &FileWorkspace::cancel);

  auto* tablePage = new QWidget(this);
  auto* tablePageLayout = new QVBoxLayout(tablePage);
  tablePageLayout->setContentsMargins(0, 0, 0, 0);
  tablePageLayout->setSpacing(4);
  table_ = new QTableWidget(0, 6, tablePage);
  table_->setHorizontalHeaderLabels({"名称", "路径", "大小", "类型", "进度", "状态"});
  table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  auto* horizontalHeader = table_->horizontalHeader();
  horizontalHeader->setTextElideMode(Qt::ElideNone);
  horizontalHeader->setFixedHeight(34);
  horizontalHeader->setMinimumSectionSize(40);
  horizontalHeader->setSectionResizeMode(0, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(1, QHeaderView::Stretch);
  horizontalHeader->setSectionResizeMode(2, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(3, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(4, QHeaderView::Fixed);
  horizontalHeader->setSectionResizeMode(5, QHeaderView::Interactive);
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setFocusPolicy(Qt::NoFocus);
  table_->setWordWrap(false);
  table_->setAlternatingRowColors(true);
  table_->setTextElideMode(Qt::ElideRight);
  table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  connect(horizontalHeader, &QHeaderView::sectionResized, this,
      [this, horizontalHeader](int index, int, int newSize) {
    if (index == 4 || newSize <= 0) return;
    int totalWidth = 0;
    for (int column = 0; column < table_->columnCount(); ++column)
      totalWidth += horizontalHeader->sectionSize(column);
    const int viewportWidth = table_->viewport()->width();
    if (totalWidth <= viewportWidth) return;
    int excess = totalWidth - viewportWidth;
    const QSignalBlocker blocker(horizontalHeader);
    if (index != 1) {
      const int pathWidth = horizontalHeader->sectionSize(1);
      const int pathTarget = qMax(horizontalHeader->minimumSectionSize(), pathWidth - excess);
      horizontalHeader->resizeSection(1, pathTarget);
      excess -= pathWidth - pathTarget;
    }
    if (excess > 0) {
      const int targetWidth = qMax(horizontalHeader->minimumSectionSize(),
          horizontalHeader->sectionSize(index) - excess);
      horizontalHeader->resizeSection(index, targetWidth);
    }
  });
  table_->setStyleSheet(
    "QTableWidget { outline: 0; border: 1px solid #e2e8f0; }"
    "QTableWidget { alternate-background-color: #fafafa; }"
    "QTableWidget::item:focus { border: none; outline: 0; }"
    "QTableWidget::item:selected { background: #e5e5e5; color: #111827; }"
    "QHeaderView::section { background: #f8fafc; border: 0; border-bottom: 1px solid #e5e5e5; padding: 8px; font-size: 13px; font-weight: 600; }");
  table_->setMinimumSize(360, 200);
  table_->setColumnWidth(0, 160);
  table_->setColumnWidth(1, 220);
  table_->setColumnWidth(2, 70);
  table_->setColumnWidth(3, 70);
  table_->setColumnWidth(4, 120);
  table_->setColumnWidth(5, 120);
  table_->installEventFilter(this);
  tablePageLayout->addWidget(table_, 1);

  pagerWidget_ = new QWidget(tablePage);
  auto* pager = new QHBoxLayout(pagerWidget_);
  pager->setContentsMargins(0, 0, 0, 0);
  pager->setSpacing(8);
  previousPageButton_ = new QPushButton("上一页", tablePage);
  nextPageButton_ = new QPushButton("下一页", tablePage);
  pageSizeCombo_ = new QComboBox(tablePage);
  pageSizeCombo_->addItem("50 条/页", 50);
  pageSizeCombo_->addItem("100 条/页", 100);
  pageSizeCombo_->addItem("200 条/页", 200);
  pageSizeCombo_->addItem("500 条/页", 500);
  pageSizeCombo_->setCurrentIndex(1);
  pageLabel_ = new QLabel("第 1 / 1 页", tablePage);
  pageLabel_->setStyleSheet("color:#64748b;");
  pager->addWidget(previousPageButton_);
  pager->addWidget(nextPageButton_);
  pager->addWidget(pageSizeCombo_);
  pager->addWidget(pageLabel_);
  pager->addStretch();
  tablePageLayout->addWidget(pagerWidget_);
  pagerWidget_->hide();
  connect(previousPageButton_, &QPushButton::clicked, this, &FileWorkspace::previousPage);
  connect(nextPageButton_, &QPushButton::clicked, this, &FileWorkspace::nextPage);
  connect(pageSizeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
          this, &FileWorkspace::changePageSize);

  log_ = new QTextEdit(this);
  log_->setReadOnly(true);
  log_->setMinimumSize(240, 90);
  log_->setStyleSheet("background:white;color:#111827;border:1px solid #e2e8f0;");

  auto* contentSplitter = new QSplitter(Qt::Vertical, this);
  contentSplitter->setChildrenCollapsible(false);
  contentSplitter->setHandleWidth(6);
  contentSplitter->setStyleSheet("QSplitter::handle { background: #e2e8f0; }");
  contentSplitter->addWidget(tablePage);
  contentSplitter->addWidget(log_);
  contentSplitter->setStretchFactor(0, 3);
  contentSplitter->setStretchFactor(1, 1);
  contentSplitter->setSizes({520, 150});
  mainLayout->addWidget(contentSplitter, 1);

  connect(this, &FileWorkspace::logMessage, this, &FileWorkspace::appendLog);
  connect(this, &FileWorkspace::fileProgressChanged, this, &FileWorkspace::updateFileProgress);
  connect(this, &FileWorkspace::fileStatusChanged, this, &FileWorkspace::updateFileStatus);
  connect(this, &FileWorkspace::overallProgressChanged, this, &FileWorkspace::updateOverallProgress);
  connect(this, &FileWorkspace::scanProgressChanged, this, &FileWorkspace::onScanProgress);
  connect(this, &FileWorkspace::scanFinished, this, &FileWorkspace::onScanFinished);
  connect(this, &FileWorkspace::taskFinished, this, [this] {
    setBusy(false);
    if (cancelRequested_.load() && !taskFiles_.isEmpty() && taskCompleted_ < taskFiles_.size()) {
      resumeAvailable_ = true;
      cancelButton_->setText("继续");
      cancelButton_->setEnabled(true);
      cancelButton_->setStyleSheet("background:#059669;color:white;padding:6px 12px;");
      totalProgress_->show();
      totalProgressLabel_->show();
    } else {
      resumeAvailable_ = false;
      cancelButton_->setText("停止");
      cancelButton_->setEnabled(false);
      cancelButton_->setStyleSheet("background:#f1f5f9;color:#94a3b8;padding:6px 12px;border:1px solid #e2e8f0;");
      totalProgress_->hide();
      totalProgressLabel_->hide();
    }
  });
  refreshPasswords();
  loadSettings();
  updatePager();
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
}

void FileWorkspace::refreshPasswords() {
  passwordCombo_->clear();
  for (const QString& path : PasswordService::listFiles())
    passwordCombo_->addItem(QFileInfo(path).fileName(), path);
}

void FileWorkspace::loadSettings() {
  QSettings settings;
  algorithmCombo_->setCurrentIndex(qBound(0, settings.value("FileEncryption/Algorithm", 0).toInt(), 1));
  QString suffix = settings.value("FileEncryption/Suffix", ".enc2").toString();
  if (suffix.isEmpty()) suffix = ".enc2";
  if (suffixCombo_->findText(suffix) < 0) suffixCombo_->addItem(suffix);
  suffixCombo_->setCurrentText(suffix);
  overwriteCheck_->setChecked(settings.value("FileEncryption/Overwrite", true).toBool());
  recursiveCheck_->setChecked(settings.value("FileEncryption/Recursive", true).toBool());
  randomNameCheck_->setChecked(settings.value("FileEncryption/RandomName", false).toBool());
  const int savedPageSize = settings.value("FileEncryption/PageSize", 100).toInt();
  const int pageIndex = pageSizeCombo_->findData(savedPageSize);
  if (pageIndex >= 0) pageSizeCombo_->setCurrentIndex(pageIndex);
  const QString passwordPath = settings.value("FileEncryption/PasswordFile").toString();
  const int passwordIndex = passwordCombo_->findData(passwordPath);
  if (passwordIndex >= 0) passwordCombo_->setCurrentIndex(passwordIndex);
  Logger::writeInternal(QString("Loaded file encryption settings: algorithm=%1 suffix=%2 overwrite=%3 recursive=%4 random=%5 pageSize=%6 password=%7")
      .arg(algorithmCombo_->currentIndex()).arg(suffixCombo_->currentText())
      .arg(overwriteCheck_->isChecked()).arg(recursiveCheck_->isChecked())
      .arg(randomNameCheck_->isChecked()).arg(pageSize_).arg(passwordCombo_->currentData().toString()));
}

void FileWorkspace::saveSettings() {
  QSettings settings;
  settings.setValue("FileEncryption/Algorithm", algorithmCombo_->currentIndex());
  settings.setValue("FileEncryption/Suffix", suffixCombo_->currentText().trimmed());
  settings.setValue("FileEncryption/Overwrite", overwriteCheck_->isChecked());
  settings.setValue("FileEncryption/Recursive", recursiveCheck_->isChecked());
  settings.setValue("FileEncryption/RandomName", randomNameCheck_->isChecked());
  settings.setValue("FileEncryption/PageSize", pageSize_);
  settings.setValue("FileEncryption/PasswordFile", passwordCombo_->currentData().toString());
  settings.sync();
  Logger::writeInternal(QString("Saved file encryption settings: algorithm=%1 suffix=%2 overwrite=%3 recursive=%4 random=%5 pageSize=%6 password=%7")
      .arg(algorithmCombo_->currentIndex()).arg(suffixCombo_->currentText())
      .arg(overwriteCheck_->isChecked()).arg(recursiveCheck_->isChecked())
      .arg(randomNameCheck_->isChecked()).arg(pageSize_).arg(passwordCombo_->currentData().toString()));
}

void FileWorkspace::applyPaths(const QStringList& paths) {
  if (busy_ || scanning_) return;
  for (const QString& path : paths) {
    QFileInfo info(path);
    if (!info.exists()) continue;
    const QString absolute = info.absoluteFilePath();
    if (!paths_.contains(absolute, Qt::CaseInsensitive)) paths_.append(absolute);
  }
  if (paths_.isEmpty()) return;
  scanning_ = true;
  scanCanceled_.store(false);
  optionsBox_->setEnabled(false);
  encryptButton_->setEnabled(false);
  decryptButton_->setEnabled(false);
  scanDialog_ = new QDialog(this);
  scanDialog_->setWindowTitle("加载文件");
  scanDialog_->setWindowModality(Qt::ApplicationModal);
  scanDialog_->setWindowOpacity(0.95);
  auto* scanLayout = new QVBoxLayout(scanDialog_);
  scanLayout->setContentsMargins(20, 16, 20, 16);
  scanLayout->setSpacing(10);
  scanLabel_ = new QLabel("正在扫描文件并检测加密类型…", scanDialog_);
  scanLabel_->setAlignment(Qt::AlignCenter);
  scanLabel_->setWordWrap(true);
  scanBar_ = new QProgressBar(scanDialog_);
  scanBar_->setRange(0, 0);
  scanBar_->setAlignment(Qt::AlignCenter);
  scanBar_->setMinimumWidth(360);
  scanLayout->addWidget(scanLabel_);
  scanLayout->addWidget(scanBar_);
  scanDialog_->show();
  const QStringList roots = paths_;
  const bool recursive = recursiveCheck_->isChecked();
  QThreadPool::globalInstance()->start([this, roots, recursive] {
    const QStringList files = discover(roots, recursive, [this] { return scanCanceled_.load(); });
    QStringList encryptedFiles;
    for (int index = 0; index < files.size(); ++index) {
      if (scanCanceled_.load()) {
        emit scanFinished({}, {});
        return;
      }
      if (EncryptTools::CryptoService::isWxEncryptedFile(files.at(index)))
        encryptedFiles.append(files.at(index));
      if (index % 25 == 0 || index + 1 == files.size())
        emit scanProgressChanged(index + 1, files.size(), files.at(index));
    }
    emit scanFinished(files, encryptedFiles);
  });
}

void FileWorkspace::rebuildTable() {
  updatePager();
  const int start = currentPage_ * pageSize_;
  const int count = qMax(0, qMin(pageSize_, rowPaths_.size() - start));
  table_->setRowCount(count);
  for (int row = 0; row < count; ++row) {
    const QString path = rowPaths_.at(start + row);
    const QFileInfo info(path);
    table_->setItem(row, 0, new QTableWidgetItem(info.fileName()));
    table_->setItem(row, 1, new QTableWidgetItem(info.absoluteFilePath()));
    table_->item(row, 0)->setToolTip(info.fileName());
    table_->item(row, 1)->setToolTip(info.absoluteFilePath());
    table_->setItem(row, 2, new QTableWidgetItem(sizeText(info.size())));
    table_->setItem(row, 3, new QTableWidgetItem(encryptedFiles_.contains(path) ? "已加密" : "文件"));
    table_->setItem(row, 5, new QTableWidgetItem("待处理"));
    table_->item(row, 5)->setToolTip("待处理");
    auto* progress = new QProgressBar(this);
    progress->setRange(0, 100);
    progress->setValue(0);
    progress->setTextVisible(true);
    progress->setAlignment(Qt::AlignCenter);
    progress->setFixedHeight(18);
    table_->setCellWidget(row, 4, progress);
  }
}

void FileWorkspace::onScanProgress(int scanned, int total, const QString& currentPath) {
  if (scanDialog_.isNull()) return;
  scanBar_->setRange(0, total);
  scanBar_->setValue(scanned);
  scanLabel_->setText(QString("正在扫描文件并检测加密类型…\n%1\n%2/%3")
      .arg(currentPath).arg(scanned).arg(total));
}

void FileWorkspace::onScanFinished(const QStringList& files, const QStringList& encryptedFiles) {
  scanning_ = false;
  if (!scanCanceled_.load()) {
    rowPaths_ = files;
    encryptedFiles_.clear();
    for (const QString& path : encryptedFiles) encryptedFiles_.insert(path);
    currentPage_ = 0;
    rebuildTable();
  }
  QDialog* dialog = scanDialog_;
  scanDialog_ = nullptr;
  if (dialog) {
    dialog->close();
    dialog->deleteLater();
  }
  optionsBox_->setEnabled(true);
  encryptButton_->setEnabled(true);
  decryptButton_->setEnabled(true);
}

void FileWorkspace::updatePager() {
  const int totalPages = qMax(1, (rowPaths_.size() + pageSize_ - 1) / pageSize_);
  currentPage_ = qBound(0, currentPage_, totalPages - 1);
  pagerWidget_->setVisible(rowPaths_.size() > pageSize_);
  pageLabel_->setText(QString("第 %1 / %2 页  共 %3 条")
      .arg(currentPage_ + 1).arg(totalPages).arg(rowPaths_.size()));
  previousPageButton_->setEnabled(currentPage_ > 0);
  nextPageButton_->setEnabled(currentPage_ + 1 < totalPages);
}

void FileWorkspace::previousPage() {
  if (currentPage_ <= 0) return;
  --currentPage_;
  rebuildTable();
}

void FileWorkspace::nextPage() {
  const int totalPages = qMax(1, (rowPaths_.size() + pageSize_ - 1) / pageSize_);
  if (currentPage_ + 1 >= totalPages) return;
  ++currentPage_;
  rebuildTable();
}

void FileWorkspace::changePageSize(int index) {
  pageSize_ = pageSizeCombo_->itemData(index).toInt();
  currentPage_ = 0;
  rebuildTable();
}

void FileWorkspace::fitColumnsToViewport() {
  auto* header = table_->horizontalHeader();
  const int viewportWidth = table_->viewport()->width();
  if (viewportWidth <= 0) return;
  int totalWidth = 0;
  for (int column = 0; column < table_->columnCount(); ++column)
    totalWidth += header->sectionSize(column);
  const QSignalBlocker blocker(header);
  if (totalWidth < viewportWidth) {
    header->resizeSection(1, header->sectionSize(1) + viewportWidth - totalWidth);
    return;
  }
  int excess = totalWidth - viewportWidth;
  const int pathWidth = header->sectionSize(1);
  const int pathTarget = qMax(header->minimumSectionSize(), pathWidth - excess);
  header->resizeSection(1, pathTarget);
  excess -= pathWidth - pathTarget;
  for (int column = table_->columnCount() - 1; column >= 0 && excess > 0; --column) {
    if (column == 1 || column == 4) continue;
    const int width = header->sectionSize(column);
    const int target = qMax(header->minimumSectionSize(), width - excess);
    header->resizeSection(column, target);
    excess -= width - target;
  }
}

bool FileWorkspace::eventFilter(QObject* watched, QEvent* event) {
  if (watched == table_ && event->type() == QEvent::Resize)
    QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  return QWidget::eventFilter(watched, event);
}

void FileWorkspace::updateFileProgress(const QString& path, int value) {
  const int index = rowPaths_.indexOf(path);
  const int pageStart = currentPage_ * pageSize_;
  if (index < pageStart || index >= pageStart + pageSize_) return;
  const int row = index - pageStart;
  if (auto* progress = qobject_cast<QProgressBar*>(table_->cellWidget(row, 4)))
    progress->setValue(qBound(0, value, 100));
}

void FileWorkspace::updateFileStatus(const QString& path, const QString& status) {
  const int index = rowPaths_.indexOf(path);
  const int pageStart = currentPage_ * pageSize_;
  if (index < pageStart || index >= pageStart + pageSize_) return;
  const int row = index - pageStart;
  if (QTableWidgetItem* item = table_->item(row, 5)) {
    item->setText(status);
    item->setToolTip(status);
  }
}

void FileWorkspace::updateOverallProgress(int completed, int total, qint64 elapsedMilliseconds) {
  taskCompleted_ = completed;
  taskElapsedMs_ = elapsedMilliseconds;
  const int percent = total > 0 ? qBound(0, completed * 100 / total, 100) : 0;
  totalProgress_->setValue(percent);
  QString estimate = "--:--";
  if (total > 0 && completed >= total) estimate = "即将完成";
  else if (completed > 0) {
    const qint64 remaining = elapsedMilliseconds * (total - completed) / completed;
    estimate = QTime(0, 0).addMSecs(static_cast<int>(remaining)).toString("HH:mm:ss");
  } else if (total > 0) estimate = "计算中";
  totalProgressLabel_->setText(QString("总进度 %1/%2（%3%） 预计 %4")
      .arg(completed).arg(total).arg(percent).arg(estimate));
}

void FileWorkspace::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasUrls()) {
    event->acceptProposedAction();
    setStyleSheet("background:#eaf2ff;");
  }
}

void FileWorkspace::dropEvent(QDropEvent* event) {
  setStyleSheet({});
  QStringList paths;
  for (const QUrl& url : event->mimeData()->urls()) {
    if (url.isLocalFile()) paths.append(url.toLocalFile());
  }
  applyPaths(paths);
  event->acceptProposedAction();
}

void FileWorkspace::addFiles() {
  QStringList files = QFileDialog::getOpenFileNames(this, "添加文件");
  applyPaths(files);
}

void FileWorkspace::addFolder() {
  QString folder = QFileDialog::getExistingDirectory(this, "添加文件夹");
  if (!folder.isEmpty()) applyPaths({folder});
}

void FileWorkspace::pastePaths() {
  QString text = QApplication::clipboard()->text();
  applyPaths(text.split(QRegularExpression("[\\r\\n]+"), Qt::SkipEmptyParts));
}

void FileWorkspace::clearList() {
  if (busy_) return;
  paths_.clear();
  rowPaths_.clear();
  table_->setRowCount(0);
  resumeAvailable_ = false;
  taskFiles_.clear();
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  encryptedFiles_.clear();
  cancelButton_->setText("停止");
  cancelButton_->setEnabled(false);
  cancelButton_->setStyleSheet("background:#f1f5f9;color:#94a3b8;padding:6px 12px;border:1px solid #e2e8f0;");
  totalProgress_->hide();
  totalProgressLabel_->hide();
}

QString FileWorkspace::selectedPassword(QByteArray& fingerprint) const {
  QString path = passwordCombo_->currentData().toString();
  if (path.isEmpty()) throw std::runtime_error("请选择密码文件。");
  fingerprint = PasswordService::fingerprint(path);
  return PasswordService::load(path);
}

void FileWorkspace::startEncrypt() { runTask(true); }
void FileWorkspace::startDecrypt() { runTask(false); }

void FileWorkspace::cancel() {
  if (resumeAvailable_) {
    resumeAvailable_ = false;
    runTask(lastEncrypt_, true);
    return;
  }
  cancelRequested_.store(true);
  appendLog("正在停止…");
}

void FileWorkspace::requestStop() {
  cancelRequested_.store(true);
  scanCanceled_.store(true);
}

void FileWorkspace::setBusy(bool busy) {
  busy_ = busy;
  encryptButton_->setEnabled(!busy);
  decryptButton_->setEnabled(!busy);
  cancelButton_->setEnabled(busy);
  cancelButton_->setText("停止");
  if (busy) {
    totalProgress_->show();
    totalProgressLabel_->show();
    cancelButton_->setStyleSheet("background:#059669;color:white;padding:6px 12px;");
  } else {
    cancelButton_->setStyleSheet("background:#f1f5f9;color:#94a3b8;padding:6px 12px;border:1px solid #e2e8f0;");
  }
  optionsBox_->setEnabled(!busy);
}

void FileWorkspace::appendLog(const QString& message) {
  log_->append(message);
  Logger::write(message);
}

void FileWorkspace::runTask(bool encrypt, bool resume) {
  if (!resume && paths_.isEmpty()) {
    QMessageBox::warning(this, "提示", "请先添加文件或文件夹。");
    return;
  }

  QStringList files;
  int startIndex = 0;
  int completedBefore = 0;
  qint64 elapsedBefore = 0;
  if (resume) {
    if (taskFiles_.isEmpty() || taskCompleted_ >= taskFiles_.size()) return;
    files = taskFiles_;
    startIndex = taskCompleted_;
    completedBefore = taskCompleted_;
    elapsedBefore = taskElapsedMs_;
  } else {
    files = rowPaths_;
    if (files.isEmpty()) {
      QMessageBox::warning(this, "提示", "没有可处理的文件。");
      return;
    }
    taskFiles_ = files;
    taskCompleted_ = 0;
    taskElapsedMs_ = 0;
    rebuildTable();
  }

  bool needsPassword = !encrypt;
  if (encrypt) {
    for (int index = startIndex; index < files.size(); ++index) {
      if (!EncryptTools::CryptoService::isWxEncryptedFile(files.at(index))) {
        needsPassword = true;
        break;
      }
    }
  }
  QByteArray fingerprint;
  QString password;
  if (needsPassword) {
    try {
      password = selectedPassword(fingerprint);
    } catch (const std::exception& error) {
      QMessageBox::warning(this, "提示", error.what());
      return;
    }
  }

  const bool inPlace = overwriteCheck_->isChecked();
  const bool randomName = randomNameCheck_->isChecked();
  QString suffix = suffixCombo_->currentText().trimmed();
  if (suffix.isEmpty()) suffix = ".enc2";
  else if (!suffix.startsWith('.')) suffix.prepend('.');
  const auto algorithm = algorithmCombo_->currentIndex() == 0
                           ? EncryptTools::Algorithm::AesGcm : EncryptTools::Algorithm::AesCbc;
  saveSettings();
  Logger::writeInternal(QString("Task started: mode=%1 algorithm=%2 suffix=%3 overwrite=%4 recursive=%5 random=%6 pageSize=%7 password=%8 resume=%9")
      .arg(encrypt ? "encrypt" : "decrypt").arg(algorithmCombo_->currentText()).arg(suffix)
      .arg(inPlace).arg(recursiveCheck_->isChecked()).arg(randomName).arg(pageSize_)
      .arg(passwordCombo_->currentData().toString()).arg(resume));
  lastEncrypt_ = encrypt;
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  appendLog(resume ? QString("继续任务：从第 %1/%2 个文件开始").arg(startIndex + 1).arg(files.size())
                   : encrypt ? "开始加密…" : "开始解密…");
  if (!resume && encrypt)
    appendLog(QString("加密参数: %1, 后缀: %2, 输出: %3")
        .arg(algorithmCombo_->currentText(), suffix, inPlace ? "覆盖原文件" : "新文件"));

  QThreadPool::globalInstance()->start([this, encrypt, files, startIndex, completedBefore,
                                        elapsedBefore, inPlace, randomName, suffix, algorithm,
                                        fingerprint, password] {
    try {
      EncryptTools::CryptoService crypto;
      QElapsedTimer elapsedTimer;
      elapsedTimer.start();
      auto reportOverall = [&](int done) {
        emit overallProgressChanged(done, files.size(), elapsedBefore + elapsedTimer.elapsed());
      };
      reportOverall(completedBefore);
      int completed = completedBefore;
      int skipped = 0;
      for (int index = startIndex; index < files.size(); ++index) {
        const QString& file = files.at(index);
        if (cancelRequested_.load()) {
          for (int remaining = index; remaining < files.size(); ++remaining)
            emit fileStatusChanged(files.at(remaining), "已停止");
          emit logMessage("任务已停止。");
          reportOverall(index);
          break;
        }

        const bool alreadyEncrypted = EncryptTools::CryptoService::isWxEncryptedFile(file);
        if (encrypt && alreadyEncrypted) {
          emit fileProgressChanged(file, 100);
          emit fileStatusChanged(file, "已加密-跳过");
          emit logMessage(QString("已加密文件跳过: %1").arg(file));
          ++completed;
          reportOverall(index + 1);
          continue;
        }
        if (!encrypt && !alreadyEncrypted) {
          emit fileProgressChanged(file, 100);
          emit fileStatusChanged(file, "跳过");
          ++skipped;
          reportOverall(index + 1);
          continue;
        }

        emit fileStatusChanged(file, "处理中");
        emit fileProgressChanged(file, 0);
        const qint64 fileSize = QFileInfo(file).size();
        qint64 fileProcessed = 0;
        auto reportProgress = [&](qint64 bytes) {
          fileProcessed += bytes;
          const int value = fileSize > 0
                              ? static_cast<int>(qMin<qint64>(100, fileProcessed * 100 / fileSize))
                              : 0;
          emit fileProgressChanged(file, value);
        };

        const QString output = outputPath(file, encrypt, inPlace, suffix, randomName);
        emit logMessage(QString("%1: %2").arg(encrypt ? "加密" : "解密", file));
        try {
          if (encrypt) {
            crypto.encryptFile(file, output, algorithm, password,
                               EncryptTools::CryptoService::DefaultIterations,
                               EncryptTools::CryptoService::DefaultKeySizeBits, fingerprint,
                               reportProgress, {}, [this] { return cancelRequested_.load(); });
          } else {
            crypto.decryptFile(file, output, password, fingerprint, reportProgress, {},
                               [this] { return cancelRequested_.load(); });
          }
          if (inPlace && !replaceFileAtomically(output, file))
            throw std::runtime_error("替换原文件失败。");
          emit logMessage(QString("输出: %1").arg(output));
          emit fileProgressChanged(file, 100);
          emit fileStatusChanged(file, "已完成");
          ++completed;
          reportOverall(index + 1);
        } catch (const std::exception& error) {
          if (cancelRequested_.load()) {
            QFile::remove(output);
            emit fileStatusChanged(file, "已停止");
            emit logMessage(QString("已停止: %1").arg(file));
            reportOverall(index);
            break;
          }
          emit fileStatusChanged(file, "失败");
          emit logMessage(QString("失败: %1 (%2)").arg(file, error.what()));
          reportOverall(index + 1);
        }
      }
      if (!cancelRequested_.load()) {
        emit logMessage(QString("处理完成：%1，跳过：%2，总计：%3")
                          .arg(completed).arg(skipped).arg(files.size()));
        reportOverall(files.size());
      }
    } catch (const std::exception& error) {
      emit logMessage(QString("任务失败: %1").arg(error.what()));
    }
    emit taskFinished();
  });
}
