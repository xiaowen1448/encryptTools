#include "FileWorkspaceCommon.h"
#include <QScreen>
#include <QScrollArea>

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
    auto* scrollArea = new QScrollArea(dialog);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    auto* label = new QLabel(lines.join("\n\n"), dialog);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setMinimumWidth(420);
    label->setStyleSheet(
        "background:#ffffff;color:#0f172a;border:1px solid #cbd5e1;"
        "border-radius:4px;padding:6px 8px;");
    scrollArea->setWidget(label);
    layout->addWidget(scrollArea);
    dialog->installEventFilter(this);
    dialog->adjustSize();
    passwordDetailsPopupPosition_ = QCursor::pos() + QPoint(12, 12);
    updatePasswordDetailsPopupPosition();
    dialog->show();
    return label;
  };

  auto updatePopup = [this] {
    if (!passwordDetailsPopup_) return;
    passwordDetailsPopup_->adjustSize();
    updatePasswordDetailsPopupPosition();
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
        [this, encryptedPaths, folderName, passwordIndex, loadingLabel, updatePopup] {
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
    QMetaObject::invokeMethod(this, [this, lines, loadingLabel, updatePopup] {
      if (!loadingLabel) return;
      loadingLabel->setText(lines.join("\n\n"));
      updatePopup();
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

void FileWorkspace::updatePasswordDetailsPopupPosition() {
  if (!passwordDetailsPopup_ || !window()) return;
  QDialog* dialog = passwordDetailsPopup_.data();
  const QRect bounds(window()->mapToGlobal(QPoint(0, 0)), window()->size());
  const QSize maximumSize(qMax(0, bounds.width() - 16),
                          qMax(0, bounds.height() - 16));
  dialog->resize(qMin(dialog->width(), maximumSize.width()),
                 qMin(dialog->height(), maximumSize.height()));
  const int maxX = qMax(bounds.left() + 8,
      bounds.right() - 8 - dialog->width());
  const int maxY = qMax(bounds.top() + 8,
      bounds.bottom() - 8 - dialog->height());
  dialog->move(qBound(bounds.left() + 8, passwordDetailsPopupPosition_.x(), maxX),
               qBound(bounds.top() + 8, passwordDetailsPopupPosition_.y(), maxY));
}

void FileWorkspace::showFolderProgress(int row) {
  const int displayIndex = currentPage_ * pageSize_ + row;
  if (displayIndex < 0 || displayIndex >= displayRows_.size() ||
      !displayRows_.at(displayIndex).isDirectory)
    return;
  if (folderProgressPopup_) folderProgressPopup_->deleteLater();
  folderProgressRows_.clear();
  folderProgressFileIndices_.clear();
  folderProgressLoadIndices_.clear();
  folderProgressLoadOffset_ = 0;
  folderProgressLoading_ = false;
  folderProgressFileIndices_.append(-1);
  folderProgressDisplayIndex_ = displayIndex;

  auto* dialog = new QDialog(this);
  folderProgressPopup_ = dialog;
  dialog->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
  dialog->setAttribute(Qt::WA_ShowWithoutActivating);
  dialog->resize(340, qMax(320, table_->viewport()->height()));
  auto* layout = new QVBoxLayout(dialog);
  layout->setContentsMargins(0, 0, 0, 0);
  auto* progressTable = new QTableWidget(dialog);
  folderProgressTable_ = progressTable;
  progressTable->setObjectName("folderProgressTable");
  progressTable->setColumnCount(3);
  progressTable->setHorizontalHeaderLabels({"名称", "大小", "进度"});
  progressTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  progressTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  progressTable->setAlternatingRowColors(true);
  progressTable->verticalHeader()->setVisible(false);
  progressTable->horizontalHeader()->setStretchLastSection(true);
  progressTable->setColumnWidth(0, 190);
  progressTable->setColumnWidth(1, 70);
  progressTable->setStyleSheet(
      "QTableWidget { background:#ffffff; color:#1e293b; border:1px solid #e2e8f0; "
      "alternate-background-color:#fafafa; gridline-color:#e2e8f0; outline:0; }"
      "QTableWidget::item { padding:4px 6px; }"
      "QTableWidget::item:selected { background:#e5e5e5; color:#111827; }"
      "QHeaderView::section { background:#f8fafc; color:#334155; border:0; "
      "border-right:1px solid #cbd5e1; border-bottom:1px solid #e2e8f0; "
      "padding:8px; font-weight:600; }"
      "QHeaderView::section:last { border-right:0; }"
      "QProgressBar { border:none; background:#e2e8f0; border-radius:4px; "
      "color:#334155; text-align:center; }"
      "QProgressBar::chunk { background:#059669; border-radius:4px; }");
  layout->addWidget(progressTable);
  progressTable->setRowCount(1);
  progressTable->setItem(0, 0, new QTableWidgetItem("正在加载文件进度…"));
  progressTable->setSpan(0, 0, 1, 3);

  QPointer<QDialog> guard = dialog;
  connect(dialog, &QDialog::destroyed, this, [this] {
    if (folderProgressPopup_) return;
    folderProgressTable_.clear();
    folderProgressRows_.clear();
    folderProgressFileIndices_.clear();
    folderProgressDisplayIndex_ = -1;
    folderProgressLoadIndices_.clear();
    folderProgressLoadOffset_ = 0;
    folderProgressLoading_ = false;
  });
  dialog->installEventFilter(this);
  auto* hideTimer = new QTimer(dialog);
  hideTimer->setInterval(250);
  connect(hideTimer, &QTimer::timeout, dialog, [dialog] {
    if (!dialog->rect().contains(dialog->mapFromGlobal(QCursor::pos()))) dialog->deleteLater();
  });
  QTimer::singleShot(800, dialog, [hideTimer] { hideTimer->start(); });
  connect(table_->verticalScrollBar(), &QScrollBar::valueChanged, dialog,
          [this, guard] {
    if (guard && folderProgressPopup_ == guard) updateFolderProgressPopupPosition();
  });
  updateFolderProgressPopupPosition();
  dialog->show();
  auto* loadTimer = new QTimer(dialog);
  loadTimer->setInterval(5);
  connect(loadTimer, &QTimer::timeout, dialog, [this, guard, loadTimer] {
    if (!guard || folderProgressPopup_ != guard) {
      loadTimer->stop();
      return;
    }
    if (!loadNextFolderProgressRows()) loadTimer->stop();
  });
  QTimer::singleShot(50, dialog, [this, guard, loadTimer] {
    if (guard && folderProgressPopup_ == guard) loadTimer->start();
  });
}

void FileWorkspace::updateFolderProgressPopupPosition() {
  if (!folderProgressPopup_ || folderProgressDisplayIndex_ < 0 ||
      folderProgressDisplayIndex_ >= displayRows_.size() || !window())
    return;
  QDialog* dialog = folderProgressPopup_.data();
  const QRect windowBounds(window()->mapToGlobal(QPoint(0, 0)), window()->size());
  dialog->resize(qMax(0, qMin(340, windowBounds.width() - 16)),
                 qMax(0, qMin(dialog->height(), windowBounds.height() - 16)));

  const QRect viewportBounds(table_->viewport()->mapToGlobal(QPoint(0, 0)),
                             table_->viewport()->size());
  const int row = folderProgressDisplayIndex_ - currentPage_ * pageSize_;
  QRect anchor = table_->visualRect(table_->model()->index(row, 5));
  if (anchor.isEmpty()) anchor = viewportBounds;
  else anchor.translate(viewportBounds.topLeft());

  const int margin = 8;
  const int columnLeft = viewportBounds.left() +
      table_->horizontalHeader()->sectionViewportPosition(5);
  const int availableWidth = windowBounds.right() - margin - columnLeft;
  if (availableWidth > 0)
    dialog->resize(qMin(dialog->width(), availableWidth), dialog->height());
  const int x = qBound(windowBounds.left() + margin, columnLeft,
      windowBounds.right() - margin - dialog->width());

  int y = anchor.center().y() - dialog->height() / 2;
  y = qBound(viewportBounds.top() + 4, y,
             qMax(viewportBounds.top() + 4,
                  viewportBounds.bottom() - 4 - dialog->height()));
  y = qBound(windowBounds.top() + margin, y,
             windowBounds.bottom() - margin - dialog->height());
  dialog->move(x, y);
}

void FileWorkspace::updateFolderProgressRow(int fileIndex, bool updateMetadata) {
  if (!folderProgressTable_ || fileIndex < 0 || fileIndex >= rowPaths_.size()) return;
  const auto rowIt = folderProgressRows_.constFind(fileIndex);
  if (rowIt == folderProgressRows_.cend()) return;
  const int row = rowIt.value();
  if (updateMetadata) {
    const QFileInfo info(rowPaths_.at(fileIndex));
    if (QTableWidgetItem* item = folderProgressTable_->item(row, 0)) {
      item->setText(info.fileName());
      item->setToolTip(info.absoluteFilePath());
    }
    if (QTableWidgetItem* item = folderProgressTable_->item(row, 1))
      item->setText(sizeText(info.size()));
  }
  if (auto* progressBar = qobject_cast<QProgressBar*>(folderProgressTable_->cellWidget(row, 2))) {
    const int progress = fileStates_.value(fileIndex, qMakePair(0, QString())).first;
    progressBar->setValue(progress);
  }
}

bool FileWorkspace::loadNextFolderProgressRows() {
  if (!folderProgressTable_ || folderProgressDisplayIndex_ < 0 ||
      folderProgressDisplayIndex_ >= displayRows_.size())
    return false;
  if (!folderProgressLoading_) {
    folderProgressLoadIndices_ = displayRows_.at(folderProgressDisplayIndex_).fileIndices;
    auto progressRank = [this](int fileIndex) {
      const auto state = fileStates_.value(fileIndex, qMakePair(0, QString()));
      if (state.second == "处理中" || (state.first > 0 && state.first < 100)) return 0;
      if (state.second.isEmpty() || state.second == "待处理" || state.second == "已停止") return 1;
      return 2;
    };
    std::stable_sort(folderProgressLoadIndices_.begin(), folderProgressLoadIndices_.end(),
        [&progressRank](int left, int right) {
      return progressRank(left) < progressRank(right);
    });
    folderProgressLoadOffset_ = 0;
    folderProgressLoading_ = true;
    folderProgressRows_.clear();
    folderProgressFileIndices_.clear();
    folderProgressTable_->clearSpans();
    folderProgressTable_->setRowCount(0);
    folderProgressTable_->verticalScrollBar()->setValue(0);
  }

  const int end = qMin(folderProgressLoadOffset_ + 40,
      folderProgressLoadIndices_.size());
  if (end <= folderProgressLoadOffset_) {
    if (folderProgressLoadIndices_.isEmpty()) {
      folderProgressTable_->setRowCount(1);
      folderProgressTable_->setItem(0, 0, new QTableWidgetItem("暂无待处理文件"));
      folderProgressTable_->setSpan(0, 0, 1, 3);
    }
    folderProgressLoading_ = false;
    folderProgressLoadIndices_.clear();
    folderProgressLoadOffset_ = 0;
    return false;
  }
  folderProgressTable_->setRowCount(end);
  for (int row = folderProgressLoadOffset_; row < end; ++row) {
    const int fileIndex = folderProgressLoadIndices_.at(row);
    folderProgressRows_.insert(fileIndex, row);
    folderProgressFileIndices_.append(fileIndex);
    folderProgressTable_->setItem(row, 0, new QTableWidgetItem());
    folderProgressTable_->setItem(row, 1, new QTableWidgetItem());
    folderProgressTable_->setItem(row, 2, new QTableWidgetItem());
    auto* progressBar = new QProgressBar(folderProgressTable_);
    progressBar->setRange(0, 100);
    progressBar->setTextVisible(true);
    progressBar->setFixedHeight(qMax(8, table_->fontMetrics().height() * 2 / 3));
    folderProgressTable_->setCellWidget(row, 2, progressBar);
    updateFolderProgressRow(fileIndex, true);
  }
  folderProgressLoadOffset_ = end;
  if (end < folderProgressLoadIndices_.size()) return true;

  folderProgressLoading_ = false;
  folderProgressLoadIndices_.clear();
  folderProgressLoadOffset_ = 0;
  if (folderProgressFileIndices_.isEmpty()) {
    folderProgressTable_->setRowCount(1);
    folderProgressTable_->setItem(0, 0, new QTableWidgetItem("暂无待处理文件"));
    folderProgressTable_->setSpan(0, 0, 1, 3);
  }
  return false;
}

void FileWorkspace::refreshFolderProgressPopup() {
  if (folderProgressLoading_ || !folderProgressTable_ ||
      folderProgressDisplayIndex_ < 0 || folderProgressDisplayIndex_ >= displayRows_.size())
    return;
  const QList<int> expected = displayRows_.at(folderProgressDisplayIndex_).fileIndices;
  QSet<int> expectedSet(expected.begin(), expected.end());
  bool matches = folderProgressFileIndices_.size() == expected.size();
  for (int fileIndex : folderProgressFileIndices_) {
    if (!expectedSet.contains(fileIndex)) {
      matches = false;
      break;
    }
  }
  if (!matches) loadNextFolderProgressRows();
}

void FileWorkspace::onFileDoubleClicked(const QModelIndex& index) {
  if (!index.isValid()) return;
  if (index.column() == 0) {
    showFileDetails(index.row());
    return;
  }
  if (index.column() == 6)
    showPasswordFileDetails(index.row());
  else if (index.column() == 5)
    showFolderProgress(index.row());
  else
    copyCellText(index.row(), index.column());
}
