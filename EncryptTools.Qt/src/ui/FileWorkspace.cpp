#include "FileWorkspace.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QDialog>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSaveFile>
#include <QScrollBar>
#include <QStyleOptionProgressBar>
#include <QStyledItemDelegate>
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

#include <cmath>
#include <limits>
#include <stdexcept>
#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "core/AppPaths.h"
#include "core/CryptoService.h"
#include "core/Logger.h"
#include "core/PasswordService.h"

namespace {
double systemCpuLoad() {
#ifdef Q_OS_WIN
  static FILETIME previousIdle{};
  static FILETIME previousKernel{};
  static FILETIME previousUser{};
  static bool initialized = false;
  FILETIME idle{};
  FILETIME kernel{};
  FILETIME user{};
  if (!GetSystemTimes(&idle, &kernel, &user)) return -1.0;
  auto value = [](const FILETIME& time) {
    return (static_cast<quint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
  };
  const quint64 idleTime = value(idle);
  const quint64 kernelTime = value(kernel);
  const quint64 userTime = value(user);
  if (initialized) {
    const quint64 idleDelta = idleTime - value(previousIdle);
    const quint64 totalDelta = (kernelTime - value(previousKernel)) +
        (userTime - value(previousUser));
    if (totalDelta > 0) {
      const double load = 1.0 - static_cast<double>(idleDelta) / totalDelta;
      previousIdle = idle;
      previousKernel = kernel;
      previousUser = user;
      return qBound(0.0, load, 1.0);
    }
  }
  previousIdle = idle;
  previousKernel = kernel;
  previousUser = user;
  initialized = true;
#endif
  return -1.0;
}

struct TaskTimingSample {
  qint64 bytes = 0;
  qint64 durationMs = 0;
  double cpuLoad = -1.0;
};

class TaskEtaEstimator {
public:
  void addSample(qint64 bytes, qint64 durationMs, double cpuLoad) {
    if (durationMs <= 0) return;
    samples_.append({bytes, durationMs, cpuLoad});
    while (samples_.size() > 24) samples_.removeFirst();
  }

  qint64 remainingMs(qint64 remainingBytes, int remainingFiles,
                     qint64 currentRemainingBytes, bool currentActive,
                     qint64 currentProcessedBytes = 0, qint64 currentElapsedMs = 0,
                     double currentCpuLoad = -1.0) const {
    if (samples_.size() < 2) return -1;

    double millisecondsPerByte = 0.0;
    double overheadMilliseconds = 0.0;
    if (samples_.size() >= 2) {
      double weightSum = 0.0;
      double meanBytes = 0.0;
      double meanDuration = 0.0;
      for (int index = 0; index < samples_.size(); ++index) {
        const TaskTimingSample& sample = samples_.at(index);
        double weight = std::exp(-(samples_.size() - 1 - index) / 8.0);
        if (currentCpuLoad >= 0.0 && sample.cpuLoad >= 0.0)
          weight *= std::exp(-std::abs(sample.cpuLoad - currentCpuLoad) / 0.35);
        weightSum += weight;
        meanBytes += sample.bytes * weight;
        meanDuration += sample.durationMs * weight;
      }
      meanBytes /= weightSum;
      meanDuration /= weightSum;
      double covariance = 0.0;
      double variance = 0.0;
      for (int index = 0; index < samples_.size(); ++index) {
        const TaskTimingSample& sample = samples_.at(index);
        double weight = std::exp(-(samples_.size() - 1 - index) / 8.0);
        if (currentCpuLoad >= 0.0 && sample.cpuLoad >= 0.0)
          weight *= std::exp(-std::abs(sample.cpuLoad - currentCpuLoad) / 0.35);
        const double byteDelta = sample.bytes - meanBytes;
        covariance += weight * byteDelta * (sample.durationMs - meanDuration);
        variance += weight * byteDelta * byteDelta;
      }
      if (variance > 1.0) {
        millisecondsPerByte = covariance / variance;
        overheadMilliseconds = meanDuration - millisecondsPerByte * meanBytes;
      } else if (meanBytes > 0.0) {
        millisecondsPerByte = meanDuration / meanBytes;
      }
    } else {
      const TaskTimingSample& sample = samples_.constFirst();
      if (sample.bytes > 0) millisecondsPerByte = sample.durationMs / sample.bytes;
    }

    if (!qIsFinite(millisecondsPerByte) || millisecondsPerByte <= 0.0)
      millisecondsPerByte = 0.0;
    if (!qIsFinite(overheadMilliseconds) || overheadMilliseconds < 0.0)
      overheadMilliseconds = 0.0;
    if (millisecondsPerByte <= 0.0 && overheadMilliseconds <= 0.0) return -1;

    double estimate = remainingBytes * millisecondsPerByte +
        qMax(0, remainingFiles) * overheadMilliseconds;
    if (currentActive) {
      const qint64 remainingCurrentBytes = qMax<qint64>(0, currentRemainingBytes);
      if (currentElapsedMs >= 250 && currentProcessedBytes > 0) {
        const double currentRate = static_cast<double>(currentProcessedBytes) / currentElapsedMs;
        const double modelRate = millisecondsPerByte > 0.0 ? 1.0 / millisecondsPerByte : 0.0;
        const double blendedRate = modelRate > 0.0
            ? 0.45 * modelRate + 0.55 * currentRate
            : currentRate;
        if (blendedRate > 0.0) estimate += remainingCurrentBytes / blendedRate;
      } else {
        estimate += remainingCurrentBytes * millisecondsPerByte;
      }
    }
    if (!qIsFinite(estimate) || estimate < 0.0) return -1;
    return qBound<qint64>(0, static_cast<qint64>(estimate),
        static_cast<qint64>(std::numeric_limits<int>::max()));
  }

private:
  QVector<TaskTimingSample> samples_;
};

QString sizeText(qint64 bytes) {
  if (bytes < 1024) return QString("%1 B").arg(bytes);
  if (bytes < 1024 * 1024) return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
  if (bytes < 1024LL * 1024 * 1024) return QString("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1);
  return QString("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

QString completedTypeText(const QString& status, bool encrypt) {
  if (status == "已完成") return encrypt ? "已加密" : "已解密";
  if (status == "已加密-跳过") return "已加密";
  if (status == "跳过") return "已解密";
  return {};
}

bool hasEncryptionSuffix(const QString& path, const QString& suffix) {
  const QString fileName = QFileInfo(path).fileName();
  auto endsWith = [&fileName](const QString& candidate) {
    return !candidate.isEmpty() && fileName.endsWith(candidate, Qt::CaseInsensitive);
  };
  return endsWith(suffix) || endsWith(".enc1") || endsWith(".enc2");
}

class ProgressBarDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    QStyledItemDelegate::paint(painter, option, index);
    const int value = qBound(0, index.data(Qt::UserRole).toInt(), 100);
    QStyleOptionProgressBar progressOption;
    progressOption.initFrom(option.widget);
    progressOption.rect = option.rect.adjusted(4, 3, -4, -3);
    progressOption.minimum = 0;
    progressOption.maximum = 100;
    progressOption.progress = value;
    progressOption.textVisible = true;
    progressOption.text = QString("%1%").arg(value);
    progressOption.state |= QStyle::State_Horizontal;
    QApplication::style()->drawControl(QStyle::CE_ProgressBar, &progressOption, painter);
  }
};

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

bool filesIdentical(const QString& firstPath, const QString& secondPath) {
  QFile first(firstPath);
  QFile second(secondPath);
  if (!first.open(QIODevice::ReadOnly) || !second.open(QIODevice::ReadOnly)) return false;
  if (first.size() != second.size()) return false;
  while (!first.atEnd()) {
    const QByteArray firstBlock = first.read(64 * 1024);
    const QByteArray secondBlock = second.read(64 * 1024);
    if (firstBlock != secondBlock) return false;
  }
  return true;
}

bool removeFileAllowingReadOnly(const QString& path) {
  QFile file(path);
  if (!file.exists()) return true;
  if (file.remove()) return true;

  const QFile::Permissions originalPermissions = file.permissions();
  const QFile::Permissions writablePermissions = originalPermissions |
      QFileDevice::WriteOwner | QFileDevice::WriteUser |
      QFileDevice::WriteGroup | QFileDevice::WriteOther;
  if (!file.setPermissions(writablePermissions)) return false;
  Logger::writeInternal(QString("Cleared read-only attribute before deleting: %1").arg(path));
  if (file.remove()) return true;
  file.setPermissions(originalPermissions);
  return false;
}

QString decryptedDestinationPath(const QString& source, const QString& suffix) {
  QFileInfo info(source);
  const QString originalName = EncryptTools::CryptoService::originalFileName(source);
  if (!originalName.isEmpty()) return info.absolutePath() + "/" + originalName;
  QString fileName = info.fileName();
  auto stripSuffix = [&fileName](const QString& candidate) {
    if (candidate.isEmpty() || !fileName.endsWith(candidate, Qt::CaseInsensitive)) return false;
    fileName.chop(candidate.size());
    return true;
  };
  if (!stripSuffix(suffix)) {
    if (!stripSuffix(".enc1")) stripSuffix(".enc2");
  }
  if (fileName.isEmpty() || fileName == info.fileName())
    return info.absoluteFilePath() + ".decrypted";
  return info.absolutePath() + "/" + fileName;
}

QString outputPath(const QString& source, bool encrypt, bool inPlace, const QString& suffix, bool randomName) {
  QFileInfo info(source);
  if (!inPlace) {
    if (!encrypt) {
      const QString base = decryptedDestinationPath(source, suffix);
      QString candidate = base;
      int index = 1;
      while (QFileInfo::exists(candidate)) candidate = base + QString("_%1").arg(index++);
      return candidate;
    }
  }
  if (encrypt) {
    QString name = randomName ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                              : info.fileName();
    if (!randomName && !suffix.isEmpty()) {
      while (name.endsWith(suffix, Qt::CaseInsensitive)) name.chop(suffix.size());
      if (name.isEmpty()) name = info.fileName();
      name.append(suffix);
      if (name == info.fileName())
        return inPlace ? source + ".encrypting.tmp" : source + ".encrypted";
    }
    return info.absolutePath() + "/" + name;
  }
  return source + ".decrypting.tmp";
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
  suffixCombo_->setToolTip("加密输出后缀，例如选择 .enc2 后：原文.txt → 原文.txt.enc2");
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
  overwriteCheck_->setToolTip("加密：生成原文件名加所选后缀的新文件，并删除原文件；解密：替换原文件。");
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
  completionLabel_ = new QLabel(this);
  completionLabel_->setText("✓ 已完成");
  completionLabel_->setStyleSheet("color:#16a34a;font-weight:600;padding:6px 4px;");
  completionLabel_->hide();
  fileCountLabel_ = new QLabel(this);
  fileCountLabel_->setStyleSheet(
    "color:#334155;font-size:12px;font-weight:600;padding:6px 10px;"
    "background:#f1f5f9;border-radius:6px;");
  fileCountLabel_->setText("已加密 0/0 · 未加密 0");
  fileCountLabel_->setMinimumWidth(170);
  fileCountLabel_->hide();
  actionLayout->addWidget(encryptButton_);
  actionLayout->addWidget(decryptButton_);
  actionLayout->addWidget(cancelButton_);
  actionLayout->addWidget(completionLabel_);
  actionLayout->addWidget(fileCountLabel_);
  actionLayout->addStretch();
  auto* progressLayout = new QHBoxLayout;
  progressLayout->setContentsMargins(0, 0, 0, 0);
  progressLayout->setSpacing(8);
  taskStateLabel_ = new QLabel(this);
  taskStateLabel_->setStyleSheet("color:#2563eb;font-size:12px;font-weight:600;padding:2px 0;");
  taskStateLabel_->hide();
  totalProgress_ = new QProgressBar(this);
  totalProgress_->setRange(0, 100);
  totalProgress_->setValue(0);
  totalProgress_->setTextVisible(true);
  totalProgress_->setFixedWidth(140);
  totalProgress_->setFixedHeight(20);
  totalProgressLabel_ = new QLabel("总进度 0/0（0%） 预计 --:--", this);
  totalProgressLabel_->setMinimumWidth(360);
  totalProgressLabel_->setStyleSheet("color:#64748b;font-size:12px;");
  totalProgress_->hide();
  totalProgressLabel_->hide();
  progressLayout->addWidget(taskStateLabel_);
  progressLayout->addWidget(totalProgress_);
  progressLayout->addWidget(totalProgressLabel_);
  progressLayout->addStretch();
  mainLayout->addLayout(actionLayout);
  mainLayout->addLayout(progressLayout);
  connect(encryptButton_, &QPushButton::clicked, this, &FileWorkspace::startEncrypt);
  connect(decryptButton_, &QPushButton::clicked, this, &FileWorkspace::startDecrypt);
  connect(cancelButton_, &QPushButton::clicked, this, &FileWorkspace::cancel);

  auto* tablePage = new QWidget(this);
  auto* tablePageLayout = new QVBoxLayout(tablePage);
  tablePageLayout->setContentsMargins(0, 0, 0, 0);
  tablePageLayout->setSpacing(4);
  table_ = new QTableWidget(0, 6, tablePage);
  table_->setItemDelegateForColumn(4, new ProgressBarDelegate(table_));
  table_->setHorizontalHeaderLabels({"名称", "路径", "大小", "类型", "进度", "状态"});
  table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  auto* horizontalHeader = table_->horizontalHeader();
  horizontalHeader->setTextElideMode(Qt::ElideNone);
  horizontalHeader->setFixedHeight(34);
  horizontalHeader->setStretchLastSection(false);
  horizontalHeader->setMinimumSectionSize(56);
  horizontalHeader->setSectionResizeMode(0, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(1, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(2, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(3, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(4, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(5, QHeaderView::Interactive);
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setContextMenuPolicy(Qt::CustomContextMenu);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setFocusPolicy(Qt::NoFocus);
  table_->setWordWrap(false);
  table_->setAlternatingRowColors(true);
  table_->setTextElideMode(Qt::ElideRight);
  table_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
  table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  connect(horizontalHeader, &QHeaderView::sectionResized, this,
          [this](int, int, int) { updateColumnWeights(); });
  table_->setStyleSheet(
    "QTableWidget { outline: 0; border: 1px solid #e2e8f0; }"
    "QTableWidget { alternate-background-color: #fafafa; }"
    "QTableWidget::item:focus { border: none; outline: 0; }"
    "QTableWidget::item:selected { background: #e5e5e5; color: #111827; }"
    "QHeaderView::section { background: #f8fafc; border: 0; border-right: 1px solid #cbd5e1; border-bottom: 1px solid #e5e5e5; padding: 8px; font-size: 13px; font-weight: 600; }"
    "QHeaderView::section:last { border-right: 0; }");
  table_->setMinimumSize(360, 200);
  table_->setColumnWidth(0, 160);
  table_->setColumnWidth(1, 220);
  table_->setColumnWidth(2, 70);
  table_->setColumnWidth(3, 70);
  table_->setColumnWidth(4, 120);
  table_->setColumnWidth(5, 120);
  table_->installEventFilter(this);
  table_->viewport()->installEventFilter(this);
  horizontalHeader->viewport()->installEventFilter(this);
  connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
    const QModelIndex index = table_->indexAt(position);
    if (!index.isValid()) return;
    table_->setCurrentIndex(index);
    QMenu menu(this);
    QAction* copyCellAction = menu.addAction("复制显示内容");
    QAction* copyRowAction = menu.addAction("复制整行");
    QAction* selectedAction = menu.exec(table_->viewport()->mapToGlobal(position));
    if (selectedAction == copyCellAction)
      copyCellText(index.row(), index.column());
    else if (selectedAction == copyRowAction)
      copyRowText(index.row());
  });
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  tablePageLayout->addWidget(table_, 1);

  pagerWidget_ = new QWidget(tablePage);
  auto* pager = new QHBoxLayout(pagerWidget_);
  pager->setContentsMargins(0, 0, 0, 0);
  pager->setSpacing(8);
  previousPageButton_ = new QPushButton("上一页", tablePage);
  nextPageButton_ = new QPushButton("下一页", tablePage);
  pageSizeCombo_ = new QComboBox(tablePage);
  pageSizeCombo_->addItem("100 条/页", 100);
  pageSizeCombo_->addItem("500 条/页", 500);
  pageSizeCombo_->addItem("1000 条/页", 1000);
  pageSizeCombo_->addItem("3000 条/页", 3000);
  pageSizeCombo_->addItem("5000 条/页", 5000);
  pageSizeCombo_->setCurrentIndex(0);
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
  connect(this, &FileWorkspace::filePathChanged, this, &FileWorkspace::updateFilePath);
  connect(this, &FileWorkspace::overallProgressChanged, this, &FileWorkspace::updateOverallProgress);
  connect(this, &FileWorkspace::scanProgressChanged, this, &FileWorkspace::onScanProgress);
  connect(this, &FileWorkspace::scanFinished, this, &FileWorkspace::onScanFinished);
  connect(this, &FileWorkspace::taskFinished, this, [this] {
    setBusy(false);
    taskStateLabel_->hide();
    updateFileCounts();
    fileCountLabel_->hide();
    bool hasFailure = false;
    for (const auto& state : fileStates_) {
      if (state.second == "失败") {
        hasFailure = true;
        break;
      }
    }
    completionLabel_->setVisible(!cancelRequested_.load() && !hasFailure);
    if (!cancelRequested_.load() && !hasFailure) {
      const int completedCount = completedTaskFileCount();
      totalProgressLabel_->setText(QString("总进度 %1/%2（100%） 已完成")
          .arg(completedCount).arg(taskFiles_.size()));
    }
    if (!cancelRequested_.load()) QFile::remove(AppPaths::taskProgressPath());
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
      totalProgressLabel_->show();
    }
    if (!cancelRequested_.load() && !hasFailure) refreshWorkspaceAfterTask();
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

bool FileWorkspace::hasActiveTask() const {
  return busy_;
}

bool FileWorkspace::hasPreviewFiles() const {
  return !rowPaths_.isEmpty();
}

bool FileWorkspace::saveTaskProgress(const QString& filePath) const {
  if (taskFiles_.isEmpty() && rowPaths_.isEmpty()) return false;
  const QStringList files = taskFiles_.isEmpty() ? rowPaths_ : taskFiles_;

  QJsonObject root;
  root["version"] = 1;
  root["savedAt"] = QDateTime::currentDateTime().toString(Qt::ISODate);
  root["taskStarted"] = !taskFiles_.isEmpty();
  root["resumeAvailable"] = resumeAvailable_;
  root["mode"] = lastEncrypt_ ? "encrypt" : "decrypt";
  root["algorithm"] = algorithmCombo_->currentIndex();
  root["suffix"] = suffixCombo_->currentText().trimmed();
  root["overwrite"] = overwriteCheck_->isChecked();
  root["recursive"] = recursiveCheck_->isChecked();
  root["randomName"] = randomNameCheck_->isChecked();
  root["pageSize"] = pageSize_;
  root["passwordPath"] = passwordCombo_->currentData().toString();
  root["completed"] = taskCompleted_;
  root["elapsedMs"] = taskElapsedMs_;
  root["currentPage"] = currentPage_;
  root["paths"] = QJsonArray::fromStringList(paths_);
  root["files"] = QJsonArray::fromStringList(files);
  QJsonArray fileSizes;
  for (qint64 fileSize : taskFileSizes_) fileSizes.append(fileSize);
  root["fileSizes"] = fileSizes;

  QJsonArray encryptedFiles;
  for (const QString& path : encryptedFiles_) encryptedFiles.append(path);
  root["encryptedFiles"] = encryptedFiles;
  QJsonArray decryptedFiles;
  for (const QString& path : decryptedFiles_) decryptedFiles.append(path);
  root["decryptedFiles"] = decryptedFiles;

  QJsonArray states;
  for (int index = 0; index < files.size(); ++index) {
    const auto state = fileStates_.value(index, qMakePair(0, QString("待处理")));
    QJsonObject stateObject;
    stateObject["progress"] = state.first;
    stateObject["status"] = state.second;
    states.append(stateObject);
  }
  root["states"] = states;

  QSaveFile output(filePath);
  if (!output.open(QIODevice::WriteOnly)) return false;
  const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
  if (output.write(payload) != payload.size()) return false;
  if (!output.commit()) return false;
  Logger::writeInternal(QString("Task progress saved: %1").arg(filePath));
  return true;
}

bool FileWorkspace::loadTaskProgress(const QString& filePath) {
  QFile input(filePath);
  if (!input.open(QIODevice::ReadOnly)) return false;
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(input.readAll(), &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isObject()) return false;
  const QJsonObject root = document.object();
  if (root.value("version").toInt() != 1) return false;

  const QJsonArray filesArray = root.value("files").toArray();
  if (filesArray.isEmpty()) return false;
  QStringList files;
  for (const QJsonValue& value : filesArray) {
    const QString path = value.toString();
    if (!path.isEmpty()) files.append(path);
  }
  if (files.isEmpty()) return false;

  QVector<qint64> fileSizes;
  for (const QJsonValue& value : root.value("fileSizes").toArray())
    fileSizes.append(value.toVariant().toLongLong());
  if (fileSizes.size() != files.size()) {
    fileSizes.clear();
    for (const QString& path : files) fileSizes.append(QFileInfo(path).size());
  }

  QHash<int, QPair<int, QString>> states;
  const QJsonArray statesArray = root.value("states").toArray();
  for (int index = 0; index < files.size() && index < statesArray.size(); ++index) {
    const QJsonObject stateObject = statesArray.at(index).toObject();
    states.insert(index, qMakePair(qBound(0, stateObject.value("progress").toInt(), 100),
        stateObject.value("status").toString("待处理")));
  }

  QStringList paths;
  for (const QJsonValue& value : root.value("paths").toArray())
    paths.append(value.toString());
  QSet<QString> encryptedFiles;
  for (const QJsonValue& value : root.value("encryptedFiles").toArray())
    encryptedFiles.insert(value.toString());
  QSet<QString> decryptedFiles;
  for (const QJsonValue& value : root.value("decryptedFiles").toArray())
    decryptedFiles.insert(value.toString());

  QSignalBlocker algorithmBlocker(algorithmCombo_);
  QSignalBlocker suffixBlocker(suffixCombo_);
  QSignalBlocker overwriteBlocker(overwriteCheck_);
  QSignalBlocker recursiveBlocker(recursiveCheck_);
  QSignalBlocker randomNameBlocker(randomNameCheck_);
  QSignalBlocker pageSizeBlocker(pageSizeCombo_);
  QSignalBlocker passwordBlocker(passwordCombo_);

  algorithmCombo_->setCurrentIndex(qBound(0, root.value("algorithm").toInt(), 1));
  QString suffix = root.value("suffix").toString(".enc2");
  if (suffix.isEmpty()) suffix = ".enc2";
  if (suffixCombo_->findText(suffix) < 0) suffixCombo_->addItem(suffix);
  suffixCombo_->setCurrentText(suffix);
  overwriteCheck_->setChecked(root.value("overwrite").toBool(true));
  recursiveCheck_->setChecked(root.value("recursive").toBool(true));
  randomNameCheck_->setChecked(root.value("randomName").toBool(false));
  pageSize_ = qMax(1, root.value("pageSize").toInt(100));
  const int pageIndex = pageSizeCombo_->findData(pageSize_);
  if (pageIndex >= 0) pageSizeCombo_->setCurrentIndex(pageIndex);
  const QString passwordPath = root.value("passwordPath").toString();
  int passwordIndex = passwordCombo_->findData(passwordPath);
  if (passwordIndex < 0 && !passwordPath.isEmpty()) {
    passwordCombo_->addItem(QFileInfo(passwordPath).fileName(), passwordPath);
    passwordIndex = passwordCombo_->count() - 1;
  }
  if (passwordIndex >= 0) passwordCombo_->setCurrentIndex(passwordIndex);

  paths_ = paths;
  rowPaths_ = files;
  encryptedFiles_ = encryptedFiles;
  decryptedFiles_ = decryptedFiles;
  const bool taskStarted = root.value("taskStarted").toBool(true);
  taskFiles_ = taskStarted ? files : QStringList{};
  taskFileSizes_ = fileSizes;
  fileStates_ = states;
  taskCompleted_ = qBound(0, root.value("completed").toInt(), files.size());
  taskElapsedMs_ = qMax<qint64>(0, root.value("elapsedMs").toVariant().toLongLong());
  currentPage_ = qBound(0, root.value("currentPage").toInt(),
      qMax(0, (files.size() - 1) / pageSize_));
  lastEncrypt_ = root.value("mode").toString("encrypt") != "decrypt";
  resumeAvailable_ = taskStarted && taskCompleted_ < files.size();
  cancelRequested_.store(false);
  setBusy(false);
  rebuildTable();
  updatePager();
  updateFileCounts();
  fileCountLabel_->show();
  if (taskStarted) {
    totalProgress_->show();
    totalProgressLabel_->show();
    qint64 totalBytes = 0;
    qint64 completedBytes = 0;
    for (int index = 0; index < taskFiles_.size(); ++index) {
      const qint64 fileSize = taskFileSizes_.value(index, 0);
      totalBytes += fileSize;
      const auto stateIt = fileStates_.constFind(index);
      if (stateIt == fileStates_.cend()) {
        if (index < taskCompleted_) completedBytes += fileSize;
        continue;
      }
      const int progress = stateIt->first;
      const QString& status = stateIt->second;
      const bool completed = status == "已完成" ||
          (lastEncrypt_ && status == "已加密-跳过") ||
          (!lastEncrypt_ && status == "跳过");
      if (completed) {
        completedBytes += fileSize;
      } else if (status == "已停止" || status == "处理中") {
        completedBytes += fileSize * progress / 100;
      }
    }
    updateOverallProgress(taskCompleted_, taskFiles_.size(), completedBytes,
        totalBytes, taskElapsedMs_, -1);
  } else {
    totalProgress_->hide();
    totalProgressLabel_->hide();
  }

  bool hasFailure = false;
  for (const auto& state : fileStates_) {
    if (state.second == "失败") {
      hasFailure = true;
      break;
    }
  }
  completionLabel_->setVisible(taskStarted && !resumeAvailable_ && !hasFailure);
  if (resumeAvailable_) {
    cancelButton_->setText("继续");
    cancelButton_->setEnabled(true);
    cancelButton_->setStyleSheet("background:#059669;color:white;padding:6px 12px;");
  } else if (taskStarted) {
    QFile::remove(filePath);
  }
  if (taskStarted) {
    appendLog(QString("已加载未完成任务：%1/%2，点击“继续”恢复执行。")
        .arg(taskCompleted_).arg(taskFiles_.size()));
  } else {
    appendLog(QString("已加载文件列表：共 %1 个文件。").arg(files.size()));
  }
  saveSettings();
  Logger::writeInternal(QString("Task progress loaded: %1").arg(filePath));
  return true;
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
    const auto state = fileStates_.value(start + row, qMakePair(0, QString("待处理")));
    const QString completedType = completedTypeText(state.second, lastEncrypt_);
    const QString typeText = completedType.isEmpty()
        ? (encryptedFiles_.contains(path) ? "已加密"
           : (decryptedFiles_.contains(path) ? "已解密" : "文件"))
        : completedType;
    table_->setItem(row, 3, new QTableWidgetItem(typeText));
    table_->item(row, 3)->setToolTip(typeText);
    table_->setItem(row, 5, new QTableWidgetItem(state.second));
    table_->item(row, 5)->setToolTip(state.second);
    auto* progressItem = new QTableWidgetItem;
    progressItem->setData(Qt::UserRole, state.first);
    table_->setItem(row, 4, progressItem);
  }
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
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
    decryptedFiles_.clear();
    fileStates_.clear();
    for (const QString& path : encryptedFiles) encryptedFiles_.insert(path);
    const QString suffix = suffixCombo_->currentText().trimmed();
    for (const QString& path : files) {
      if (!encryptedFiles_.contains(path) && hasEncryptionSuffix(path, suffix))
        decryptedFiles_.insert(path);
    }
    currentPage_ = 0;
    rebuildTable();
    updateFileCounts();
    fileCountLabel_->show();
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
  if (fittingColumns_ || !table_) return;
  auto* header = table_->horizontalHeader();
  const int viewportWidth = table_->viewport()->width();
  if (viewportWidth <= 0) return;
  const int columnCount = table_->columnCount();
  if (columnCount <= 0) return;
  const int minimumWidth = qMin(56, qMax(20, viewportWidth / columnCount));
  if (header->minimumSectionSize() != minimumWidth)
    header->setMinimumSectionSize(minimumWidth);

  qreal totalWeight = 0.0;
  for (int column = 0; column < columnCount; ++column)
    totalWeight += qMax<qreal>(1.0, columnWeights_.value(column, 1.0));

  QVector<int> widths(columnCount);
  int assignedWidth = 0;
  for (int column = 0; column < columnCount; ++column) {
    const qreal weight = qMax<qreal>(1.0, columnWeights_.value(column, 1.0));
    widths[column] = qMax(minimumWidth,
        static_cast<int>(qRound(viewportWidth * weight / totalWeight)));
    assignedWidth += widths[column];
  }

  int difference = viewportWidth - assignedWidth;
  if (difference > 0) {
    int targetColumn = 0;
    for (int column = 1; column < columnCount; ++column) {
      if (columnWeights_.value(column, 1.0) > columnWeights_.value(targetColumn, 1.0))
        targetColumn = column;
    }
    widths[targetColumn] += difference;
  } else {
    while (difference < 0) {
      int donorColumn = -1;
      for (int column = 0; column < columnCount; ++column) {
        if (widths[column] <= minimumWidth) continue;
        if (donorColumn < 0 || widths[column] > widths[donorColumn])
          donorColumn = column;
      }
      if (donorColumn < 0) break;
      const int reduction = qMin(-difference, widths[donorColumn] - minimumWidth);
      widths[donorColumn] -= reduction;
      difference += reduction;
    }
  }

  const QSignalBlocker blocker(header);
  fittingColumns_ = true;
  for (int column = 0; column < columnCount; ++column)
    header->resizeSection(column, widths.at(column));
  fittingColumns_ = false;
  if (table_->horizontalScrollBar()) table_->horizontalScrollBar()->setValue(0);
  header->setOffset(0);
  table_->viewport()->update();
  updateColumnWeights();
}

void FileWorkspace::updateColumnWeights() {
  if (!table_) return;
  auto* header = table_->horizontalHeader();
  const int columnCount = qMin(table_->columnCount(), columnWeights_.size());
  for (int column = 0; column < columnCount; ++column)
    columnWeights_[column] = qMax(1, header->sectionSize(column));
}

void FileWorkspace::updateFileCounts() {
  if (!taskFiles_.isEmpty()) {
    const int completedCount = completedTaskFileCount();
    const int totalCount = taskFiles_.size();
    const int remainingCount = qMax(0, totalCount - completedCount);
    if (lastEncrypt_) {
      fileCountLabel_->setText(QString("已加密 %1/%2 · 未加密 %3")
          .arg(completedCount).arg(totalCount).arg(remainingCount));
      fileCountLabel_->setToolTip(QString("未加密：%1").arg(remainingCount));
    } else {
      fileCountLabel_->setText(QString("已解密 %1/%2 · 未解密 %3")
          .arg(completedCount).arg(totalCount).arg(remainingCount));
      fileCountLabel_->setToolTip(QString("未解密：%1").arg(remainingCount));
    }
    return;
  }

  int encryptedCount = 0;
  for (const QString& path : rowPaths_) {
    if (encryptedFiles_.contains(path)) ++encryptedCount;
  }
  const int totalCount = rowPaths_.size();
  const int unencryptedCount = qMax(0, totalCount - encryptedCount);
  fileCountLabel_->setText(QString("已加密 %1/%2 · 未加密 %3")
      .arg(encryptedCount).arg(totalCount).arg(unencryptedCount));
  fileCountLabel_->setToolTip(QString("未加密：%1").arg(unencryptedCount));
}

void FileWorkspace::refreshWorkspaceAfterTask() {
  if (paths_.isEmpty()) return;
  const QString suffix = suffixCombo_->currentText().trimmed();
  const bool randomName = randomNameCheck_->isChecked();
  QStringList refreshedFiles;
  QStringList refreshedRoots;
  QSet<QString> seenFiles;
  auto appendFile = [&](const QString& path) {
    if (!seenFiles.contains(path)) {
      seenFiles.insert(path);
      refreshedFiles.append(path);
    }
  };

  for (const QString& root : paths_) {
    const QFileInfo info(root);
    if (info.isDir()) {
      refreshedRoots.append(root);
      for (const QString& path : discover({root}, recursiveCheck_->isChecked()))
        appendFile(path);
    } else if (info.isFile()) {
      refreshedRoots.append(root);
      appendFile(root);
    } else {
      const QString candidate = lastEncrypt_
          ? outputPath(root, true, true, suffix, randomName)
          : decryptedDestinationPath(root, suffix);
      if (QFileInfo::exists(candidate)) {
        refreshedRoots.append(candidate);
        appendFile(candidate);
      }
    }
  }

  paths_ = refreshedRoots;
  rowPaths_ = refreshedFiles;
  encryptedFiles_.clear();
  decryptedFiles_.clear();
  for (const QString& path : rowPaths_) {
    if (EncryptTools::CryptoService::isWxEncryptedFile(path))
      encryptedFiles_.insert(path);
    else if (hasEncryptionSuffix(path, suffix))
      decryptedFiles_.insert(path);
  }
  fileStates_.clear();
  taskFiles_.clear();
  taskFileSizes_.clear();
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  currentPage_ = 0;
  resumeAvailable_ = false;
  rebuildTable();
  updateFileCounts();
  fileCountLabel_->hide();
  updatePager();
  appendLog(QString("工作区已刷新，共 %1 个文件。").arg(rowPaths_.size()));
}

int FileWorkspace::completedTaskFileCount() const {
  if (taskFiles_.isEmpty()) return 0;
  if (fileStates_.isEmpty()) return taskCompleted_;
  int completedCount = 0;
  for (int index = 0; index < taskFiles_.size(); ++index) {
    const QString status = fileStates_.value(index, qMakePair(0, QString("待处理"))).second;
    if (lastEncrypt_) {
      if (status == "已完成" || status == "已加密-跳过") ++completedCount;
    } else if (status == "已完成" || status == "跳过") {
      ++completedCount;
    }
  }
  return completedCount;
}

QString FileWorkspace::cellDisplayText(int row, int column) const {
  if (row < 0 || row >= table_->rowCount() || column < 0 || column >= table_->columnCount())
    return {};
  if (column == 4) {
    if (const QTableWidgetItem* item = table_->item(row, column))
      return QString("%1%").arg(item->data(Qt::UserRole).toInt());
  }
  if (const QTableWidgetItem* item = table_->item(row, column))
    return item->text();
  return {};
}

void FileWorkspace::copyCellText(int row, int column) {
  const QString text = cellDisplayText(row, column);
  if (!text.isEmpty()) QApplication::clipboard()->setText(text);
}

void FileWorkspace::copyRowText(int row) {
  QStringList values;
  for (int column = 0; column < table_->columnCount(); ++column)
    values.append(cellDisplayText(row, column));
  QApplication::clipboard()->setText(values.join("\t"));
}

bool FileWorkspace::eventFilter(QObject* watched, QEvent* event) {
  if ((watched == table_ || watched == table_->viewport()) && event->type() == QEvent::Resize)
    QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  if (watched == table_->horizontalHeader()->viewport() &&
      event->type() == QEvent::MouseButtonRelease) {
    const auto* mouseEvent = static_cast<QMouseEvent*>(event);
    if (mouseEvent->button() == Qt::LeftButton)
      QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  }
  if (watched == table_->viewport() && event->type() == QEvent::MouseButtonDblClick) {
    const auto* mouseEvent = static_cast<QMouseEvent*>(event);
    const QModelIndex index = table_->indexAt(mouseEvent->pos());
    if (index.isValid()) {
      copyCellText(index.row(), index.column());
      event->accept();
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void FileWorkspace::updateFileProgress(int index, int value) {
  value = qBound(0, value, 100);
  fileStates_[index] = qMakePair(value, fileStates_.value(index, qMakePair(0, QString())).second);
  const int pageStart = currentPage_ * pageSize_;
  if (index < pageStart || index >= pageStart + pageSize_) return;
  const int row = index - pageStart;
  if (QTableWidgetItem* item = table_->item(row, 4)) {
    item->setData(Qt::UserRole, value);
    table_->update(table_->model()->index(row, 4));
  }
}

void FileWorkspace::updateFilePath(int index, const QString& sourcePath,
                                   const QString& outputPath) {
  if (index < 0 || index >= rowPaths_.size()) return;
  rowPaths_[index] = outputPath;
  if (index < taskFiles_.size()) taskFiles_[index] = outputPath;
  for (QString& root : paths_) {
    if (root.compare(sourcePath, Qt::CaseInsensitive) == 0) root = outputPath;
  }

  encryptedFiles_.remove(sourcePath);
  decryptedFiles_.remove(sourcePath);
  if (lastEncrypt_)
    encryptedFiles_.insert(outputPath);
  else if (hasEncryptionSuffix(outputPath, suffixCombo_->currentText().trimmed()))
    decryptedFiles_.insert(outputPath);

  const int pageStart = currentPage_ * pageSize_;
  if (index >= pageStart && index < pageStart + pageSize_) {
    const int row = index - pageStart;
    const QFileInfo info(outputPath);
    if (QTableWidgetItem* item = table_->item(row, 0)) {
      item->setText(info.fileName());
      item->setToolTip(info.fileName());
    }
    if (QTableWidgetItem* item = table_->item(row, 1)) {
      item->setText(info.absoluteFilePath());
      item->setToolTip(info.absoluteFilePath());
    }
    if (QTableWidgetItem* item = table_->item(row, 2))
      item->setText(sizeText(info.size()));
    if (QTableWidgetItem* item = table_->item(row, 3))
      item->setText(lastEncrypt_ ? "已加密" : "已解密");
  }
  updateFileCounts();
}

void FileWorkspace::updateFileStatus(int index, const QString& status) {
  fileStates_[index] = qMakePair(fileStates_.value(index, qMakePair(0, QString())).first, status);
  updateFileCounts();
  const int pageStart = currentPage_ * pageSize_;
  if (index < pageStart || index >= pageStart + pageSize_) return;
  const int row = index - pageStart;
  const QString completedType = completedTypeText(status, lastEncrypt_);
  if (!completedType.isEmpty()) {
    if (QTableWidgetItem* item = table_->item(row, 3)) {
      item->setText(completedType);
      item->setToolTip(completedType);
    }
  }
  if (QTableWidgetItem* item = table_->item(row, 5)) {
    item->setText(status);
    item->setToolTip(status);
  }
}

void FileWorkspace::updateOverallProgress(int completed, int total, qint64 completedBytes,
                                          qint64 totalBytes, qint64 elapsedMilliseconds,
                                          qint64 remainingMilliseconds) {
  taskCompleted_ = completed;
  taskElapsedMs_ = elapsedMilliseconds;
  const bool useBytes = totalBytes > 0;
  const qint64 progressTotal = useBytes ? totalBytes : total;
  const qint64 progressDone = useBytes
      ? qBound<qint64>(0, completedBytes, totalBytes)
      : qBound(0, completed, total);
  const int percent = progressTotal > 0
      ? static_cast<int>(static_cast<double>(progressDone) * 100.0 / progressTotal)
      : 0;
  totalProgress_->setValue(percent);
  QString estimate = "--:--";
  if (progressTotal > 0 && progressDone >= progressTotal) {
    estimate = "即将完成";
  } else if (remainingMilliseconds >= 0) {
    const int safeMilliseconds = static_cast<int>(qMin<qint64>(
        remainingMilliseconds, std::numeric_limits<int>::max()));
    estimate = QTime(0, 0).addMSecs(safeMilliseconds).toString("HH:mm:ss");
  } else if (progressDone > 0 && elapsedMilliseconds > 0) {
    const double bytesPerMillisecond = static_cast<double>(progressDone) / elapsedMilliseconds;
    const qint64 fallbackRemainingMs = static_cast<qint64>(
        (progressTotal - progressDone) / bytesPerMillisecond);
    const int safeMilliseconds = static_cast<int>(qMin<qint64>(
        fallbackRemainingMs, std::numeric_limits<int>::max()));
    estimate = QTime(0, 0).addMSecs(safeMilliseconds).toString("HH:mm:ss");
  } else if (total > 0) {
    estimate = "计算中";
  }
  const int displayCompleted = completedTaskFileCount();
  totalProgressLabel_->setText(QString("总进度 %1/%2（%3%） 剩余 %4")
      .arg(displayCompleted).arg(total).arg(percent).arg(estimate));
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
  taskFileSizes_.clear();
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  encryptedFiles_.clear();
  decryptedFiles_.clear();
  fileStates_.clear();
  completionLabel_->hide();
  QFile::remove(AppPaths::taskProgressPath());
  updateFileCounts();
  fileCountLabel_->hide();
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
  if (!busy) taskStateLabel_->hide();
  if (busy) completionLabel_->hide();
  updateFileCounts();
  if (busy) fileCountLabel_->hide();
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
    if (taskFileSizes_.size() != files.size()) {
      taskFileSizes_.resize(files.size());
      for (int index = 0; index < files.size(); ++index)
        taskFileSizes_[index] = QFileInfo(files.at(index)).size();
    }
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
    taskFileSizes_.resize(files.size());
    for (int index = 0; index < files.size(); ++index)
      taskFileSizes_[index] = QFileInfo(files.at(index)).size();
    fileStates_.clear();
    taskCompleted_ = 0;
    taskElapsedMs_ = 0;
    QFile::remove(AppPaths::taskProgressPath());
    rebuildTable();
  }

  bool hasProcessableFile = false;
  bool needsPassword = !encrypt;
  for (int index = startIndex; index < files.size(); ++index) {
    const bool encrypted = EncryptTools::CryptoService::isWxEncryptedFile(files.at(index));
    if ((encrypt && !encrypted) || (!encrypt && encrypted)) {
      hasProcessableFile = true;
      if (encrypt) needsPassword = true;
      break;
    }
  }
  if (!hasProcessableFile) {
    QMessageBox::information(this, "提示", encrypt
        ? "没有可加密的未加密文件。"
        : "没有可解密的已加密文件。");
    return;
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
  taskStateLabel_->setText(encrypt ? "正在加密中" : "正在解密中");
  taskStateLabel_->show();
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  appendLog(resume ? QString("继续任务：从第 %1/%2 个文件开始").arg(startIndex + 1).arg(files.size())
                   : encrypt ? "开始加密…" : "开始解密…");
  if (!resume && encrypt)
    appendLog(QString("加密参数: %1, 后缀: %2, 输出: %3")
        .arg(algorithmCombo_->currentText(), suffix,
             inPlace ? "覆盖源文件（原文件名加后缀）" : "新文件"));

  const QVector<qint64> fileSizes = taskFileSizes_;
  QThreadPool::globalInstance()->start([this, encrypt, files, fileSizes, startIndex, completedBefore,
                                        elapsedBefore, inPlace, randomName, suffix, algorithm,
                                        fingerprint, password] {
    try {
      EncryptTools::CryptoService crypto;
      QElapsedTimer elapsedTimer;
      elapsedTimer.start();
      qint64 totalBytes = 0;
      for (qint64 fileSize : fileSizes) totalBytes += fileSize;
      QVector<qint64> suffixBytes(files.size() + 1, 0);
      for (int index = files.size() - 1; index >= 0; --index)
        suffixBytes[index] = suffixBytes[index + 1] + fileSizes.at(index);
      qint64 completedBytesBefore = 0;
      for (int index = 0; index < startIndex; ++index)
        completedBytesBefore += fileSizes.at(index);
      TaskEtaEstimator etaEstimator;
      auto estimateRemaining = [&](int nextIndex, qint64 currentRemainingBytes,
                                   bool currentActive, qint64 currentProcessedBytes = 0,
                                   qint64 currentElapsedMs = 0) {
        if (nextIndex >= files.size()) return qint64{0};
        const int remainingFiles = qMax(0, files.size() - nextIndex - 1);
        return etaEstimator.remainingMs(suffixBytes[nextIndex + 1], remainingFiles,
            currentRemainingBytes, currentActive, currentProcessedBytes,
            currentElapsedMs, systemCpuLoad());
      };
      auto reportOverall = [&](int done, qint64 doneBytes, qint64 remainingMs = -1) {
        emit overallProgressChanged(done, files.size(), doneBytes, totalBytes,
            elapsedBefore + elapsedTimer.elapsed(), remainingMs);
      };
      reportOverall(completedBefore, completedBytesBefore);
      qint64 completedBytes = completedBytesBefore;
      qint64 lastOverallReportMs = 0;
      int completed = completedBefore;
      int skipped = 0;
      for (int index = startIndex; index < files.size(); ++index) {
        const QString& file = files.at(index);
        const qint64 fileSize = fileSizes.at(index);
        if (cancelRequested_.load()) {
          for (int remaining = index; remaining < files.size(); ++remaining)
            emit fileStatusChanged(remaining, "已停止");
          emit logMessage("任务已停止。");
          reportOverall(index, completedBytes, estimateRemaining(index, 0, false));
          break;
        }

        const bool alreadyEncrypted = EncryptTools::CryptoService::isWxEncryptedFile(file);
        if (encrypt && alreadyEncrypted) {
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "已加密-跳过");
          emit logMessage(QString("已加密文件跳过: %1").arg(file));
          ++completed;
          completedBytes += fileSize;
          reportOverall(index + 1, completedBytes, estimateRemaining(index + 1, 0, false));
          continue;
        }
        if (!encrypt && !alreadyEncrypted) {
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "跳过");
          ++skipped;
          completedBytes += fileSize;
          reportOverall(index + 1, completedBytes, estimateRemaining(index + 1, 0, false));
          continue;
        }

        emit fileStatusChanged(index, "处理中");
        emit fileProgressChanged(index, 0);
        emit logMessage(QString("处理第 %1/%2 个文件: %3").arg(index + 1).arg(files.size()).arg(file));
        qint64 fileProcessed = 0;
        QElapsedTimer fileTimer;
        auto reportProgress = [&](qint64 bytes) {
          fileProcessed += bytes;
          const int value = fileSize > 0
                              ? static_cast<int>(qMin<qint64>(100, fileProcessed * 100 / fileSize))
                              : 0;
          emit fileProgressChanged(index, value);
          const qint64 elapsedMs = elapsedTimer.elapsed();
          if (elapsedMs - lastOverallReportMs >= 100) {
            reportOverall(index, completedBytes + fileProcessed,
                estimateRemaining(index, qMax<qint64>(0, fileSize - fileProcessed), true,
                    fileProcessed, fileTimer.elapsed()));
            lastOverallReportMs = elapsedMs;
          }
        };

        const QString output = outputPath(file, encrypt, inPlace, suffix, randomName);
        const bool encryptToSameName = encrypt && output == file + ".encrypting.tmp";
        QString finalOutput = encryptToSameName
            ? file
            : (!encrypt && inPlace ? decryptedDestinationPath(file, suffix) : output);
        emit logMessage(QString("%1: %2").arg(encrypt ? "加密" : "解密", file));
        fileTimer.start();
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
          if (!encrypt && !inPlace) {
            const QString originalPath = decryptedDestinationPath(file, suffix);
            if (output.compare(originalPath, Qt::CaseInsensitive) != 0 &&
                QFileInfo::exists(originalPath) && filesIdentical(output, originalPath)) {
              finalOutput = originalPath;
              if (!QFile::remove(output))
                throw std::runtime_error("清理临时解密文件失败。");
              emit logMessage(QString("原文件已存在且内容一致，复用: %1").arg(originalPath));
            }
          }
          if (inPlace) {
            if (encrypt) {
              if (encryptToSameName) {
                if (!replaceFileAtomically(output, file))
                  throw std::runtime_error("替换原文件失败。");
              } else if (!removeFileAllowingReadOnly(file)) {
                throw std::runtime_error("加密文件已生成，但删除源文件失败。");
              }
            } else {
              if (!replaceFileAtomically(output, finalOutput))
                throw std::runtime_error("替换原文件失败。");
              if (finalOutput.compare(file, Qt::CaseInsensitive) != 0 &&
                  !removeFileAllowingReadOnly(file))
                throw std::runtime_error("解密文件已生成，但删除原加密文件失败。");
            }
          }
          etaEstimator.addSample(fileSize, fileTimer.elapsed(), systemCpuLoad());
          emit logMessage(QString("输出: %1").arg(finalOutput));
          emit filePathChanged(index, file, finalOutput);
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "已完成");
          ++completed;
          completedBytes += fileSize;
          reportOverall(index + 1, completedBytes, estimateRemaining(index + 1, 0, false));
        } catch (const std::exception& error) {
          if (cancelRequested_.load()) {
            QFile::remove(output);
            emit fileStatusChanged(index, "已停止");
            emit logMessage(QString("已停止: %1").arg(file));
            reportOverall(index, completedBytes + fileProcessed,
                estimateRemaining(index, qMax<qint64>(0, fileSize - fileProcessed), true,
                    fileProcessed, fileTimer.elapsed()));
            break;
          }
          emit fileStatusChanged(index, "失败");
          emit logMessage(QString("失败: %1 (%2)").arg(file, error.what()));
          reportOverall(index + 1, completedBytes, estimateRemaining(index + 1, 0, false));
        }
      }
      if (!cancelRequested_.load()) {
        emit logMessage(QString("处理完成：%1，跳过：%2，总计：%3")
                          .arg(completed).arg(skipped).arg(files.size()));
        reportOverall(files.size(), completedBytes, 0);
      }
    } catch (const std::exception& error) {
      emit logMessage(QString("任务失败: %1").arg(error.what()));
    }
    emit taskFinished();
  });
}
