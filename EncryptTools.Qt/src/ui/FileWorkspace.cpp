#include "FileWorkspace.h"
#include "CollapseButtonIcon.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QBrush>
#include <QColor>
#include <QCursor>
#include <QDir>
#include <QDirIterator>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSaveFile>
#include <QScrollBar>
#include <QShortcut>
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
#include <QToolButton>
#include <QTimer>

#include <cmath>
#include <algorithm>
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
#include "core/TaskProgress.h"

namespace {
constexpr bool kPaginationEnabled = false;

class PasswordFileComboBox : public QComboBox {
public:
  explicit PasswordFileComboBox(QWidget* parent = nullptr) : QComboBox(parent) {
    addItem("选择密码文件（可多选）");
  }

  void setPopupHandler(std::function<void()> handler) {
    popupHandler_ = std::move(handler);
  }

protected:
  void showPopup() override {
    if (popupHandler_) popupHandler_();
  }

private:
  std::function<void()> popupHandler_;
};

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
  if (status == "临时文件-跳过") return "已跳过";
  if (status == "密码文件错误") return "已跳过";
  if (status == "密码文件缺失") return "已跳过";
  if (status == "解密失败") return "失败";
  return {};
}

QIcon fileTypeIcon(const QString& typeText) {
  if (typeText.contains("已加密") || typeText.contains("旧版") || typeText.contains("已更新"))
    return QIcon(":/icons/ico/status/locked.ico");
  if (typeText.contains("未加密") || typeText.contains("已解密"))
    return QIcon(":/icons/ico/status/unlocked.ico");
  return {};
}

QIcon mixedEncryptionIcon() {
  QPixmap combined(32, 16);
  combined.fill(Qt::transparent);
  QPainter painter(&combined);
  const QPixmap locked = QIcon(":/icons/ico/status/locked.ico").pixmap(16, 16);
  const QPixmap unlocked = QIcon(":/icons/ico/status/unlocked.ico").pixmap(16, 16);
  painter.drawPixmap(0, 0, locked);
  painter.drawPixmap(16, 0, unlocked);
  return QIcon(combined);
}

constexpr int MixedEncryptionRole = Qt::UserRole + 2;

class EncryptionStatusDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    if (!index.data(MixedEncryptionRole).toBool()) {
      QStyledItemDelegate::paint(painter, option, index);
      return;
    }
    painter->save();
    painter->fillRect(option.rect, option.backgroundBrush);
    if (option.state & QStyle::State_Selected)
      painter->fillRect(option.rect, option.palette.highlight());

    const int iconSize = option.fontMetrics.height();
    const QPixmap locked = QIcon(":/icons/ico/status/locked.ico").pixmap(iconSize, iconSize);
    const QPixmap unlocked = QIcon(":/icons/ico/status/unlocked.ico").pixmap(iconSize, iconSize);
    const int left = option.rect.left() + 4;
    const int top = option.rect.top() + (option.rect.height() - iconSize) / 2;
    painter->save();
    painter->drawPixmap(left, top, locked);
    painter->drawPixmap(left + iconSize + 2, top, unlocked);
    const QRect textRect(left + iconSize * 2 + 6, option.rect.top(),
                         qMax(0, option.rect.right() - left - iconSize * 2 - 6),
                         option.rect.height());
    const QPalette::ColorRole role = option.state & QStyle::State_Selected
        ? QPalette::HighlightedText : QPalette::Text;
    painter->setPen(option.palette.color(role));
    painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
        option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, textRect.width()));
    painter->restore();
    painter->restore();
  }
};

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
    const int barHeight = qMax(8, option.fontMetrics.height() * 2 / 3);
    const int barTop = option.rect.center().y() - barHeight / 2;
    const QRect barRect(option.rect.left() + 4, barTop,
                        qMax(0, option.rect.width() - 8), barHeight);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor("#e2e8f0"));
    painter->drawRoundedRect(barRect, 4, 4);
    if (value > 0 && !barRect.isEmpty()) {
      const int chunkWidth = qMax(8, qRound(barRect.width() * value / 100.0));
      painter->setBrush(QColor("#059669"));
      painter->drawRoundedRect(QRect(barRect.topLeft(), QSize(chunkWidth, barRect.height())), 4, 4);
    }
    painter->setPen(QColor("#334155"));
    painter->drawText(barRect, Qt::AlignCenter, QString("%1%").arg(value));
    painter->restore();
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

bool isTemporaryEncryptionFile(const QString& path) {
  const QString fileName = QFileInfo(path).fileName();
  return fileName.contains(".decrypting.tmp", Qt::CaseInsensitive) ||
         fileName.contains(".encrypting.tmp", Qt::CaseInsensitive);
}

QString outputPath(const QString& source, bool encrypt, bool inPlace, const QString& suffix,
                   bool randomName, bool stackSuffix) {
  QFileInfo info(source);
  if (encrypt && stackSuffix) {
    QString name = info.fileName();
    if (!suffix.isEmpty()) name.append(suffix);
    return info.absolutePath() + "/" + name;
  }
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
    if (!suffix.isEmpty()) {
      if (!randomName) {
        while (name.endsWith(suffix, Qt::CaseInsensitive)) name.chop(suffix.size());
      }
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
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);
  auto* controlsPanel = new QFrame(this);
  controlsPanel_ = controlsPanel;
  controlsPanel->setObjectName("controlPanel");
  controlsPanel->setStyleSheet(
      "QFrame#controlPanel { background: #f8fafc; border: none; }");
  auto* controlsLayout = new QVBoxLayout(controlsPanel);
  controlsLayout->setContentsMargins(8, 8, 8, 2);
  controlsLayout->setSpacing(2);

  optionsBox_ = new QGroupBox(this);
  auto* optionsBox = optionsBox_;
  auto* optionsLayout = new QVBoxLayout(optionsBox);
  optionsLayout->setContentsMargins(8, 4, 8, 4);
  optionsLayout->setSpacing(6);
  auto* optionsTitle = new QLabel("加密选项", optionsBox);
  optionsTitle->setFixedHeight(24);
  optionsTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  optionsTitle->setStyleSheet("font-weight:600;color:#0f172a;padding:0;margin:0;");
  optionsLayout->addWidget(optionsTitle);

  auto* primaryRow = new QHBoxLayout;
  primaryRow->setSpacing(6);
  auto* passwordLabel = new QLabel("密码文件", optionsBox);
  passwordLabel->setMinimumWidth(52);
  passwordLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  primaryRow->addWidget(passwordLabel);
  auto* passwordCombo = new PasswordFileComboBox(optionsBox);
  passwordCombo_ = passwordCombo;
  passwordCombo->setFixedWidth(150);
  passwordCombo->setToolTip("选择密码文件（可多选）");
  primaryRow->addWidget(passwordCombo, 1);
  passwordCombo->setPopupHandler([this] {
    refreshPasswords();
    const QStringList files = PasswordService::listFiles();
    QDialog dialog(this);
    dialog.setWindowFlags(Qt::Popup);
    dialog.setStyleSheet(
        "QDialog { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 10px; }"
        "QListWidget { background: #ffffff; border: none; outline: 0; }"
        "QListWidget::item { border-radius: 7px; padding: 7px 9px; min-height: 18px; }"
        "QListWidget::item:hover { background: #f1f5f9; }"
        "QListWidget::item:selected { background: #eaf2ff; color: #1d4ed8; }");
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* list = new QListWidget(&dialog);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setFrameShape(QFrame::NoFrame);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(0);
    list->setUniformItemSizes(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setStyleSheet(
        "QListWidget::item { border-radius: 7px; padding: 7px 9px; min-height: 18px; }"
        "QListWidget::item:hover { background: #f1f5f9; }");
    layout->addWidget(list);
    if (files.isEmpty()) {
      auto* empty = new QListWidgetItem("未找到密码文件，请先导入", list);
      empty->setFlags(Qt::NoItemFlags);
    }
    int widestName = 0;
    for (const QString& path : files) {
      const QString name = QFileInfo(path).fileName();
      widestName = qMax(widestName, fontMetrics().horizontalAdvance(name));
      auto* item = new QListWidgetItem(name, list);
      item->setData(Qt::UserRole, path);
      item->setToolTip(path);
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      item->setCheckState(selectedPasswordPaths_.contains(path) ? Qt::Checked : Qt::Unchecked);
    }
    connect(list, &QListWidget::itemChanged, this, [this, list](QListWidgetItem* item) {
      const QString path = item->data(Qt::UserRole).toString();
      if (item->checkState() == Qt::Checked) {
        if (!selectedPasswordPaths_.contains(path)) selectedPasswordPaths_.append(path);
      } else {
        selectedPasswordPaths_.removeAll(path);
      }
      updatePasswordSelectionText();
    });
    connect(list, &QListWidget::itemClicked, this, [list](QListWidgetItem* item) {
      if (!(item->flags() & Qt::ItemIsUserCheckable)) return;
      QStyleOptionViewItem option;
      option.initFrom(list);
      option.rect = list->visualItemRect(item);
      option.features |= QStyleOptionViewItem::HasCheckIndicator;
      const QRect checkRect = list->style()->subElementRect(
          QStyle::SE_ItemViewItemCheckIndicator, &option, list);
      if (checkRect.contains(list->viewport()->mapFromGlobal(QCursor::pos()))) return;
      item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    const int maxWidth = qRound(passwordCombo_->width() * 1.2);
    const int width = selectedPasswordPaths_.isEmpty()
        ? passwordCombo_->width()
        : qBound(160, widestName + 70, maxWidth);
    const int rowHeight = list->sizeHintForRow(0) > 0
        ? list->sizeHintForRow(0)
        : fontMetrics().height() + 6;
    const int contentHeight = qMax(1, list->count()) * rowHeight;
    const int listHeight = qMin(contentHeight, 360);
    list->setVerticalScrollBarPolicy(contentHeight > 360
        ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
    list->setFixedHeight(listHeight);
    dialog.setFixedSize(width, listHeight + 12);
    dialog.move(passwordCombo_->mapToGlobal(
        QPoint(0, passwordCombo_->height() + 2)));
    dialog.exec();
  });
  auto* algorithmLabel = new QLabel("算法", optionsBox);
  algorithmLabel->setMinimumWidth(40);
  algorithmLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  primaryRow->addWidget(algorithmLabel);
  algorithmCombo_ = new QComboBox(optionsBox);
  algorithmCombo_->setFixedWidth(150);
  algorithmCombo_->addItem("AES-256-GCM");
  algorithmCombo_->addItem("AES-256-CBC + HMAC");
  primaryRow->addWidget(algorithmCombo_);
  auto* suffixLabel = new QLabel("后缀", optionsBox);
  suffixLabel->setMinimumWidth(36);
  suffixLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  primaryRow->addWidget(suffixLabel);
  suffixCombo_ = new QComboBox(optionsBox);
  suffixCombo_->setToolTip("加密输出后缀，例如选择 .enc2 后：原文.txt → 原文.txt.enc2");
  suffixCombo_->setEditable(true);
  suffixCombo_->setFixedWidth(150);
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
  optionsRow->setSpacing(8);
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

  auto* importButton = new QPushButton("导入文件", optionsBox);
  importButton->setToolTip("选择一个或多个文件导入工作区");
  auto* pasteButton = new QPushButton("粘贴路径和文件", optionsBox);
  pasteButton->setToolTip("粘贴文件、目录或路径，也可按 Ctrl+V");
  auto* clearButton = new QPushButton("清空列表", optionsBox);
  auto* refreshWorkspaceButton = new QPushButton("刷新工作区", optionsBox);
  updateHeaderButton_ = new QPushButton("更新头信息", optionsBox);
  updateHeaderButton_->setToolTip("更新密码文件匹配的旧版加密文件头信息");
  auto* importButtons = new QHBoxLayout;
  importButtons->setSpacing(6);
  importButtons->addWidget(importButton);
  importButtons->addWidget(pasteButton);
  importButtons->addWidget(clearButton);
  importButtons->addWidget(refreshWorkspaceButton);
  importButtons->addWidget(updateHeaderButton_);
  importButtons->addStretch();
  optionsLayout->addLayout(importButtons);
  connect(importButton, &QPushButton::clicked, this, &FileWorkspace::importFiles);
  connect(pasteButton, &QPushButton::clicked, this, &FileWorkspace::pastePaths);
  connect(clearButton, &QPushButton::clicked, this, &FileWorkspace::clearList);
  connect(refreshWorkspaceButton, &QPushButton::clicked, this, &FileWorkspace::refreshWorkspace);
  connect(updateHeaderButton_, &QPushButton::clicked, this, &FileWorkspace::updateHeaderInfos);
  connect(recursiveCheck_, &QCheckBox::toggled, this, [this](bool) {
    if (!busy_ && !scanning_) applyPaths({});
  });
  auto* pasteShortcut = new QShortcut(QKeySequence("Ctrl+V"), this, nullptr, nullptr,
                                      Qt::WindowShortcut);
  connect(pasteShortcut, &QShortcut::activated, this, &FileWorkspace::pastePaths);
  encryptShortcut_ = new QShortcut(this);
  decryptShortcut_ = new QShortcut(this);
  importShortcut_ = new QShortcut(this);
  clearShortcut_ = new QShortcut(this);
  toggleControlsShortcut_ = new QShortcut(this);
  pauseShortcut_ = new QShortcut(this);
  startShortcut_ = new QShortcut(this);
  connect(encryptShortcut_, &QShortcut::activated, this, &FileWorkspace::startEncrypt);
  connect(decryptShortcut_, &QShortcut::activated, this, &FileWorkspace::startDecrypt);
  connect(importShortcut_, &QShortcut::activated, this, &FileWorkspace::importFiles);
  connect(clearShortcut_, &QShortcut::activated, this, &FileWorkspace::clearList);
  connect(toggleControlsShortcut_, &QShortcut::activated, this, [this] {
    setControlsCollapsed(!controlsCollapsed_);
  });
  connect(pauseShortcut_, &QShortcut::activated, this, &FileWorkspace::pauseTask);
  connect(startShortcut_, &QShortcut::activated, this, &FileWorkspace::startTask);
  controlsLayout->addWidget(optionsBox);

  auto* actionLayout = new QHBoxLayout;
  encryptButton_ = new QPushButton("开始加密", this);
  decryptButton_ = new QPushButton("开始解密", this);
  cancelButton_ = new QPushButton(this);
  cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
  cancelButton_->setIconSize(QSize(cancelButton_->fontMetrics().height(),
                                   cancelButton_->fontMetrics().height()));
  cancelButton_->setToolTip("暂停");
  cancelButton_->setFixedWidth(32);
  cancelButton_->setEnabled(false);
  cancelButton_->hide();
  completionLabel_ = new QLabel(this);
  completionLabel_->setText("已完成");
  completionLabel_->setTextFormat(Qt::RichText);
  completionLabel_->setStyleSheet("color:#16a34a;font-weight:600;padding:6px 4px;");
  completionLabel_->hide();
  fileCountLabel_ = new QLabel(this);
  fileCountLabel_->setStyleSheet(
    "color:#334155;font-size:12px;font-weight:600;padding:6px 10px;"
    "background:#f1f5f9;border-radius:6px;");
  fileCountLabel_->setText("已加密 0/0 · 未加密 0");
  fileCountLabel_->setMinimumWidth(120);
  fileCountLabel_->hide();
  actionLayout->setSpacing(6);
  actionLayout->addWidget(encryptButton_);
  actionLayout->addWidget(decryptButton_);
  actionLayout->addWidget(cancelButton_);
  actionLayout->addStretch();
  progressPanel_ = new QFrame(this);
  progressPanel_->setObjectName("fileProgressPanel");
  progressPanel_->setStyleSheet(
      "QFrame#fileProgressPanel { background: #f8fafc; border: 1px solid #e2e8f0; border-top: none; "
      "border-radius: 6px; }"
      "QLabel { color: #334155; font-size: 12px; }");
  auto* progressLayout = new QHBoxLayout(progressPanel_);
  progressLayout->setContentsMargins(10, 6, 10, 6);
  progressLayout->setSpacing(8);
  taskStateLabel_ = new QLabel(progressPanel_);
  taskStateLabel_->setMinimumWidth(72);
  taskStateLabel_->setStyleSheet("color:#2563eb;font-size:12px;font-weight:600;padding:2px 0;");
  taskStateLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  taskStateLabel_->hide();
  loadedFileCountLabel_ = new QLabel(progressPanel_);
  loadedFileCountLabel_->setStyleSheet("color:#334155;font-size:12px;font-weight:600;");
  loadedFileCountLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  loadedFileCountLabel_->hide();
  totalProgress_ = new QProgressBar(progressPanel_);
  totalProgress_->setRange(0, 100);
  totalProgress_->setValue(0);
  totalProgress_->setTextVisible(true);
  totalProgress_->setFixedHeight(qMax(8, totalProgress_->fontMetrics().height() * 2 / 3));
  totalProgress_->setFixedWidth(107);
  totalProgress_->setStyleSheet(
      "QProgressBar { border: none; background: #e2e8f0; border-radius: 4px; "
      "color: #334155; font-size: 11px; text-align: center; }"
      "QProgressBar::chunk { background: #059669; border-radius: 4px; }");
  totalProgressLabel_ = new QLabel("文件 0/0 · 预计剩余 --:--", progressPanel_);
  totalProgressLabel_->setWordWrap(false);
  totalProgressLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  totalProgressLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  totalProgressLabel_->setToolTip(
      "综合进度取文件进度和数据进度的较低值；剩余时间同时参考字节吞吐和文件吞吐。");
  totalProgressLabel_->setStyleSheet("color:#64748b;font-size:12px;");
  totalProgress_->hide();
  totalProgressLabel_->hide();
  progressLayout->addWidget(taskStateLabel_);
  progressLayout->addWidget(loadedFileCountLabel_);
  progressLayout->addWidget(completionLabel_);
  progressLayout->addWidget(totalProgress_);
  progressLayout->addWidget(totalProgressLabel_, 1);
  progressPanel_->hide();
  actionLayout->setContentsMargins(12, 0, 0, 0);
  controlsLayout->addLayout(actionLayout);
  connect(encryptButton_, &QPushButton::clicked, this, &FileWorkspace::startEncrypt);
  connect(decryptButton_, &QPushButton::clicked, this, &FileWorkspace::startDecrypt);
  connect(cancelButton_, &QPushButton::clicked, this, &FileWorkspace::cancel);

  auto* tablePage = new QWidget(this);
  auto* tablePageLayout = new QVBoxLayout(tablePage);
  tablePageLayout->setContentsMargins(0, 0, 0, 0);
  tablePageLayout->setSpacing(0);
  table_ = new QTableWidget(0, 7, tablePage);
  table_->setIconSize(QSize(table_->fontMetrics().height(), table_->fontMetrics().height()));
  table_->setItemDelegateForColumn(5, new ProgressBarDelegate(table_));
  table_->setItemDelegateForColumn(4, new EncryptionStatusDelegate(table_));
  table_->setHorizontalHeaderLabels({"名称", "路径", "大小", "类型", "状态", "进度", "密码文件"});
  table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  auto* horizontalHeader = table_->horizontalHeader();
  horizontalHeader->setContentsMargins(0, 0, 0, 0);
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
  table_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  connect(horizontalHeader, &QHeaderView::sectionResized, this,
          [this](int, int, int) { updateColumnWeights(); });
  connect(horizontalHeader, &QHeaderView::sectionClicked, this,
          &FileWorkspace::sortByColumn);
  table_->setStyleSheet(
    "QTableWidget { outline: 0; border: none; }"
    "QTableWidget { alternate-background-color: #fafafa; }"
    "QHeaderView { background: #f8fafc; border: none; }"
    "QTableWidget::item:focus { border: none; outline: 0; }"
    "QTableWidget::item:selected { background: #e5e5e5; color: #111827; }"
    "QHeaderView::section { background: #f8fafc; border: 0; border-top: 1px solid #e2e8f0; border-right: 1px solid #cbd5e1; border-bottom: 1px solid #e2e8f0; padding: 8px; font-size: 13px; font-weight: 600; }"
    "QHeaderView::section:last { border-right: 0; }");
  table_->setMinimumSize(300, 180);
  table_->setColumnWidth(0, 160);
  table_->setColumnWidth(1, 220);
  table_->setColumnWidth(2, 90);
  table_->setColumnWidth(3, 70);
  table_->setColumnWidth(4, 90);
  table_->setColumnWidth(5, 120);
  table_->setColumnWidth(6, 150);
  table_->installEventFilter(this);
  table_->viewport()->installEventFilter(this);
  horizontalHeader->viewport()->installEventFilter(this);
  connect(table_, &QTableWidget::doubleClicked, this, &FileWorkspace::onFileDoubleClicked);
  connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
    const QModelIndex index = table_->indexAt(position);
    if (!index.isValid()) return;
    table_->setCurrentIndex(index);
    QMenu menu(this);
    QAction* copyCellAction = menu.addAction("复制显示内容");
    QAction* copyRowAction = menu.addAction("复制整行");
    QAction* openFolderAction = menu.addAction("打开文件目录");
    QAction* selectedAction = menu.exec(table_->viewport()->mapToGlobal(position));
    if (selectedAction == copyCellAction)
      copyCellText(index.row(), index.column());
    else if (selectedAction == copyRowAction)
      copyRowText(index.row());
    else if (selectedAction == openFolderAction) {
      const int displayIndex = currentPage_ * pageSize_ + index.row();
      if (displayIndex >= 0 && displayIndex < displayRows_.size()) {
        const DisplayRow& row = displayRows_.at(displayIndex);
        const QString directory = row.isDirectory ? row.path
            : (row.fileIndices.isEmpty() ? QString()
               : QFileInfo(rowPaths_.at(row.fileIndices.first())).absolutePath());
        if (!directory.isEmpty()) {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory)))
          appendLog(QString("警告：无法打开文件目录：%1").arg(directory));
        }
      }
    }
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

  auto* contentFrame = new QFrame(this);
  contentFrame->setObjectName("contentFrame");
  contentFrame->setStyleSheet(
      "QFrame#contentFrame { background: #ffffff; border: none; }");
  auto* contentFrameLayout = new QVBoxLayout(contentFrame);
  contentFrameLayout->setContentsMargins(0, 0, 0, 0);
  contentFrameLayout->setSpacing(0);
  contentSplitter_ = new QSplitter(Qt::Vertical, contentFrame);
  contentSplitter_->setObjectName("fileContentSplitter");
  contentSplitter_->setChildrenCollapsible(false);
  contentSplitter_->setHandleWidth(0);
  contentSplitter_->setStyleSheet(
      "QSplitter::handle { background: #e2e8f0; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  contentSplitter_->addWidget(tablePage);
  contentSplitter_->setStretchFactor(0, 1);
  contentSplitter_->setSizes({420});
  contentFrameLayout->addWidget(contentSplitter_);
  auto* workspaceFrame = new QFrame(this);
  workspaceFrame->setObjectName("workspaceFrame");
  workspaceFrame->setStyleSheet(
      "QFrame#workspaceFrame { background: #ffffff; border: 1px solid #e2e8f0; }");
  auto* workspaceFrameLayout = new QVBoxLayout(workspaceFrame);
  workspaceFrameLayout->setContentsMargins(0, 0, 0, 0);
  workspaceFrameLayout->setSpacing(0);
  workspaceSplitter_ = new QSplitter(Qt::Vertical, workspaceFrame);
  workspaceSplitter_->setObjectName("workspaceSplitter");
  workspaceSplitter_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  workspaceSplitter_->setChildrenCollapsible(false);
  workspaceSplitter_->setHandleWidth(0);
  workspaceSplitter_->setCollapsible(0, true);
  workspaceSplitter_->setCollapsible(1, false);
  workspaceSplitter_->setStyleSheet(
      "QSplitter::handle { background: #ffffff; width: 0px; height: 0px; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  workspaceSplitter_->addWidget(controlsPanel);
  workspaceSplitter_->addWidget(contentFrame);
  collapseButton_ = new QToolButton(this);
  collapseButton_->setObjectName("collapseControlsButton");
  collapseButton_->setFixedSize(22, 18);
  collapseButton_->setCursor(Qt::PointingHandCursor);
  collapseButton_->setIcon(collapseButtonIcon(true, false));
  collapseButton_->setIconSize(QSize(16, 16));
  collapseButton_->setToolTip("折叠或展开按钮区域");
  collapseButton_->setStyleSheet(
      "QToolButton { background: #ffffff; border: 1px solid #cbd5e1; border-radius: 4px; }"
      "QToolButton:hover { background: #cbd5e1; }");
  auto updateCollapseButtonPosition = [this] {
    const QPoint contentPosition = contentSplitter_->mapTo(this, QPoint(0, 0));
    const int buttonY = controlsCollapsed_ ? contentPosition.y() + 2
                                           : contentPosition.y() - collapseButton_->height();
    collapseButton_->move(contentPosition.x() +
                          (contentSplitter_->width() - collapseButton_->width()) / 2,
                          buttonY);
    collapseButton_->raise();
  };
  workspaceSplitter_->installEventFilter(this);
  contentSplitter_->installEventFilter(this);
  connect(workspaceSplitter_, &QSplitter::splitterMoved, this,
          [updateCollapseButtonPosition] { updateCollapseButtonPosition(); });
  QTimer::singleShot(0, this, updateCollapseButtonPosition);
  connect(collapseButton_, &QToolButton::clicked, this, [this] {
    setControlsCollapsed(!controlsCollapsed_);
  });
  workspaceSplitter_->setStretchFactor(0, 0);
  workspaceSplitter_->setStretchFactor(1, 1);
  workspaceSplitter_->setSizes({qMax(160, controlsPanel->sizeHint().height()), 400});
  workspaceFrameLayout->addWidget(workspaceSplitter_);
  mainLayout->addWidget(workspaceFrame, 1);
  mainLayout->addWidget(progressPanel_);

  connect(this, &FileWorkspace::logMessage, this, &FileWorkspace::appendLog);
  connect(this, &FileWorkspace::fileProgressChanged, this, &FileWorkspace::updateFileProgress);
  connect(this, &FileWorkspace::fileStatusChanged, this, &FileWorkspace::updateFileStatus);
  connect(this, &FileWorkspace::filePathChanged, this, &FileWorkspace::updateFilePath);
  connect(this, &FileWorkspace::fileActiveOutputChanged, this,
          &FileWorkspace::updateFileActiveOutput);
  connect(this, &FileWorkspace::overallProgressChanged, this, &FileWorkspace::updateOverallProgress);
  connect(this, &FileWorkspace::taskPositionChanged, this, [this](int processedFiles) {
    taskCompleted_ = processedFiles;
  });
  connect(this, &FileWorkspace::scanProgressChanged, this, &FileWorkspace::onScanProgress);
  connect(this, &FileWorkspace::scanFinished, this, &FileWorkspace::onScanFinished);
  connect(this, &FileWorkspace::taskFinished, this, [this] {
    if (taskKind_ == TaskKind::HeaderUpdate) {
      setBusy(false);
      taskStateLabel_->setText(cancelRequested_.load() ? "头信息更新已停止" : "头信息更新完成");
      taskStateLabel_->hide();
      totalProgress_->hide();
      totalProgressLabel_->hide();
      progressPanel_->show();
      completionLabel_->show();
      completionLabel_->setText(cancelRequested_.load() ? "头信息更新已停止" : "头信息更新完成");
      completionLabel_->setStyleSheet(cancelRequested_.load()
          ? "color:#d97706;font-weight:600;padding:6px 4px;"
          : "color:#16a34a;font-weight:600;padding:6px 4px;");
      taskKind_ = TaskKind::FileCrypto;
      if (!cancelRequested_.load()) refreshWorkspaceAfterTask();
      return;
    }
    setBusy(false);
    taskStateLabel_->hide();
    updateFileCounts();
    fileCountLabel_->hide();
    bool hasFailure = false;
    for (const auto& state : fileStates_) {
      if (state.second == "失败" || state.second == "解密失败") {
        hasFailure = true;
        break;
      }
    }
    completionLabel_->setVisible(!cancelRequested_.load());
    if (!cancelRequested_.load() && hasFailure) {
      completionLabel_->setText(lastEncrypt_ ? "加密失败" : "解密失败");
      completionLabel_->setStyleSheet("color:#dc2626;font-weight:600;padding:6px 4px;");
    } else if (!cancelRequested_.load()) {
      const int checkSize = completionLabel_->fontMetrics().height();
      completionLabel_->setText(QString("%1 <img src=':/icons/ico/status/check-ok.ico' width='%2' height='%2'>")
          .arg(lastEncrypt_ ? "加密完成" : "解密完成").arg(checkSize));
      completionLabel_->setStyleSheet("color:#16a34a;font-weight:600;padding:6px 4px;");
    }
    if (!cancelRequested_.load()) QFile::remove(AppPaths::taskProgressPath());
    if (cancelRequested_.load() && !taskFiles_.isEmpty() && taskCompleted_ < taskFiles_.size()) {
      resumeAvailable_ = true;
      cancelButton_->setIcon(QIcon(":/icons/ico/controls/continue.ico"));
      cancelButton_->setToolTip("继续");
      cancelButton_->setEnabled(true);
      cancelButton_->show();
      progressPanel_->show();
    } else {
      resumeAvailable_ = false;
      cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
      cancelButton_->setToolTip("暂停");
      cancelButton_->setEnabled(false);
      cancelButton_->hide();
      progressPanel_->setVisible(taskKind_ == TaskKind::FileCrypto);
    }
    if (resumeAvailable_) {
      taskStateLabel_->setText("已暂停");
      taskStateLabel_->show();
    } else {
      taskStateLabel_->hide();
    }
    if (!cancelRequested_.load() && !hasFailure) refreshWorkspaceAfterTask();
  });
  refreshPasswords();
  loadSettings();
  updatePager();
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
}

void FileWorkspace::refreshPasswords() {
  passwordIndex_ = PasswordService::fingerprintIndex();
  const QStringList availableFiles = PasswordService::listFiles();
  for (int index = selectedPasswordPaths_.size() - 1; index >= 0; --index) {
    const QString selected = QDir::cleanPath(selectedPasswordPaths_.at(index));
    bool available = false;
    for (const QString& candidate : availableFiles) {
      if (selected.compare(QDir::cleanPath(candidate), Qt::CaseInsensitive) == 0) {
        available = true;
        break;
      }
    }
    if (!available) selectedPasswordPaths_.removeAt(index);
  }
  updatePasswordSelectionText();
}

void FileWorkspace::updatePasswordSelectionText() {
  for (int index = selectedPasswordPaths_.size() - 1; index >= 0; --index) {
    if (!QFileInfo::exists(selectedPasswordPaths_.at(index)))
      selectedPasswordPaths_.removeAt(index);
  }
  if (selectedPasswordPaths_.isEmpty()) {
    if (passwordCombo_->count() == 0) passwordCombo_->addItem("选择密码文件（可多选）");
    passwordCombo_->setItemText(0, "选择密码文件（可多选）");
    passwordCombo_->setCurrentIndex(0);
    passwordCombo_->setToolTip("选择密码文件（可多选）");
    return;
  }
  QStringList names;
  for (const QString& path : selectedPasswordPaths_) names.append(QFileInfo(path).fileName());
  const QString displayText = names.size() > 1
      ? QString("%1 等%2项").arg(names.constFirst()).arg(names.size())
      : names.constFirst();
  const int textWidth = qMax(0, passwordCombo_->width() - 44);
  const QString elidedText = passwordCombo_->fontMetrics().elidedText(
      displayText, Qt::ElideRight, textWidth);
  if (passwordCombo_->count() == 0) passwordCombo_->addItem(displayText);
  passwordCombo_->setItemText(0, elidedText);
  passwordCombo_->setCurrentIndex(0);
  passwordCombo_->setToolTip(names.join("\n"));
}

void FileWorkspace::loadSettings() {
  QSettings settings;
  workspaceSplitter_->restoreState(settings.value("FileEncryption/WorkspaceSplitterV2").toByteArray());
  contentSplitter_->restoreState(settings.value("FileEncryption/ContentSplitterV3").toByteArray());
  setControlsCollapsed(settings.value("FileEncryption/ControlsCollapsed", false).toBool());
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
  selectedPasswordPaths_ = settings.value("FileEncryption/PasswordFiles").toStringList();
  if (selectedPasswordPaths_.isEmpty()) {
    const QString legacyPath = settings.value("FileEncryption/PasswordFile").toString();
    if (!legacyPath.isEmpty()) selectedPasswordPaths_.append(legacyPath);
  }
  refreshPasswords();
  Logger::writeInternal(QString("Loaded file encryption settings: algorithm=%1 suffix=%2 overwrite=%3 recursive=%4 random=%5 pageSize=%6 password=%7")
      .arg(algorithmCombo_->currentIndex()).arg(suffixCombo_->currentText())
      .arg(overwriteCheck_->isChecked()).arg(recursiveCheck_->isChecked())
      .arg(randomNameCheck_->isChecked()).arg(pageSize_).arg(selectedPasswordPaths_.join(";")));
}

void FileWorkspace::saveSettings() {
  QSettings settings;
  settings.setValue("FileEncryption/WorkspaceSplitterV2", workspaceSplitter_->saveState());
  settings.setValue("FileEncryption/ContentSplitterV3", contentSplitter_->saveState());
  settings.setValue("FileEncryption/ControlsCollapsed", controlsCollapsed_);
  settings.setValue("FileEncryption/Algorithm", algorithmCombo_->currentIndex());
  settings.setValue("FileEncryption/Suffix", suffixCombo_->currentText().trimmed());
  settings.setValue("FileEncryption/Overwrite", overwriteCheck_->isChecked());
  settings.setValue("FileEncryption/Recursive", recursiveCheck_->isChecked());
  settings.setValue("FileEncryption/RandomName", randomNameCheck_->isChecked());
  settings.setValue("FileEncryption/PageSize", pageSize_);
  settings.setValue("FileEncryption/PasswordFiles", selectedPasswordPaths_);
  settings.sync();
  Logger::writeInternal(QString("Saved file encryption settings: algorithm=%1 suffix=%2 overwrite=%3 recursive=%4 random=%5 pageSize=%6 password=%7")
      .arg(algorithmCombo_->currentIndex()).arg(suffixCombo_->currentText())
      .arg(overwriteCheck_->isChecked()).arg(recursiveCheck_->isChecked())
      .arg(randomNameCheck_->isChecked()).arg(pageSize_).arg(selectedPasswordPaths_.join(";")));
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
  root["allowEncrypted"] = lastAllowEncrypted_;
  root["algorithm"] = algorithmCombo_->currentIndex();
  root["suffix"] = suffixCombo_->currentText().trimmed();
  root["overwrite"] = overwriteCheck_->isChecked();
  root["recursive"] = recursiveCheck_->isChecked();
  root["randomName"] = randomNameCheck_->isChecked();
  root["pageSize"] = pageSize_;
  root["passwordPaths"] = QJsonArray::fromStringList(selectedPasswordPaths_);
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

  QJsonObject activeOutputs;
  for (auto it = fileActiveOutputs_.constBegin(); it != fileActiveOutputs_.constEnd(); ++it)
    activeOutputs.insert(QString::number(it.key()), it.value());
  root["activeOutputs"] = activeOutputs;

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

  QHash<int, QString> activeOutputs;
  const QJsonObject activeOutputsObject = root.value("activeOutputs").toObject();
  for (auto it = activeOutputsObject.constBegin(); it != activeOutputsObject.constEnd(); ++it) {
    bool ok = false;
    const int index = it.key().toInt(&ok);
    if (ok && index >= 0 && index < files.size() && !it.value().toString().isEmpty())
      activeOutputs.insert(index, it.value().toString());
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
  selectedPasswordPaths_.clear();
  for (const QJsonValue& value : root.value("passwordPaths").toArray())
    selectedPasswordPaths_.append(value.toString());
  if (selectedPasswordPaths_.isEmpty()) {
    const QString legacyPath = root.value("passwordPath").toString();
    if (!legacyPath.isEmpty()) selectedPasswordPaths_.append(legacyPath);
  }
  updatePasswordSelectionText();

  paths_ = paths;
  rowPaths_ = files;
  rebuildDisplayRows();
  encryptedFiles_ = encryptedFiles;
  decryptedFiles_ = decryptedFiles;
  refreshPasswordFileValidation();
  const bool taskStarted = root.value("taskStarted").toBool(true);
  taskFiles_ = taskStarted ? files : QStringList{};
  taskFileSizes_ = fileSizes;
  fileStates_ = states;
  fileActiveOutputs_ = activeOutputs;
  taskCompleted_ = qBound(0, root.value("completed").toInt(), files.size());
  taskElapsedMs_ = qMax<qint64>(0, root.value("elapsedMs").toVariant().toLongLong());
  currentPage_ = qBound(0, root.value("currentPage").toInt(),
      qMax(0, (files.size() - 1) / pageSize_));
  lastEncrypt_ = root.value("mode").toString("encrypt") != "decrypt";
  lastAllowEncrypted_ = root.value("allowEncrypted").toBool();
  resumeAvailable_ = taskStarted && taskCompleted_ < files.size();
  cancelRequested_.store(false);
  setBusy(false);
  rebuildTable();
  updatePager();
  updateFileCounts();
  fileCountLabel_->hide();
  if (taskStarted) {
    progressPanel_->setVisible(!files.isEmpty());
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
    progressPanel_->hide();
  }

  bool hasFailure = false;
  for (const auto& state : fileStates_) {
      if (state.second == "失败" || state.second == "解密失败") {
      hasFailure = true;
      break;
    }
  }
  completionLabel_->setVisible(taskStarted && !resumeAvailable_ && !hasFailure);
  if (resumeAvailable_) {
    cancelButton_->setIcon(QIcon(":/icons/ico/controls/continue.ico"));
    cancelButton_->setToolTip("继续");
    cancelButton_->setEnabled(true);
    cancelButton_->show();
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
  updateHeaderButton_->setEnabled(false);
  scanDialog_ = new QDialog(this);
  scanDialog_->setWindowTitle("加载文件");
  scanDialog_->setWindowModality(Qt::ApplicationModal);
  scanDialog_->setWindowOpacity(0.95);
  scanDialog_->resize(560, 180);
  auto* scanLayout = new QVBoxLayout(scanDialog_);
  scanLayout->setContentsMargins(20, 16, 20, 16);
  scanLayout->setSpacing(10);
  scanLabel_ = new QLabel(scanDialog_);
  scanLabel_->setAlignment(Qt::AlignCenter);
  scanLabel_->setWordWrap(true);
  scanLabel_->setTextFormat(Qt::RichText);
  scanLabel_->setMinimumWidth(500);
  scanLabel_->setText(
      "<div style='font-size:15px;font-weight:700;color:#0f172a;'>"
      "正在扫描文件并检测加密类型…</div>");
  scanBar_ = new QProgressBar(scanDialog_);
  scanBar_->setFixedHeight(qMax(8, scanBar_->fontMetrics().height() * 2 / 3));
  scanBar_->setRange(0, 0);
  scanBar_->setAlignment(Qt::AlignCenter);
  scanBar_->setMinimumWidth(300);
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

void FileWorkspace::refreshWorkspace() {
  if (busy_ || scanning_) return;
  refreshPasswords();
  if (paths_.isEmpty()) {
    refreshPasswordFileValidation();
    rebuildTable();
    appendLog("工作区为空，已刷新密码文件匹配信息。");
    return;
  }
  taskFiles_.clear();
  taskFileSizes_.clear();
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  resumeAvailable_ = false;
  appendLog("正在重新扫描工作区并校验密码文件…");
  applyPaths({});
}

void FileWorkspace::rebuildDisplayRows() {
  displayRows_.clear();
  QSet<int> assignedFiles;
  auto appendFileRow = [this, &assignedFiles](int fileIndex) {
    if (fileIndex < 0 || fileIndex >= rowPaths_.size() || assignedFiles.contains(fileIndex)) return;
    assignedFiles.insert(fileIndex);
    displayRows_.append({rowPaths_.at(fileIndex), false, {fileIndex}});
  };
  if (paths_.isEmpty()) {
    for (int index = 0; index < rowPaths_.size(); ++index) appendFileRow(index);
    return;
  }
  for (const QString& root : paths_) {
    const QFileInfo info(root);
    if (!info.exists()) continue;
    if (info.isFile()) {
      for (int index = 0; index < rowPaths_.size(); ++index) {
        if (rowPaths_.at(index).compare(info.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
          appendFileRow(index);
          break;
        }
      }
      continue;
    }
    const QString rootPath = QDir::cleanPath(info.absoluteFilePath());
    DisplayRow folderRow;
    folderRow.path = rootPath;
    folderRow.isDirectory = true;
    for (int index = 0; index < rowPaths_.size(); ++index) {
      if (assignedFiles.contains(index)) continue;
      const QString filePath = QDir::cleanPath(rowPaths_.at(index));
      if (filePath.startsWith(rootPath + "/", Qt::CaseInsensitive))
        folderRow.fileIndices.append(index);
    }
    for (int fileIndex : folderRow.fileIndices) assignedFiles.insert(fileIndex);
    displayRows_.append(folderRow);
  }
  for (int index = 0; index < rowPaths_.size(); ++index) appendFileRow(index);
}

int FileWorkspace::displayRowForFile(int fileIndex) const {
  for (int index = 0; index < displayRows_.size(); ++index) {
    if (displayRows_.at(index).fileIndices.contains(fileIndex)) return index;
  }
  return -1;
}

int FileWorkspace::displayProgress(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size() || displayRows_.at(displayIndex).fileIndices.isEmpty())
    return 0;
  qint64 total = 0;
  for (int fileIndex : displayRows_.at(displayIndex).fileIndices)
    total += fileStates_.value(fileIndex, qMakePair(0, QString("待处理"))).first;
  return static_cast<int>(total / displayRows_.at(displayIndex).fileIndices.size());
}

QString FileWorkspace::displayStatus(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size() || displayRows_.at(displayIndex).fileIndices.isEmpty())
    return "待处理";
  bool allFinished = true;
  for (int fileIndex : displayRows_.at(displayIndex).fileIndices) {
    const QString status = fileStates_.value(fileIndex, qMakePair(0, QString("待处理"))).second;
    if (status.contains("失败")) return "失败";
    if (status.contains("已停止")) return "已停止";
    if (status.contains("处理中")) return "处理中";
    if (status.isEmpty() || status == "待处理") allFinished = false;
  }
  return allFinished ? "已完成" : "待处理";
}

qint64 FileWorkspace::displaySize(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size()) return 0;
  const DisplayRow& row = displayRows_.at(displayIndex);
  if (!row.isDirectory) return QFileInfo(row.path).size();
  qint64 total = 0;
  for (int fileIndex : row.fileIndices)
    total += QFileInfo(rowPaths_.at(fileIndex)).size();
  return total;
}

int FileWorkspace::displayEncryptedCount(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size()) return 0;
  int count = 0;
  for (int fileIndex : displayRows_.at(displayIndex).fileIndices)
    if (encryptedFiles_.contains(rowPaths_.at(fileIndex))) ++count;
  return count;
}

QString FileWorkspace::displayEncryptionStatus(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size()) return "未加密";
  const DisplayRow& row = displayRows_.at(displayIndex);
  const int total = row.fileIndices.size();
  const int encrypted = displayEncryptedCount(displayIndex);
  if (encrypted > 0 && encrypted < total) return "部分加密";
  bool hasLegacy = false;
  bool hasUpdated = false;
  for (int fileIndex : row.fileIndices) {
    const QString& path = rowPaths_.at(fileIndex);
    if (!encryptedFiles_.contains(path)) continue;
    if (updatedHeaderFiles_.contains(path)) hasUpdated = true;
    else if (EncryptTools::CryptoService::headerVersion(path) < 10) hasLegacy = true;
  }
  if (hasLegacy) return "旧版加密";
  if (hasUpdated) return "已更新";
  if (total > 0 && encrypted == total) return "已加密";
  return "未加密";
}

QIcon FileWorkspace::displayEncryptionIcon(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size()) return {};
  const int encrypted = displayEncryptedCount(displayIndex);
  const int total = displayRows_.at(displayIndex).fileIndices.size();
  if (encrypted > 0 && encrypted < total) return mixedEncryptionIcon();
  return fileTypeIcon(displayEncryptionStatus(displayIndex));
}

bool FileWorkspace::displayEncryptionMixed(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size()) return false;
  const int encrypted = displayEncryptedCount(displayIndex);
  const int total = displayRows_.at(displayIndex).fileIndices.size();
  return encrypted > 0 && encrypted < total;
}

QString FileWorkspace::displayValidation(int displayIndex) const {
  if (displayIndex < 0 || displayIndex >= displayRows_.size()) return {};
  const DisplayRow& row = displayRows_.at(displayIndex);
  if (!row.isDirectory) {
    if (!encryptedFiles_.contains(row.path)) return {};
    const int fileIndex = row.fileIndices.isEmpty() ? -1 : row.fileIndices.first();
    const QString validation = fileValidation_.value(fileIndex);
    return validation.startsWith("缺失") ? "缺失密码文件" : "已校验";
  }
  const int total = row.fileIndices.size();
  if (total == 0) return {};
  const int encrypted = displayEncryptedCount(displayIndex);
  if (encrypted == 0) return {};
  for (int fileIndex : row.fileIndices) {
    if (fileValidation_.value(fileIndex).startsWith("缺失")) return "缺失密码文件";
  }
  return "已校验";
}

void FileWorkspace::rebuildTable() {
  updatePager();
  const int visiblePageSize = kPaginationEnabled ? pageSize_ : qMax(1, displayRows_.size());
  const int start = currentPage_ * visiblePageSize;
  const int count = qMax(0, qMin(visiblePageSize, displayRows_.size() - start));
  table_->setRowCount(count);
  for (int row = 0; row < count; ++row) {
    const DisplayRow& displayRow = displayRows_.at(start + row);
    const QString path = displayRow.path;
    const QFileInfo info(path);
    auto* nameItem = new QTableWidgetItem(info.fileName());
    nameItem->setIcon(QIcon(info.isDir() ? ":/icons/ico/file-types/folder.ico" : ":/icons/ico/file-types/file.ico"));
    table_->setItem(row, 0, nameItem);
    table_->setItem(row, 1, new QTableWidgetItem(info.absoluteFilePath()));
    table_->item(row, 0)->setToolTip(info.fileName());
    table_->item(row, 1)->setToolTip(info.absoluteFilePath());
    table_->setItem(row, 2, new QTableWidgetItem(sizeText(displaySize(start + row))));
    const QString typeText = displayRow.isDirectory ? "文件夹" : "文件";
    auto* typeItem = new QTableWidgetItem(typeText);
    table_->setItem(row, 3, typeItem);
    table_->item(row, 3)->setToolTip(typeText);
    const QString statusText = displayEncryptionStatus(start + row);
    const auto state = qMakePair(displayProgress(start + row), statusText);
    table_->setItem(row, 5, new QTableWidgetItem(state.second));
    table_->item(row, 5)->setToolTip(state.second);
    if (state.second == "已匹配密码文件") {
      table_->item(row, 5)->setForeground(QBrush(QColor("#059669")));
      table_->item(row, 5)->setBackground(QBrush(QColor("#ecfdf5")));
    } else if (state.second == "缺失密码文件") {
      table_->item(row, 5)->setForeground(QBrush(QColor("#d97706")));
      table_->item(row, 5)->setBackground(QBrush(QColor("#fffbeb")));
    } else if (state.second == "密码文件错误") {
      table_->item(row, 5)->setForeground(QBrush(QColor("#dc2626")));
      table_->item(row, 5)->setBackground(QBrush(QColor("#fef2f2")));
    } else if (state.second == "密码文件缺失") {
      table_->item(row, 5)->setForeground(QBrush(QColor("#d97706")));
      table_->item(row, 5)->setBackground(QBrush(QColor("#fffbeb")));
    } else if (state.second == "解密失败") {
      table_->item(row, 5)->setForeground(QBrush(QColor("#dc2626")));
      table_->item(row, 5)->setBackground(QBrush(QColor("#fef2f2")));
    }
    table_->setItem(row, 4, table_->takeItem(row, 5));
    const bool mixed = displayEncryptionMixed(start + row);
    table_->item(row, 4)->setIcon(mixed ? QIcon() : displayEncryptionIcon(start + row));
    table_->item(row, 4)->setData(MixedEncryptionRole, mixed);
    if (statusText == "已加密") {
      table_->item(row, 4)->setForeground(QBrush(QColor("#059669")));
      table_->item(row, 4)->setBackground(QBrush(QColor("#ecfdf5")));
    } else if (statusText == "部分加密") {
      table_->item(row, 4)->setForeground(QBrush(QColor("#d97706")));
      table_->item(row, 4)->setBackground(QBrush(QColor("#fffbeb")));
    }
    const QString validation = displayValidation(start + row);
    table_->setItem(row, 6, new QTableWidgetItem(validation));
    table_->item(row, 6)->setToolTip(validation);
    if (!validation.isEmpty())
      table_->item(row, 6)->setIcon(QIcon(":/icons/ico/file-types/password-key.ico"));
    if (validation == "已校验") {
      table_->item(row, 6)->setForeground(QBrush(QColor("#059669")));
      table_->item(row, 6)->setBackground(QBrush(QColor("#ecfdf5")));
    } else if (validation == "部分加密") {
      table_->item(row, 6)->setForeground(QBrush(QColor("#d97706")));
      table_->item(row, 6)->setBackground(QBrush(QColor("#fffbeb")));
    }
    if (validation.startsWith("已匹配")) {
      table_->item(row, 6)->setForeground(QBrush(QColor("#059669")));
      table_->item(row, 6)->setBackground(QBrush(QColor("#ecfdf5")));
    } else if (validation.startsWith("缺失密码文件")) {
      table_->item(row, 6)->setForeground(QBrush(QColor("#d97706")));
      table_->item(row, 6)->setBackground(QBrush(QColor("#fffbeb")));
    }
    auto* progressItem = new QTableWidgetItem;
    progressItem->setData(Qt::UserRole, state.first);
    table_->setItem(row, 5, progressItem);
  }
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
}

void FileWorkspace::onScanProgress(int scanned, int total, const QString& currentPath) {
  if (scanDialog_.isNull()) return;
  scanBar_->setRange(0, total);
  scanBar_->setValue(scanned);
  scanLabel_->setText(QString(
      "<div style='font-size:15px;font-weight:700;color:#0f172a;'>"
      "正在扫描文件并检测加密类型…</div>"
      "<div style='margin-top:6px;'>%1<br/>%2/%3</div>")
      .arg(currentPath.toHtmlEscaped()).arg(scanned).arg(total));
}

void FileWorkspace::refreshPasswordFileValidation() {
  fileValidation_.clear();
  const QHash<QByteArray, QString> passwordIndex = passwordIndex_;
  int matchedPasswordFiles = 0;
  int missingPasswordFiles = 0;
  for (int index = 0; index < rowPaths_.size(); ++index) {
    const QString& path = rowPaths_.at(index);
    if (!encryptedFiles_.contains(path)) continue;
    const QList<QByteArray> hashes = EncryptTools::CryptoService::passwordFileHashes(path);
    QSet<QByteArray> uniqueHashes;
    for (const QByteArray& hash : hashes) uniqueHashes.insert(hash);
    int matchedCount = 0;
    for (const QByteArray& hash : uniqueHashes) {
      if (passwordIndex.contains(hash)) ++matchedCount;
    }
    const int totalCount = uniqueHashes.size();
    const bool matched = totalCount > 0 && matchedCount == totalCount;
    if (matched) {
      fileValidation_[index] = totalCount > 1
          ? QString("已匹配多个密码文件（%1）").arg(totalCount)
          : "已匹配密码文件";
    } else {
      fileValidation_[index] = totalCount > 0
          ? QString("缺失密码文件（%1/%2）").arg(matchedCount).arg(totalCount)
          : "缺失密码文件";
    }
    if (matched)
      ++matchedPasswordFiles;
    else
      ++missingPasswordFiles;
  }
  if (!encryptedFiles_.isEmpty()) {
    appendLog(QString("密码文件匹配：已匹配 %1，缺失 %2")
        .arg(matchedPasswordFiles).arg(missingPasswordFiles));
  }
}

void FileWorkspace::onScanFinished(const QStringList& files, const QStringList& encryptedFiles) {
  scanning_ = false;
  if (!scanCanceled_.load()) {
    rowPaths_ = files;
    rebuildDisplayRows();
    encryptedFiles_.clear();
    decryptedFiles_.clear();
    updatedHeaderFiles_.clear();
    fileStates_.clear();
    for (const QString& path : encryptedFiles) encryptedFiles_.insert(path);
    const QString suffix = suffixCombo_->currentText().trimmed();
    for (const QString& path : files) {
      if (!encryptedFiles_.contains(path) && hasEncryptionSuffix(path, suffix))
        decryptedFiles_.insert(path);
    }
    refreshPasswordFileValidation();
    currentPage_ = 0;
    rebuildTable();
    showLoadedFileCounts_ = true;
    updateFileCounts();
    progressPanel_->setVisible(!files.isEmpty());
    totalProgress_->hide();
    totalProgressLabel_->hide();
    taskStateLabel_->hide();
    completionLabel_->hide();
    appendLog(QString("工作区加载完成：总文件 %1，已加密 %2，未加密 %3。")
        .arg(files.size()).arg(encryptedFiles_.size()).arg(files.size() - encryptedFiles_.size()));
    fileCountLabel_->hide();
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
  updateHeaderButton_->setEnabled(true);
}

void FileWorkspace::updatePager() {
  if (!kPaginationEnabled) {
    currentPage_ = 0;
    pagerWidget_->hide();
    return;
  }
  const int totalPages = qMax(1, (displayRows_.size() + pageSize_ - 1) / pageSize_);
  currentPage_ = qBound(0, currentPage_, totalPages - 1);
  pagerWidget_->setVisible(displayRows_.size() > pageSize_);
  pageLabel_->setText(QString("第 %1 / %2 页  共 %3 条")
      .arg(currentPage_ + 1).arg(totalPages).arg(displayRows_.size()));
  previousPageButton_->setEnabled(currentPage_ > 0);
  nextPageButton_->setEnabled(currentPage_ + 1 < totalPages);
}

void FileWorkspace::previousPage() {
  if (currentPage_ <= 0) return;
  --currentPage_;
  rebuildTable();
}

void FileWorkspace::nextPage() {
  const int totalPages = qMax(1, (displayRows_.size() + pageSize_ - 1) / pageSize_);
  if (currentPage_ + 1 >= totalPages) return;
  ++currentPage_;
  rebuildTable();
}

void FileWorkspace::changePageSize(int index) {
  pageSize_ = pageSizeCombo_->itemData(index).toInt();
  currentPage_ = 0;
  rebuildTable();
}

void FileWorkspace::sortByColumn(int column) {
  if (busy_ || scanning_ || !taskFiles_.isEmpty() || displayRows_.size() < 2) {
    if (busy_ || scanning_ || !taskFiles_.isEmpty())
      appendLog("警告：任务运行或存在未完成任务时暂不支持排序。");
    return;
  }
  if (column < 0 || column >= table_->columnCount()) return;
  if (sortColumn_ == column)
    sortOrder_ = sortOrder_ == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder;
  else
    sortOrder_ = Qt::AscendingOrder;
  sortColumn_ = column;

  QList<int> order;
  for (int index = 0; index < displayRows_.size(); ++index) order.append(index);
  auto displayText = [this, column](int index) {
    const DisplayRow& row = displayRows_.at(index);
    const QFileInfo info(row.path);
    if (column == 0) return info.fileName();
    if (column == 1) return info.absoluteFilePath();
    if (column == 2) return sizeText(displaySize(index));
    if (column == 3) return row.isDirectory ? QString("文件夹") : QString("文件");
    if (column == 4) return displayEncryptionStatus(index);
    if (column == 5) return QString::number(displayProgress(index));
    if (column == 6) return displayValidation(index);
    return QString();
  };
  auto lessThan = [&](int left, int right) {
    if (column == 0) {
      const bool leftDirectory = displayRows_.at(left).isDirectory;
      const bool rightDirectory = displayRows_.at(right).isDirectory;
      if (leftDirectory != rightDirectory) return leftDirectory;
    }
    if (column == 5 && displayProgress(left) != displayProgress(right))
      return displayProgress(left) < displayProgress(right);
    const QString leftText = displayText(left);
    const QString rightText = displayText(right);
    if (leftText.compare(rightText, Qt::CaseInsensitive) != 0)
      return leftText.compare(rightText, Qt::CaseInsensitive) < 0;
    return displayRows_.at(left).path.compare(displayRows_.at(right).path, Qt::CaseInsensitive) < 0;
  };
  std::stable_sort(order.begin(), order.end(), [&](int left, int right) {
    return sortOrder_ == Qt::AscendingOrder ? lessThan(left, right) : lessThan(right, left);
  });

  QList<DisplayRow> sortedRows;
  QStringList sortedPaths;
  QHash<int, QString> sortedValidation;
  QHash<int, QPair<int, QString>> sortedStates;
  for (int newIndex = 0; newIndex < order.size(); ++newIndex) {
    const int oldIndex = order.at(newIndex);
    DisplayRow row = displayRows_.at(oldIndex);
    row.fileIndices.clear();
    for (int oldFileIndex : displayRows_.at(oldIndex).fileIndices) {
      const int newFileIndex = sortedPaths.size();
      sortedPaths.append(rowPaths_.at(oldFileIndex));
      row.fileIndices.append(newFileIndex);
      if (fileValidation_.contains(oldFileIndex))
        sortedValidation.insert(newFileIndex, fileValidation_.value(oldFileIndex));
      if (fileStates_.contains(oldFileIndex))
        sortedStates.insert(newFileIndex, fileStates_.value(oldFileIndex));
    }
    sortedRows.append(row);
  }
  rowPaths_ = sortedPaths;
  fileValidation_ = sortedValidation;
  fileStates_ = sortedStates;
  displayRows_ = sortedRows;
  currentPage_ = 0;
  table_->horizontalHeader()->setSortIndicator(column, sortOrder_);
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
  updateLoadedFileCounts();
  if (!taskFiles_.isEmpty()) {
    int completedCount = 0;
    int skippedCount = 0;
    for (int index = 0; index < taskFiles_.size(); ++index) {
      const QString status = fileStates_.value(
          index, qMakePair(0, QString("待处理"))).second;
      if (status == "已完成") ++completedCount;
      if (status == "已加密-跳过" || status == "跳过" ||
          status == "临时文件-跳过" || status == "密码文件错误" ||
          status == "密码文件缺失" || status == "解密失败")
        ++skippedCount;
    }
    if (fileStates_.isEmpty()) completedCount = taskCompleted_;
    const int totalCount = taskFiles_.size();
    if (lastEncrypt_) {
      fileCountLabel_->setText(QString("已加密 %1/%2 · 已跳过 %3")
          .arg(completedCount).arg(totalCount).arg(skippedCount));
      fileCountLabel_->setToolTip(QString("已加密：%1，已跳过：%2，总文件数：%3")
          .arg(completedCount).arg(skippedCount).arg(totalCount));
    } else {
      fileCountLabel_->setText(QString("已解密 %1/%2 · 已跳过 %3")
          .arg(completedCount).arg(totalCount).arg(skippedCount));
      fileCountLabel_->setToolTip(QString("已解密：%1，已跳过：%2，总文件数：%3")
          .arg(completedCount).arg(skippedCount).arg(totalCount));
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

void FileWorkspace::updateLoadedFileCounts() {
  int encryptedCount = 0;
  for (const QString& path : rowPaths_) {
    if (encryptedFiles_.contains(path)) ++encryptedCount;
  }
  const int totalCount = rowPaths_.size();
  const int unencryptedCount = qMax(0, totalCount - encryptedCount);
  loadedFileCountLabel_->setText(QString("共 %1 个 · 已加密 %2 · 未加密 %3")
      .arg(totalCount).arg(encryptedCount).arg(unencryptedCount));
  loadedFileCountLabel_->setToolTip(QString("加载文件总数：%1\n已加密：%2\n未加密：%3")
      .arg(totalCount).arg(encryptedCount).arg(unencryptedCount));
  loadedFileCountLabel_->setVisible(showLoadedFileCounts_ && totalCount > 0);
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
          ? outputPath(root, true, true, suffix, randomName, lastAllowEncrypted_)
          : decryptedDestinationPath(root, suffix);
      if (QFileInfo::exists(candidate)) {
        refreshedRoots.append(candidate);
        appendFile(candidate);
      }
    }
  }

  QHash<QString, QPair<int, QString>> previousStates;
  for (int index = 0; index < rowPaths_.size(); ++index)
    previousStates.insert(rowPaths_.at(index), fileStates_.value(index));
  paths_ = refreshedRoots;
  rowPaths_ = refreshedFiles;
  rebuildDisplayRows();
  encryptedFiles_.clear();
  decryptedFiles_.clear();
  for (const QString& path : rowPaths_) {
    if (EncryptTools::CryptoService::isWxEncryptedFile(path))
      encryptedFiles_.insert(path);
    else if (hasEncryptionSuffix(path, suffix))
      decryptedFiles_.insert(path);
  }
  refreshPasswordFileValidation();
  fileStates_.clear();
  for (int index = 0; index < rowPaths_.size(); ++index) {
    const auto state = previousStates.constFind(rowPaths_.at(index));
    if (state != previousStates.cend()) fileStates_.insert(index, state.value());
  }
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

QString FileWorkspace::cellDisplayText(int row, int column) const {
  if (row < 0 || row >= table_->rowCount() || column < 0 || column >= table_->columnCount())
    return {};
  if (column == 5) {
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

void FileWorkspace::showFileDetails(int row) {
  const int displayIndex = currentPage_ * pageSize_ + row;
  if (displayIndex < 0 || displayIndex >= displayRows_.size()) return;
  const DisplayRow& displayRow = displayRows_.at(displayIndex);
  const QFileInfo info(displayRow.path);
  auto showDetails = [this](const QString& title, const QString& details) {
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    auto* detailsEdit = new QTextEdit(&dialog);
    detailsEdit->setReadOnly(true);
    detailsEdit->setPlainText(details);
    layout->addWidget(detailsEdit);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(680, 460);
    dialog.exec();
  };

  if (displayRow.isDirectory) {
    const QString details = QString("名称：%1\n路径：%2\n类型：文件夹\n工作区文件数：%3\n总大小：%4\n已加密文件数：%5\n创建时间：%6\n修改时间：%7\n")
        .arg(info.fileName())
        .arg(info.absoluteFilePath())
        .arg(displayRow.fileIndices.size())
        .arg(sizeText(displaySize(displayIndex)))
        .arg(displayEncryptedCount(displayIndex))
        .arg(info.birthTime().isValid() ? info.birthTime().toString("yyyy-MM-dd HH:mm:ss") : "未知")
        .arg(info.lastModified().toString("yyyy-MM-dd HH:mm:ss"));
    showDetails("文件夹详细信息", details);
    return;
  }

  const int index = displayRows_.at(displayIndex).fileIndices.isEmpty()
      ? -1 : displayRows_.at(displayIndex).fileIndices.first();
  if (index < 0 || index >= rowPaths_.size()) return;
  const QString path = rowPaths_.at(index);
  const bool encrypted = EncryptTools::CryptoService::isWxEncryptedFile(path);
  const QMimeDatabase mimeDatabase;
  const QString mimeType = mimeDatabase.mimeTypeForFile(path).comment();
  QString baseDetails = QString("文件：%1\n路径：%2\n大小：%3\n文件类型：%4\n后缀：%5\n加密状态：%6\n创建时间：%7\n修改时间：%8\n")
      .arg(info.fileName())
      .arg(info.absoluteFilePath())
      .arg(sizeText(info.size()))
      .arg(mimeType.isEmpty() ? "未知" : mimeType)
      .arg(info.suffix().isEmpty() ? "无" : info.suffix())
      .arg(encrypted ? "已加密" : "未加密")
      .arg(info.birthTime().isValid() ? info.birthTime().toString("yyyy-MM-dd HH:mm:ss") : "未知")
      .arg(info.lastModified().toString("yyyy-MM-dd HH:mm:ss"));
  if (!encrypted) {
    showDetails("文件详细信息", baseDetails);
    return;
  }

  const QList<QList<QByteArray>> layers = EncryptTools::CryptoService::passwordFileLayers(path);
  const QList<QString> storedNames = EncryptTools::CryptoService::passwordFileNames(path);
  const QHash<QByteArray, QString> passwordIndex = passwordIndex_;
  const QDateTime encryptedAt = EncryptTools::CryptoService::encryptionTime(path);
  const EncryptTools::Algorithm algorithm = EncryptTools::CryptoService::algorithm(path);
  const int keySizeBits = EncryptTools::CryptoService::keySizeBits(path);
  const qint64 plaintextLength = EncryptTools::CryptoService::plaintextLength(path);
  const QString contentType = EncryptTools::CryptoService::contentType(path);
  const QString algorithmText = algorithm == EncryptTools::Algorithm::AesGcm
      ? QString("AES-%1-GCM").arg(keySizeBits)
      : QString("AES-%1-CBC + HMAC-SHA256").arg(keySizeBits);
  QString details;
  details += QString("文件：%1\n大小：%2\n文件类型：%3\n加密算法：%4\n密钥长度：%5 位\nKDF：%6\nPBKDF2 迭代：%7\n明文大小：%8\n加密时间：%9\n加密层数：%10\n")
      .arg(QFileInfo(path).fileName())
      .arg(sizeText(QFileInfo(path).size()))
      .arg(contentType.isEmpty() ? "未记录（旧版文件）" : contentType)
      .arg(algorithmText)
      .arg(keySizeBits)
      .arg(EncryptTools::CryptoService::kdfId(path) == 1 ? "1（PBKDF2-HMAC-SHA256）" : "未知")
      .arg(EncryptTools::CryptoService::iterations(path))
      .arg(plaintextLength >= 0 ? sizeText(plaintextLength) : "未记录（旧版文件）")
      .arg(encryptedAt.isValid() ? encryptedAt.toString("yyyy-MM-dd HH:mm:ss")
                                 : "未记录（旧版文件）")
      .arg(layers.size());

  details = QString("加密状态：已加密\n路径：%1\n后缀：%2\n创建时间：%3\n修改时间：%4\n\n%5")
      .arg(info.absoluteFilePath())
      .arg(info.suffix().isEmpty() ? "无" : info.suffix())
      .arg(info.birthTime().isValid() ? info.birthTime().toString("yyyy-MM-dd HH:mm:ss") : "未知")
      .arg(info.lastModified().toString("yyyy-MM-dd HH:mm:ss"))
      .arg(details);
  details += QString("\n原始文件名：%1\n文件头版本：%2\n文件头大小：%3 字节\n")
      .arg(EncryptTools::CryptoService::originalFileName(path))
      .arg(EncryptTools::CryptoService::headerVersion(path))
      .arg(EncryptTools::CryptoService::headerSize(path));

  int nameIndex = 0;
  for (int layerIndex = 0; layerIndex < layers.size(); ++layerIndex) {
    const QList<QByteArray>& layer = layers.at(layerIndex);
    details += QString("\n第 %1 层（%2 个密码文件）\n")
        .arg(layerIndex + 1).arg(layer.size());
    for (const QByteArray& hash : layer) {
      const QString matchedPath = passwordIndex.value(hash);
      const QString storedName = storedNames.value(nameIndex++);
      const QString displayName = !matchedPath.isEmpty()
          ? QFileInfo(matchedPath).fileName()
          : (storedName.isEmpty() ? "未知名称（旧版文件未记录）" : storedName);
      details += QString("密码文件：%1 [%2]\nSHA-256：%3\n")
          .arg(displayName, matchedPath.isEmpty() ? "缺失" : "已匹配",
               QString::fromLatin1(hash.toHex()));
    }
  }

  QDialog dialog(this);
  dialog.setWindowTitle("加密文件信息");
  auto* layout = new QVBoxLayout(&dialog);
  auto* detailsEdit = new QTextEdit(&dialog);
  detailsEdit->setReadOnly(true);
  detailsEdit->setPlainText(details);
  layout->addWidget(detailsEdit);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  dialog.resize(680, 460);
  dialog.exec();
}

void FileWorkspace::showPasswordFileDetails(int row) {
  const int displayIndex = currentPage_ * pageSize_ + row;
  if (displayIndex < 0 || displayIndex >= displayRows_.size())
    return;
  const DisplayRow& displayRow = displayRows_.at(displayIndex);
  auto showPopup = [this](const QStringList& lines) -> QLabel* {
    if (passwordDetailsPopup_) passwordDetailsPopup_->deleteLater();
    auto* dialog = new QDialog(this);
    passwordDetailsPopup_ = dialog;
    dialog->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
    dialog->setAttribute(Qt::WA_ShowWithoutActivating);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 6, 8, 6);
    auto* label = new QLabel(lines.join("\n\n"), dialog);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setMinimumWidth(420);
    label->setStyleSheet(
        "background:#ffffff;color:#0f172a;border:1px solid #cbd5e1;"
        "border-radius:4px;padding:6px 8px;");
    layout->addWidget(label);
    dialog->installEventFilter(this);
    dialog->adjustSize();
    const QRect bounds = window()->frameGeometry();
    const QPoint desired = QCursor::pos() + QPoint(12, 12);
    const int maxX = qMax(bounds.left() + 4,
        bounds.right() - dialog->width() - 4);
    const int maxY = qMax(bounds.top() + 4,
        bounds.bottom() - dialog->height() - 4);
    dialog->move(qBound(bounds.left() + 4, desired.x(), maxX),
                 qBound(bounds.top() + 4, desired.y(), maxY));
    dialog->show();
    return label;
  };

  if (displayRow.isDirectory) {
    const QHash<QByteArray, QString> passwordIndex = passwordIndex_;
    QStringList encryptedPaths;
    for (int fileIndex : displayRow.fileIndices) {
      const QString& filePath = rowPaths_.at(fileIndex);
      if (encryptedFiles_.contains(filePath)) encryptedPaths.append(filePath);
    }
    const QString folderName = QFileInfo(displayRow.path).fileName();
    QPointer<QLabel> loadingLabel = showPopup(
        {QString("文件夹：%1").arg(folderName), "正在加载密码文件信息…"});
    QThreadPool::globalInstance()->start(
        [this, encryptedPaths, folderName, passwordIndex, loadingLabel] {
    QSet<QByteArray> seenHashes;
    QStringList lines;
    lines.append(QString("文件夹：%1").arg(folderName));
    for (const QString& filePath : encryptedPaths) {
      const QList<QByteArray> hashes = EncryptTools::CryptoService::passwordFileHashes(filePath);
      const QList<QString> storedNames = EncryptTools::CryptoService::passwordFileNames(filePath);
      for (int hashIndex = 0; hashIndex < hashes.size(); ++hashIndex) {
        const QByteArray& hash = hashes.at(hashIndex);
        if (seenHashes.contains(hash)) continue;
        seenHashes.insert(hash);
        const QString passwordPath = passwordIndex.value(hash);
        if (!passwordPath.isEmpty()) {
          lines.append(QString("%1 [已校验]\nSHA-256：%2")
              .arg(QFileInfo(passwordPath).fileName(), QString::fromLatin1(hash.toHex())));
        } else {
          QString storedName = storedNames.value(hashIndex);
          if (storedName.isEmpty()) storedName = PasswordService::knownPasswordName(hash);
          const QString displayName = storedName.isEmpty() ? "未知名称（旧版文件未记录）" : storedName;
          lines.append(QString("%1 [缺失]\nSHA-256：%2")
              .arg(displayName, QString::fromLatin1(hash.toHex())));
        }
      }
    }
    if (seenHashes.isEmpty()) lines.append("该文件夹没有可显示的密码文件信息。");
    QMetaObject::invokeMethod(this, [this, lines, loadingLabel] {
      if (!loadingLabel) return;
      loadingLabel->setText(lines.join("\n\n"));
      if (auto* dialog = qobject_cast<QDialog*>(loadingLabel->parentWidget()))
        dialog->adjustSize();
    }, Qt::QueuedConnection);
    });
    return;
  }

  const int index = displayRows_.at(displayIndex).fileIndices.isEmpty()
      ? -1 : displayRows_.at(displayIndex).fileIndices.first();
  if (index < 0 || index >= rowPaths_.size()) return;
  const QString path = rowPaths_.at(index);
  const QList<QByteArray> hashes = EncryptTools::CryptoService::passwordFileHashes(path);
  const QList<QString> storedNames = EncryptTools::CryptoService::passwordFileNames(path);
  const QHash<QByteArray, QString> passwordIndex = passwordIndex_;
  QStringList lines;
  for (int hashIndex = 0; hashIndex < hashes.size(); ++hashIndex) {
    const QByteArray& hash = hashes.at(hashIndex);
    const QString passwordPath = passwordIndex.value(hash);
    if (!passwordPath.isEmpty()) {
      lines.append(QString("%1 [已校验]\nSHA-256：%2")
          .arg(QFileInfo(passwordPath).fileName(), QString::fromLatin1(hash.toHex())));
    } else {
      QString storedName = storedNames.value(hashIndex);
      if (storedName.isEmpty()) storedName = PasswordService::knownPasswordName(hash);
      const QString displayName = storedName.isEmpty()
          ? "未知名称（旧版文件未记录）"
          : storedName;
      lines.append(QString("%1 [缺失]\nSHA-256：%2")
          .arg(displayName, QString::fromLatin1(hash.toHex())));
    }
  }
  if (lines.isEmpty()) {
    lines.append(QString("文件：%1\n无法读取密码文件信息：文件头版本不受支持或信息损坏。")
        .arg(QFileInfo(path).fileName()));
  }

  showPopup(lines);
}

void FileWorkspace::onFileDoubleClicked(const QModelIndex& index) {
  if (!index.isValid()) return;
  if (index.column() == 0) {
    showFileDetails(index.row());
    return;
  }
  if (index.column() == 6)
    showPasswordFileDetails(index.row());
  else
    copyCellText(index.row(), index.column());
}

bool FileWorkspace::eventFilter(QObject* watched, QEvent* event) {
  if ((watched == workspaceSplitter_ || watched == contentSplitter_) &&
      (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
    const QPoint contentPosition = contentSplitter_->mapTo(this, QPoint(0, 0));
    const int buttonY = controlsCollapsed_ ? contentPosition.y() + 2
                                           : contentPosition.y() - collapseButton_->height();
    collapseButton_->move(contentPosition.x() +
                          (contentSplitter_->width() - collapseButton_->width()) / 2,
                          buttonY);
    collapseButton_->raise();
  }
  if ((watched == table_ || watched == table_->viewport()) && event->type() == QEvent::Resize)
    QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  if (watched == table_->horizontalHeader()->viewport() &&
      event->type() == QEvent::MouseButtonRelease) {
    const auto* mouseEvent = static_cast<QMouseEvent*>(event);
    if (mouseEvent->button() == Qt::LeftButton)
      QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  }
  return QWidget::eventFilter(watched, event);
}

void FileWorkspace::updateFileProgress(int index, int value) {
  value = qBound(0, value, 100);
  fileStates_[index] = qMakePair(value, fileStates_.value(index, qMakePair(0, QString())).second);
  const int displayIndex = displayRowForFile(index);
  const int pageStart = currentPage_ * pageSize_;
  if (displayIndex < pageStart || displayIndex >= pageStart + table_->rowCount()) return;
  const int row = displayIndex - pageStart;
  if (QTableWidgetItem* item = table_->item(row, 5)) {
    item->setData(Qt::UserRole, displayProgress(displayIndex));
    table_->update(table_->model()->index(row, 5));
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
  else if (EncryptTools::CryptoService::isWxEncryptedFile(outputPath))
    encryptedFiles_.insert(outputPath);
  else if (hasEncryptionSuffix(outputPath, suffixCombo_->currentText().trimmed()))
    decryptedFiles_.insert(outputPath);

  const int displayIndex = displayRowForFile(index);
  if (displayIndex >= 0 && !displayRows_[displayIndex].isDirectory)
    displayRows_[displayIndex].path = outputPath;
  const int pageStart = currentPage_ * pageSize_;
  if (displayIndex >= pageStart && displayIndex < pageStart + table_->rowCount()) {
    const int row = displayIndex - pageStart;
    const QFileInfo info(outputPath);
    if (!displayRows_[displayIndex].isDirectory) {
      if (QTableWidgetItem* item = table_->item(row, 0)) {
        item->setText(info.fileName());
        item->setToolTip(info.fileName());
        item->setIcon(QIcon(":/icons/ico/file-types/file.ico"));
      }
      if (QTableWidgetItem* item = table_->item(row, 1)) {
        item->setText(info.absoluteFilePath());
        item->setToolTip(info.absoluteFilePath());
      }
    }
    if (QTableWidgetItem* item = table_->item(row, 2))
      item->setText(sizeText(displaySize(displayIndex)));
    if (QTableWidgetItem* item = table_->item(row, 3)) {
      item->setText(displayRows_[displayIndex].isDirectory ? "文件夹" : "文件");
      item->setIcon({});
    }
    const QString statusText = displayEncryptionStatus(displayIndex);
    if (QTableWidgetItem* item = table_->item(row, 4)) {
      item->setText(statusText);
      item->setToolTip(statusText);
      const bool mixed = displayEncryptionMixed(displayIndex);
      item->setIcon(mixed ? QIcon() : displayEncryptionIcon(displayIndex));
      item->setData(MixedEncryptionRole, mixed);
    }
    const QString validation = displayValidation(displayIndex);
    if (QTableWidgetItem* item = table_->item(row, 6)) {
      item->setText(validation);
      item->setToolTip(validation);
      item->setIcon(validation.isEmpty() ? QIcon()
          : QIcon(":/icons/ico/file-types/password-key.ico"));
    }
  }
  updateFileCounts();
}

void FileWorkspace::updateFileActiveOutput(int index, const QString& outputPath) {
  if (index < 0 || index >= taskFiles_.size()) return;
  if (outputPath.isEmpty())
    fileActiveOutputs_.remove(index);
  else
    fileActiveOutputs_.insert(index, outputPath);
}

void FileWorkspace::updateFileStatus(int index, const QString& status) {
  if (status == "已更新" && index >= 0 && index < rowPaths_.size())
    updatedHeaderFiles_.insert(rowPaths_.at(index));
  fileStates_[index] = qMakePair(fileStates_.value(index, qMakePair(0, QString())).first, status);
  updateFileCounts();
  const int displayIndex = displayRowForFile(index);
  const int pageStart = currentPage_ * pageSize_;
  if (displayIndex < pageStart || displayIndex >= pageStart + table_->rowCount()) return;
  const int row = displayIndex - pageStart;
  const QString statusText = taskKind_ == TaskKind::HeaderUpdate
      ? status : displayEncryptionStatus(displayIndex);
  if (QTableWidgetItem* item = table_->item(row, 4)) {
    item->setText(statusText);
    item->setToolTip(statusText);
    const bool mixed = displayEncryptionMixed(displayIndex);
    item->setIcon(mixed ? QIcon() : displayEncryptionIcon(displayIndex));
    item->setData(MixedEncryptionRole, mixed);
  }
  const QString validation = displayValidation(displayIndex);
  if (QTableWidgetItem* item = table_->item(row, 6)) {
    item->setText(validation);
    item->setToolTip(validation);
    item->setIcon(validation.isEmpty() ? QIcon()
        : QIcon(":/icons/ico/file-types/password-key.ico"));
  }
  if (QTableWidgetItem* item = table_->item(row, 5))
    item->setData(Qt::UserRole, displayProgress(displayIndex));
  if (displayIndex < 0) {
  const bool isDirectory = displayRows_[displayIndex].isDirectory;
  const QString completedType = isDirectory ? QString() : completedTypeText(status, lastEncrypt_);
  if (!completedType.isEmpty()) {
    if (QTableWidgetItem* item = table_->item(row, 3)) {
      item->setText(completedType);
      item->setToolTip(completedType);
      item->setIcon(fileTypeIcon(completedType));
    }
  }
  if (QTableWidgetItem* item = table_->item(row, 5)) {
    const QString displayStatusText = isDirectory ? displayStatus(displayIndex) : status;
    item->setText(displayStatusText);
    item->setToolTip(displayStatusText);
    if (status == "已匹配密码文件") {
      item->setForeground(QBrush(QColor("#059669")));
      item->setBackground(QBrush(QColor("#ecfdf5")));
    } else if (status == "缺失密码文件") {
      item->setForeground(QBrush(QColor("#d97706")));
      item->setBackground(QBrush(QColor("#fffbeb")));
    } else if (status == "密码文件错误") {
      item->setForeground(QBrush(QColor("#dc2626")));
      item->setBackground(QBrush(QColor("#fef2f2")));
    } else if (status == "密码文件缺失") {
      item->setForeground(QBrush(QColor("#d97706")));
      item->setBackground(QBrush(QColor("#fffbeb")));
    } else if (status == "解密失败") {
      item->setForeground(QBrush(QColor("#dc2626")));
      item->setBackground(QBrush(QColor("#fef2f2")));
    } else {
      item->setForeground(QBrush());
      item->setBackground(QBrush());
    }
  }
  }
}

void FileWorkspace::updateOverallProgress(int completed, int total, qint64 completedBytes,
                                          qint64 totalBytes, qint64 elapsedMilliseconds,
                                          qint64 remainingMilliseconds) {
  taskElapsedMs_ = elapsedMilliseconds;
  const bool useBytes = totalBytes > 0;
  const qint64 progressTotal = useBytes ? totalBytes : total;
  const qint64 progressDone = useBytes
      ? qBound<qint64>(0, completedBytes, totalBytes)
      : qBound(0, completed, total);
  const int filePercent = total > 0 ? qBound(0, completed * 100 / total, 100) : 0;
  const int dataPercent = progressTotal > 0
      ? static_cast<int>(static_cast<double>(progressDone) * 100.0 / progressTotal)
      : filePercent;
  const int combinedPercent = EncryptTools::combinedProgressPercent(
      completed, total, completedBytes, totalBytes);
  totalProgress_->setValue(combinedPercent);
  QString estimate = "--:--";
  const bool allFilesCompleted = total > 0 && completed >= total;
  const bool allBytesCompleted = !useBytes || completedBytes >= totalBytes;
  if (allFilesCompleted && allBytesCompleted) {
    estimate = "已完成";
  } else if (remainingMilliseconds >= 0) {
    const int safeMilliseconds = static_cast<int>(qMin<qint64>(
        remainingMilliseconds, std::numeric_limits<int>::max()));
    estimate = QTime(0, 0).addMSecs(safeMilliseconds).toString("HH:mm:ss");
  } else if ((progressDone > 0 || completed > 0) && elapsedMilliseconds > 0) {
    qint64 fallbackRemainingMs = 0;
    if (useBytes && progressDone < progressTotal) {
      const double bytesPerMillisecond = static_cast<double>(progressDone) /
                                         elapsedMilliseconds;
      if (bytesPerMillisecond > 0.0)
        fallbackRemainingMs = static_cast<qint64>(
            (progressTotal - progressDone) / bytesPerMillisecond);
    }
    if (total > completed) {
      const qint64 fileRemainingMs = elapsedMilliseconds * (total - completed) /
                                     qMax(1, completed);
      fallbackRemainingMs = qMax(fallbackRemainingMs, fileRemainingMs);
    }
    const int safeMilliseconds = static_cast<int>(qMin<qint64>(
        fallbackRemainingMs, std::numeric_limits<int>::max()));
    estimate = QTime(0, 0).addMSecs(safeMilliseconds).toString("HH:mm:ss");
  } else if (total > 0) {
    estimate = "计算中";
  }
  const int displayCompleted = qBound(0, completed, total);
  if (taskKind_ == TaskKind::FileCrypto) {
    totalProgressLabel_->setText(QString("文件 %1/%2（%3%）· 预计剩余 %4")
        .arg(displayCompleted).arg(total).arg(combinedPercent).arg(estimate));
  } else {
    totalProgressLabel_->setText(QString("文件 %1/%2（%3%） · 数据 %4% · 综合 %5% · 剩余 %6")
        .arg(displayCompleted).arg(total).arg(filePercent).arg(dataPercent)
        .arg(combinedPercent).arg(estimate));
  }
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

void FileWorkspace::pastePaths() {
  const QMimeData* mimeData = QApplication::clipboard()->mimeData();
  if (!mimeData) return;
  QStringList paths;
  for (const QUrl& url : mimeData->urls()) {
    if (url.isLocalFile()) paths.append(url.toLocalFile());
  }
  const QStringList textPaths = QApplication::clipboard()->text().split(
      QRegularExpression("[\\r\\n]+"), Qt::SkipEmptyParts);
  for (QString path : textPaths) {
    path = path.trimmed();
    if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
      path = path.mid(1, path.size() - 2);
    if (path.startsWith("file://", Qt::CaseInsensitive)) {
      const QUrl url(path);
      if (url.isLocalFile()) path = url.toLocalFile();
    }
    if (!path.isEmpty()) paths.append(path);
  }
  paths.removeDuplicates();
  if (paths.isEmpty()) {
    appendLog("剪贴板中没有可识别的文件或路径。");
    return;
  }
  if (!paths.isEmpty()) applyPaths(paths);
}

void FileWorkspace::importFiles() {
  if (busy_ || scanning_) return;
  const QStringList files = QFileDialog::getOpenFileNames(
      this, "导入文件", {}, "所有文件 (*.*)");
  if (!files.isEmpty()) applyPaths(files);
}

void FileWorkspace::setShortcuts(const QKeySequence& encrypt, const QKeySequence& decrypt,
                                 const QKeySequence& import, const QKeySequence& clear,
                                 const QKeySequence& toggleControls, const QKeySequence& pause,
                                 const QKeySequence& start) {
  encryptShortcut_->setKey(encrypt);
  decryptShortcut_->setKey(decrypt);
  importShortcut_->setKey(import);
  clearShortcut_->setKey(clear);
  toggleControlsShortcut_->setKey(toggleControls);
  pauseShortcut_->setKey(pause);
  startShortcut_->setKey(start);
}

void FileWorkspace::pauseTask() {
  if (busy_) cancel();
}

void FileWorkspace::startTask() {
  if (resumeAvailable_) runTask(lastEncrypt_, true, lastAllowEncrypted_);
  else startEncrypt();
}

void FileWorkspace::clearList() {
  if (busy_) return;
  paths_.clear();
  rowPaths_.clear();
  displayRows_.clear();
  table_->setRowCount(0);
  resumeAvailable_ = false;
  taskFiles_.clear();
  taskFileSizes_.clear();
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  encryptedFiles_.clear();
  decryptedFiles_.clear();
  updatedHeaderFiles_.clear();
  fileValidation_.clear();
  fileStates_.clear();
  fileActiveOutputs_.clear();
  showLoadedFileCounts_ = false;
  taskStateLabel_->hide();
  completionLabel_->hide();
  QFile::remove(AppPaths::taskProgressPath());
  updateFileCounts();
  fileCountLabel_->hide();
  cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
  cancelButton_->setToolTip("暂停");
  cancelButton_->setEnabled(false);
  cancelButton_->hide();
  progressPanel_->hide();
}

QString FileWorkspace::selectedPasswords(QList<QByteArray>& fingerprints, QStringList& names) const {
  if (selectedPasswordPaths_.isEmpty()) throw std::runtime_error("请选择密码文件。");
  struct Entry {
    QByteArray hash;
    QString password;
    QString name;
  };
  QList<Entry> entries;
  for (const QString& path : selectedPasswordPaths_) {
    const QByteArray hash = PasswordService::fingerprint(path);
    if (hash.isEmpty()) throw std::runtime_error("无法读取密码文件。");
    PasswordService::rememberPasswordFile(hash, QFileInfo(path).fileName());
    entries.append({hash, PasswordService::load(path), QFileInfo(path).fileName()});
  }
  std::sort(entries.begin(), entries.end(), [](const Entry& first, const Entry& second) {
    return first.hash < second.hash;
  });
  fingerprints.clear();
  names.clear();
  QStringList passwords;
  for (const auto& entry : entries) {
    fingerprints.append(entry.hash);
    names.append(entry.name);
    passwords.append(entry.password);
  }
  return PasswordService::combinePasswords(passwords);
}

void FileWorkspace::startEncrypt() { runTask(true); }
void FileWorkspace::startDecrypt() { runTask(false); }

void FileWorkspace::updateHeaderInfos() {
  if (busy_) return;
  const QStringList files = rowPaths_;
  if (files.isEmpty()) {
    appendLog("警告：请先粘贴路径和文件，或将文件拖入工作区。");
    return;
  }

  QHash<QByteArray, QString> passwordFilesByHash = passwordIndex_;
  for (const QString& path : selectedPasswordPaths_) {
    const QByteArray hash = PasswordService::fingerprint(path);
    if (!hash.isEmpty()) passwordFilesByHash.insert(hash, path);
  }
  if (passwordFilesByHash.isEmpty()) {
    appendLog("警告：请先导入或选择密码文件。");
    return;
  }
  taskKind_ = TaskKind::HeaderUpdate;
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  taskStateLabel_->setText("正在更新头信息");
  taskStateLabel_->show();
  totalProgress_->show();
  totalProgressLabel_->show();
  appendLog("开始更新加密文件头信息：仅处理密码文件匹配的旧版加密文件。");

  QThreadPool::globalInstance()->start([this, files, passwordFilesByHash] {
    int updated = 0;
    int skipped = 0;
    int failed = 0;
    QElapsedTimer timer;
    timer.start();
    for (int index = 0; index < files.size(); ++index) {
      if (cancelRequested_.load()) break;
      const QString& file = files.at(index);
      if (!EncryptTools::CryptoService::isWxEncryptedFile(file)) {
        ++skipped;
      } else if (!EncryptTools::CryptoService::needsHeaderUpdate(file)) {
        ++skipped;
      } else {
        QString error;
        emit fileStatusChanged(index, "正在更新");
        const bool updateSucceeded = EncryptTools::CryptoService::updateHeaderInfo(
            file, passwordFilesByHash, &error, [this, index](int percent) {
          emit fileProgressChanged(index, percent);
        });
        if (updateSucceeded) {
          ++updated;
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "已更新");
          emit logMessage(QString("已更新加密文件信息: %1").arg(file));
        } else {
          if (error.contains("不匹配") || error.contains("没有可匹配")) ++skipped;
          else ++failed;
          emit fileStatusChanged(index, error.contains("不匹配") || error.contains("没有可匹")
              ? "已跳过" : "更新失败");
          emit logMessage(QString("跳过: %1 (%2)").arg(file, error));
        }
      }
      emit overallProgressChanged(index + 1, files.size(), 0, 0, timer.elapsed(), -1);
    }
    emit logMessage(QString("头信息更新完成：更新 %1，跳过 %2，失败 %3。")
                        .arg(updated).arg(skipped).arg(failed));
    emit taskFinished();
  });
}

void FileWorkspace::cancel() {
  if (resumeAvailable_) {
    resumeAvailable_ = false;
    runTask(lastEncrypt_, true, lastAllowEncrypted_);
    if (!busy_) resumeAvailable_ = true;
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
  updateHeaderButton_->setEnabled(!busy);
  cancelButton_->setEnabled(busy);
  cancelButton_->setVisible(busy);
  cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
  cancelButton_->setToolTip("暂停");
  if (busy) {
    showLoadedFileCounts_ = false;
    loadedFileCountLabel_->hide();
    totalProgress_->setValue(0);
    totalProgressLabel_->clear();
    taskStateLabel_->setVisible(taskKind_ == TaskKind::FileCrypto);
    progressPanel_->show();
    totalProgress_->show();
    totalProgressLabel_->show();
  }
  optionsBox_->setEnabled(!busy);
}

void FileWorkspace::setControlsCollapsed(bool collapsed) {
  if (controlsCollapsed_ == collapsed) return;
  if (collapsed) {
    expandedSplitterSizes_ = workspaceSplitter_->sizes();
  }
  controlsCollapsed_ = collapsed;
  controlsPanel_->setVisible(!collapsed);
  collapseButton_->setIcon(collapseButtonIcon(!collapsed, false));
  if (!collapsed && !expandedSplitterSizes_.isEmpty()) {
    workspaceSplitter_->setSizes(expandedSplitterSizes_);
  }
  QTimer::singleShot(0, this, [this] {
    const QPoint contentPosition = contentSplitter_->mapTo(this, QPoint(0, 0));
    const int buttonY = controlsCollapsed_ ? contentPosition.y() + 2
                                           : contentPosition.y() - collapseButton_->height();
    collapseButton_->move(contentPosition.x() +
                          (contentSplitter_->width() - collapseButton_->width()) / 2,
                          buttonY);
    collapseButton_->raise();
  });
}

void FileWorkspace::appendLog(const QString& message) {
  Logger::write(message);
  Logger::writeInternal("[UI] " + message);
}

void FileWorkspace::postLog(const QString& message) {
  appendLog(message);
}

void FileWorkspace::runTask(bool encrypt, bool resume, bool allowEncrypted) {
  if (!resume && paths_.isEmpty()) {
    appendLog("警告：请先粘贴路径和文件，或将文件拖入工作区。");
    return;
  }

  QStringList files;
  int startIndex = 0;
  int completedBefore = 0;
  qint64 elapsedBefore = 0;
  if (resume) {
    if (taskFiles_.isEmpty()) return;
    files = taskFiles_;
    if (taskFileSizes_.size() != files.size()) {
      taskFileSizes_.resize(files.size());
      for (int index = 0; index < files.size(); ++index)
        taskFileSizes_[index] = QFileInfo(files.at(index)).size();
    }
    auto isTerminalStatus = [](const QString& status) {
      return status == "已完成" || status == "已加密-跳过" || status == "跳过" ||
          status == "临时文件-跳过" || status == "密码文件错误" ||
          status == "密码文件缺失" || status == "解密失败" || status == "失败";
    };
    startIndex = 0;
    if (!fileStates_.isEmpty()) {
      while (startIndex < files.size() &&
             isTerminalStatus(fileStates_.value(startIndex).second))
        ++startIndex;
    } else {
      startIndex = taskCompleted_;
    }
    startIndex = qBound(0, startIndex, files.size());
    completedBefore = startIndex;
    taskCompleted_ = startIndex;
    for (int index = startIndex; index < files.size(); ++index) {
      if (fileStates_.value(index).second == "已停止")
        fileStates_[index] = qMakePair(fileStates_.value(index).first, QString("待处理"));
    }
    rebuildTable();
    elapsedBefore = taskElapsedMs_;
  } else {
    files = rowPaths_;
    if (files.isEmpty()) {
      appendLog("警告：没有可处理的文件。");
      return;
    }
  }

  const QHash<QByteArray, QString> passwordFilesByHash = passwordIndex_;
  bool allowTemporary = false;
  if (encrypt) {
    int temporaryCount = 0;
    int encryptedCount = 0;
    int unencryptedCount = 0;
    for (int index = startIndex; index < files.size(); ++index) {
      if (isTemporaryEncryptionFile(files.at(index)))
        ++temporaryCount;
      if (EncryptTools::CryptoService::isWxEncryptedFile(files.at(index)))
        ++encryptedCount;
      else
        ++unencryptedCount;
    }
    if (temporaryCount > 0) {
      appendLog(QString("警告：检测到 %1 个临时残留文件，已自动跳过这些文件。").arg(temporaryCount));
    }
    if (!resume && encryptedCount > 0) {
      if (unencryptedCount > 0) {
        QDialog dialog(this);
        dialog.setWindowTitle("确认加密");
        dialog.setModal(true);
        auto* dialogLayout = new QVBoxLayout(&dialog);
        dialogLayout->setContentsMargins(20, 16, 20, 16);
        dialogLayout->setSpacing(14);
        auto* message = new QLabel(QString(
            "检测到 %1 个未加密文件。\n点击“确定”后仅加密未加密文件，已加密文件将自动跳过。")
            .arg(unencryptedCount), &dialog);
        message->setWordWrap(true);
        dialogLayout->addWidget(message);
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(8);
        auto* confirmButton = new QPushButton("确定", &dialog);
        auto* cancelButton = new QPushButton("取消", &dialog);
        buttons->addWidget(confirmButton);
        buttons->addWidget(cancelButton);
        dialogLayout->addLayout(buttons);
        connect(confirmButton, &QPushButton::clicked, &dialog, &QDialog::accept);
        connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        allowEncrypted = false;
      } else {
        appendLog(QString("检测到 %1 个已加密文件，已自动跳过。").arg(encryptedCount));
      }
    }
  }

  bool hasProcessableFile = false;
  bool needsPassword = encrypt;
  for (int index = startIndex; index < files.size(); ++index) {
    if (isTemporaryEncryptionFile(files.at(index)) && !allowTemporary) continue;
    const bool encrypted = EncryptTools::CryptoService::isWxEncryptedFile(files.at(index));
    if ((encrypt && (!encrypted || allowEncrypted)) || (!encrypt && encrypted)) {
      hasProcessableFile = true;
      if (encrypt) {
        needsPassword = true;
        break;
      }
      if (EncryptTools::CryptoService::passwordFileLayers(files.at(index)).value(0).isEmpty()) {
        needsPassword = true;
        break;
      }
    }
  }
  if (!hasProcessableFile) {
    appendLog(encrypt ? "警告：没有可加密的未加密文件。"
                      : "警告：没有可解密的已加密文件。");
    return;
  }

  QList<QByteArray> fingerprints;
  QStringList passwordNames;
  QString password;
  if (needsPassword) {
    try {
      password = selectedPasswords(fingerprints, passwordNames);
    } catch (const std::exception& error) {
      appendLog(QString("警告：%1").arg(error.what()));
      return;
    }
  }

  if (!resume) {
    updatedHeaderFiles_.clear();
    taskFiles_ = files;
    taskFileSizes_.resize(files.size());
    for (int index = 0; index < files.size(); ++index)
      taskFileSizes_[index] = QFileInfo(files.at(index)).size();
    fileStates_.clear();
    fileActiveOutputs_.clear();
    taskCompleted_ = 0;
    taskElapsedMs_ = 0;
    QFile::remove(AppPaths::taskProgressPath());
    rebuildTable();
  }

  const bool inPlace = overwriteCheck_->isChecked();
  const bool randomName = randomNameCheck_->isChecked();
  QString suffix = suffixCombo_->currentText().trimmed();
  if (suffix.isEmpty()) suffix = ".enc2";
  else if (!suffix.startsWith('.')) suffix.prepend('.');
  const auto algorithm = algorithmCombo_->currentIndex() == 0
                           ? EncryptTools::Algorithm::AesGcm : EncryptTools::Algorithm::AesCbc;
  saveSettings();
  Logger::writeInternal(QString("Task started: mode=%1 algorithm=%2 suffix=%3 overwrite=%4 recursive=%5 random=%6 pageSize=%7 password=%8 resume=%9 allowEncrypted=%10 allowTemporary=%11")
      .arg(encrypt ? "encrypt" : "decrypt").arg(algorithmCombo_->currentText()).arg(suffix)
      .arg(inPlace).arg(recursiveCheck_->isChecked()).arg(randomName).arg(pageSize_)
      .arg(selectedPasswordPaths_.join(";")).arg(resume).arg(allowEncrypted)
      .arg(allowTemporary));
  lastEncrypt_ = encrypt;
  lastAllowEncrypted_ = allowEncrypted;
  taskStateLabel_->setText(encrypt ? "加密中" : "解密中");
  taskStateLabel_->show();
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  appendLog(resume ? QString("继续任务：从第 %1/%2 个文件开始").arg(startIndex + 1).arg(files.size())
                   : encrypt ? "开始加密…" : "开始解密…");
  if (encrypt) {
    appendLog(allowEncrypted
        ? "已选择覆盖二次加密：未加密文件正常加密，已加密文件将再增加一层加密。"
        : "已选择跳过已加密文件，仅处理未加密文件。");
  }
  if (!resume && encrypt)
    appendLog(QString("加密参数: %1, 后缀: %2, 输出: %3")
        .arg(algorithmCombo_->currentText(), suffix,
             inPlace ? "覆盖源文件（原文件名加后缀）" : "新文件"));
  if (lastAllowEncrypted_)
    appendLog("已允许二次加密：后缀将叠加，解密需要执行两次。");
  if (allowTemporary)
    appendLog("已允许加密临时残留文件。");

  const QVector<qint64> fileSizes = taskFileSizes_;
  const QSet<QString> encryptedSnapshot = encryptedFiles_;
  const QHash<int, QPair<int, QString>> statesSnapshot = fileStates_;
  QHash<int, QString> activeOutputs = fileActiveOutputs_;
  QThreadPool::globalInstance()->start([this, encrypt, resume, files, fileSizes, startIndex, completedBefore,
                                        elapsedBefore, inPlace, randomName, suffix, algorithm,
                                        fingerprints, passwordNames, password, encryptedSnapshot, statesSnapshot, allowEncrypted,
                                        allowTemporary, passwordFilesByHash, activeOutputs]() mutable {
    try {
      EncryptTools::CryptoService crypto;
      QElapsedTimer elapsedTimer;
      elapsedTimer.start();
      QVector<bool> processable(files.size());
      int totalProcessableFiles = 0;
      for (int index = 0; index < files.size(); ++index) {
        const bool encrypted = encryptedSnapshot.contains(files.at(index));
        const QString status = statesSnapshot.value(index).second;
        const bool previouslyAttempted = status == "已完成" || status == "失败" ||
            status == "密码文件错误" || status == "解密失败";
        const bool previouslySkipped = status == "已加密-跳过" || status == "跳过" ||
            status == "临时文件-跳过" || status == "密码文件缺失";
        processable[index] = previouslyAttempted ||
            (!previouslySkipped &&
             (!isTemporaryEncryptionFile(files.at(index)) || allowTemporary) &&
             (encrypt ? (!encrypted || allowEncrypted) : encrypted));
        if (processable.at(index)) ++totalProcessableFiles;
      }
      qint64 totalBytes = 0;
      for (int index = 0; index < files.size(); ++index) {
        if (processable.at(index)) totalBytes += fileSizes.at(index);
      }
      QVector<qint64> suffixBytes(files.size() + 1, 0);
      for (int index = files.size() - 1; index >= 0; --index)
        suffixBytes[index] = suffixBytes[index + 1] +
            (processable.at(index) ? fileSizes.at(index) : 0);
      qint64 completedBytesBefore = 0;
      int completedProcessableBefore = 0;
      for (int index = 0; index < startIndex; ++index) {
        if (!processable.at(index)) continue;
        ++completedProcessableBefore;
        completedBytesBefore += fileSizes.at(index);
      }
      EncryptTools::TaskEtaEstimator etaEstimator;
      int remainingProcessableFiles = 0;
      for (int index = startIndex; index < files.size(); ++index) {
        if (isTemporaryEncryptionFile(files.at(index)) && !allowTemporary) continue;
        const bool encrypted = encryptedSnapshot.contains(files.at(index));
        if ((encrypt && (!encrypted || allowEncrypted)) || (!encrypt && encrypted))
          ++remainingProcessableFiles;
      }
      auto estimateRemaining = [&](int nextIndex, int remainingFiles,
                                   qint64 currentRemainingBytes,
                                   bool currentActive, qint64 currentProcessedBytes = 0,
                                   qint64 currentElapsedMs = 0) {
        const qint64 futureBytes = nextIndex < files.size()
            ? suffixBytes[nextIndex + 1]
            : 0;
        if (futureBytes <= 0 && remainingFiles <= 0 && !currentActive)
          return qint64{0};
        return etaEstimator.remainingMs(futureBytes, remainingFiles,
            currentRemainingBytes, currentActive, currentProcessedBytes,
            currentElapsedMs, systemCpuLoad());
      };
      auto reportOverall = [&](int done, qint64 doneBytes, qint64 remainingMs = -1) {
        emit overallProgressChanged(done, totalProcessableFiles, doneBytes, totalBytes,
            elapsedBefore + elapsedTimer.elapsed(), remainingMs);
      };
      qint64 initialCompletedBytes = completedBytesBefore;
      if (startIndex < files.size()) {
        const int savedProgress = qBound(0, statesSnapshot.value(startIndex).first, 100);
        initialCompletedBytes += fileSizes.at(startIndex) * savedProgress / 100;
      }
      reportOverall(completedProcessableBefore, initialCompletedBytes,
          estimateRemaining(startIndex, remainingProcessableFiles, 0, false));
      qint64 completedBytes = completedBytesBefore;
      qint64 lastOverallReportMs = 0;
      int completed = completedBefore;
      int completedProcessable = completedProcessableBefore;
      int skipped = 0;
      for (int index = startIndex; index < files.size(); ++index) {
        const QString& file = files.at(index);
        const qint64 fileSize = fileSizes.at(index);
        if (cancelRequested_.load()) {
          for (int remaining = index; remaining < files.size(); ++remaining)
            emit fileStatusChanged(remaining, "已停止");
          emit logMessage("任务已停止。");
          emit taskPositionChanged(index);
          reportOverall(completedProcessable, completedBytes,
              estimateRemaining(index, remainingProcessableFiles, 0, false));
          break;
        }

        const bool alreadyEncrypted = EncryptTools::CryptoService::isWxEncryptedFile(file);
        const bool temporaryFile = isTemporaryEncryptionFile(file);
        const bool expectedEncrypted = encryptedSnapshot.contains(file);
        const bool actualProcessable = (!temporaryFile || allowTemporary) &&
            (encrypt ? (!alreadyEncrypted || allowEncrypted) : alreadyEncrypted);
        const bool expectedProcessable = (!temporaryFile || allowTemporary) &&
            (encrypt ? (!expectedEncrypted || allowEncrypted) : expectedEncrypted);
        if (actualProcessable != expectedProcessable)
          remainingProcessableFiles += actualProcessable ? 1 : -1;
        remainingProcessableFiles = qMax(0, remainingProcessableFiles);
        if (temporaryFile && !allowTemporary) {
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "临时文件-跳过");
          emit logMessage(QString("临时残留文件跳过: %1").arg(file));
          ++completed;
          emit taskPositionChanged(completed);
          reportOverall(completedProcessable, completedBytes,
              estimateRemaining(index + 1, remainingProcessableFiles, 0, false));
          continue;
        }
        if (encrypt && alreadyEncrypted && !allowEncrypted) {
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "已加密-跳过");
          emit logMessage(QString("已加密文件跳过: %1").arg(file));
          ++completed;
          emit taskPositionChanged(completed);
          reportOverall(completedProcessable, completedBytes,
              estimateRemaining(index + 1, remainingProcessableFiles, 0, false));
          continue;
        }
        if (!encrypt && !alreadyEncrypted) {
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "跳过");
          ++skipped;
          ++completed;
          emit taskPositionChanged(completed);
          reportOverall(completedProcessable, completedBytes,
              estimateRemaining(index + 1, remainingProcessableFiles, 0, false));
          continue;
        }

        remainingProcessableFiles = qMax(0, remainingProcessableFiles - 1);
        QString resumeOutput = resume ? activeOutputs.value(index) : QString();
        EncryptTools::ResumeSnapshot resumeSnapshot;
        if (!resumeOutput.isEmpty() && QFileInfo::exists(resumeOutput))
          resumeSnapshot = EncryptTools::CryptoService::prepareResume(
              file, resumeOutput, encrypt);
        if (!resumeOutput.isEmpty() && !resumeSnapshot.valid) {
          QFile::remove(resumeOutput);
          resumeOutput.clear();
          activeOutputs.remove(index);
          emit fileActiveOutputChanged(index, QString());
        }
        qint64 fileProcessed = resumeSnapshot.valid ? resumeSnapshot.processedBytes : 0;
        const int initialProgress = fileSize > 0
            ? static_cast<int>(qMin<qint64>(100, fileProcessed * 100 / fileSize))
            : (resumeSnapshot.complete ? 100 : 0);
        emit fileStatusChanged(index, "处理中");
        emit fileProgressChanged(index, initialProgress);
        emit logMessage(QString("处理第 %1/%2 个文件: %3").arg(index + 1).arg(files.size()).arg(file));
        if (resumeSnapshot.valid)
          emit logMessage(QString("检测到有效断点，从 %1/%2 字节继续。")
                              .arg(fileProcessed).arg(fileSize));
        QElapsedTimer fileTimer;
        auto reportProgress = [&](qint64 bytes) {
          fileProcessed += bytes;
          const int value = fileSize > 0
                              ? static_cast<int>(qMin<qint64>(100, fileProcessed * 100 / fileSize))
                              : 0;
          emit fileProgressChanged(index, value);
          const qint64 elapsedMs = elapsedTimer.elapsed();
          if (elapsedMs - lastOverallReportMs >= 100) {
            reportOverall(completedProcessable, completedBytes + fileProcessed,
                estimateRemaining(index, remainingProcessableFiles,
                    qMax<qint64>(0, fileSize - fileProcessed), true,
                    fileProcessed, fileTimer.elapsed()));
            lastOverallReportMs = elapsedMs;
          }
        };

        fileTimer.start();
        bool cryptoCompleted = false;
        QString activeOutput;
        QString finalOutput = file;
        try {
          if (encrypt) {
            const bool secondaryEncrypt = alreadyEncrypted;
            const QString output = resumeSnapshot.valid
                ? resumeOutput
                : outputPath(file, true, inPlace, suffix, randomName, secondaryEncrypt);
            const bool encryptToSameName = output == file + ".encrypting.tmp";
            activeOutput = output;
            activeOutputs[index] = output;
            emit fileActiveOutputChanged(index, output);
            finalOutput = encryptToSameName ? file : output;
            emit logMessage(QString("%1: %2").arg(secondaryEncrypt ? "二次加密" : "加密", file));
            crypto.encryptFile(file, output, algorithm, password,
                               EncryptTools::CryptoService::DefaultIterations,
                               EncryptTools::CryptoService::DefaultKeySizeBits, fingerprints,
                               reportProgress, {}, [this] { return cancelRequested_.load(); },
                               passwordNames, resumeSnapshot.valid);
            cryptoCompleted = true;
            if (inPlace) {
              if (encryptToSameName) {
                if (!replaceFileAtomically(output, file))
                  throw std::runtime_error("替换原文件失败。");
              } else if (!removeFileAllowingReadOnly(file)) {
                throw std::runtime_error("加密文件已生成，但删除源文件失败。");
              }
            }
          } else {
            QString currentInput = file;
            int layer = 0;
            QString layerFailureStatus;
            while (EncryptTools::CryptoService::isWxEncryptedFile(currentInput)) {
              if (cancelRequested_.load())
                throw std::runtime_error("任务已取消。");
              ++layer;
              QString layerPassword = password;
              QList<QByteArray> layerFingerprints = fingerprints;
              const QList<QList<QByteArray>> headerLayers =
                  EncryptTools::CryptoService::passwordFileLayers(currentInput);
              if (!headerLayers.isEmpty() && !headerLayers.constFirst().isEmpty()) {
                layerFingerprints = headerLayers.constFirst();
                std::sort(layerFingerprints.begin(), layerFingerprints.end());
                QStringList layerPasswords;
                bool missing = false;
                try {
                  for (const QByteArray& hash : layerFingerprints) {
                    const auto matched = passwordFilesByHash.constFind(hash);
                    if (matched == passwordFilesByHash.cend()) {
                      missing = true;
                      break;
                    }
                    const QString matchedPassword = PasswordService::load(matched.value());
                    if (matchedPassword.isEmpty() ||
                        PasswordService::fingerprint(matched.value()) != hash)
                      throw std::runtime_error("密码文件校验失败。");
                    layerPasswords.append(matchedPassword);
                  }
                } catch (const std::exception& error) {
                  layerFailureStatus = "密码文件错误";
                  emit logMessage(QString("第 %1 层密码文件错误: %2 (%3)")
                                      .arg(layer).arg(currentInput,
                                          QString::fromUtf8(error.what())));
                  break;
                }
                if (missing) {
                  layerFailureStatus = "解密失败";
                  emit logMessage(QString("第 %1 层密码文件缺失: %2").arg(layer).arg(currentInput));
                  break;
                }
                layerPassword = PasswordService::combinePasswords(layerPasswords);
                emit logMessage(QString("第 %1 层自动匹配 %2 个密码文件")
                                    .arg(layer).arg(layerFingerprints.size()));
              }

              const bool resumeCurrentLayer = resumeSnapshot.valid && layer == 1;
              const QString output = resumeCurrentLayer
                  ? resumeOutput
                  : outputPath(currentInput, false, inPlace, suffix, false, false);
              QString layerFinalOutput = inPlace
                  ? decryptedDestinationPath(currentInput, suffix)
                  : output;
              activeOutput = output;
              activeOutputs[index] = output;
              emit fileActiveOutputChanged(index, output);
              cryptoCompleted = false;
              emit logMessage(QString("解密第 %1 层: %2").arg(layer).arg(currentInput));
              crypto.decryptFile(currentInput, output, layerPassword, layerFingerprints,
                                 reportProgress, {}, [this] { return cancelRequested_.load(); },
                                 resumeCurrentLayer);
              cryptoCompleted = true;
              if (!inPlace) {
                const QString originalPath = decryptedDestinationPath(currentInput, suffix);
                if (output.compare(originalPath, Qt::CaseInsensitive) != 0 &&
                    QFileInfo::exists(originalPath) && filesIdentical(output, originalPath)) {
                  layerFinalOutput = originalPath;
                  if (!QFile::remove(output))
                    throw std::runtime_error("清理临时解密文件失败。");
                  emit logMessage(QString("原文件已存在且内容一致，复用: %1").arg(originalPath));
                }
              } else {
                if (!replaceFileAtomically(output, layerFinalOutput))
                  throw std::runtime_error("替换原文件失败。");
                if (layerFinalOutput.compare(currentInput, Qt::CaseInsensitive) != 0 &&
                    !removeFileAllowingReadOnly(currentInput))
                  throw std::runtime_error("解密文件已生成，但删除原加密文件失败。");
              }
              finalOutput = layerFinalOutput;
              currentInput = layerFinalOutput;
              emit logMessage(QString("第 %1 层解密完成: %2").arg(layer).arg(currentInput));
            }
            if (!layerFailureStatus.isEmpty()) {
              activeOutputs.remove(index);
              emit fileActiveOutputChanged(index, QString());
              if (currentInput.compare(file, Qt::CaseInsensitive) != 0)
                emit filePathChanged(index, file, currentInput);
              emit fileProgressChanged(index, 100);
              emit fileStatusChanged(index, layerFailureStatus);
              ++skipped;
              ++completed;
              emit taskPositionChanged(completed);
              ++completedProcessable;
              completedBytes += fileSize;
              reportOverall(completedProcessable, completedBytes,
                  estimateRemaining(index + 1, remainingProcessableFiles, 0, false));
              continue;
            }
          }
          etaEstimator.addSample(fileSize, fileTimer.elapsed(), systemCpuLoad());
          emit logMessage(QString("输出: %1").arg(finalOutput));
          emit filePathChanged(index, file, finalOutput);
          activeOutputs.remove(index);
          emit fileActiveOutputChanged(index, QString());
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "已完成");
          ++completed;
          emit taskPositionChanged(completed);
          ++completedProcessable;
          completedBytes += fileSize;
          reportOverall(completedProcessable, completedBytes,
              estimateRemaining(index + 1, remainingProcessableFiles, 0, false));
        } catch (const std::exception& error) {
          const QString errorText = QString::fromUtf8(error.what());
          if (!encrypt && finalOutput.compare(file, Qt::CaseInsensitive) != 0 &&
              QFileInfo::exists(finalOutput))
            emit filePathChanged(index, file, finalOutput);
          if (cancelRequested_.load()) {
            emit fileStatusChanged(index, "已停止");
            emit logMessage(QString("已停止: %1").arg(file));
            reportOverall(completedProcessable, completedBytes + fileProcessed,
                estimateRemaining(index, remainingProcessableFiles,
                    qMax<qint64>(0, fileSize - fileProcessed), true,
                    fileProcessed, fileTimer.elapsed()));
            break;
          }
          if (!cryptoCompleted && !activeOutput.isEmpty()) QFile::remove(activeOutput);
          activeOutputs.remove(index);
          emit fileActiveOutputChanged(index, QString());
          if (!encrypt && (errorText.contains("密码") || errorText.contains("认证") ||
                           errorText.contains("完整性校验") ||
                           errorText.contains("解密失败"))) {
            emit fileStatusChanged(index, "密码文件错误");
            emit logMessage(QString("密码文件错误，已跳过: %1 (%2)").arg(file, errorText));
            ++skipped;
            ++completed;
            emit taskPositionChanged(completed);
            ++completedProcessable;
            completedBytes += fileSize;
            reportOverall(completedProcessable, completedBytes,
                estimateRemaining(index + 1, remainingProcessableFiles, 0, false));
            continue;
          }
          emit fileStatusChanged(index, "失败");
          emit logMessage(QString("失败: %1 (%2)").arg(file, errorText));
          ++completed;
          emit taskPositionChanged(completed);
          ++completedProcessable;
          completedBytes += fileSize;
          reportOverall(completedProcessable, completedBytes,
              estimateRemaining(index + 1, remainingProcessableFiles, 0, false));
        }
      }
      if (!cancelRequested_.load()) {
        emit logMessage(QString("处理完成：%1，跳过：%2，总计：%3")
                          .arg(completed).arg(skipped).arg(files.size()));
        reportOverall(completedProcessable, completedBytes, 0);
      }
    } catch (const std::exception& error) {
      emit logMessage(QString("任务失败: %1").arg(error.what()));
    }
    emit taskFinished();
  });
}
