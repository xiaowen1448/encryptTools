#include "FileWorkspaceCommon.h"
#include <QProgressDialog>
#include <QEventLoop>

void FileWorkspace::rebuildDisplayRows() {
  displayRows_.clear();
  QStringList normalizedFiles;
  normalizedFiles.reserve(rowPaths_.size());
  for (const QString& path : rowPaths_)
    normalizedFiles.append(QDir::cleanPath(path));
  QSet<int> assignedFiles;
  auto appendFileRow = [this, &assignedFiles](int fileIndex) {
    if (fileIndex < 0 || fileIndex >= rowPaths_.size() || assignedFiles.contains(fileIndex)) return;
    if (isTemporaryEncryptionFile(rowPaths_.at(fileIndex))) return;
    assignedFiles.insert(fileIndex);
    displayRows_.append({rowPaths_.at(fileIndex), false, {fileIndex}});
  };
  if (paths_.isEmpty()) {
    for (int index = 0; index < rowPaths_.size(); ++index) appendFileRow(index);
    return;
  }
  for (int rootIndex = 0; rootIndex < paths_.size(); ++rootIndex) {
    const QString& root = paths_.at(rootIndex);
    const QFileInfo info(root);
    if (!info.exists()) continue;
    if (info.isFile()) {
      for (int index = 0; index < rowPaths_.size(); ++index) {
        updateLoadProgress(60 + static_cast<int>(index * 15 / rowPaths_.size()),
            index + 1, rowPaths_.size(), "正在恢复文件列表");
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
      if (isTemporaryEncryptionFile(rowPaths_.at(index))) continue;
      const QString& filePath = normalizedFiles.at(index);
      if (filePath.startsWith(rootPath + "/", Qt::CaseInsensitive))
        folderRow.fileIndices.append(index);
      updateLoadProgress(60 + static_cast<int>(index * 15 / rowPaths_.size()),
          index + 1, rowPaths_.size(), "正在恢复文件夹结构");
    }
    for (int fileIndex : folderRow.fileIndices) assignedFiles.insert(fileIndex);
    displayRows_.append(folderRow);
    updateLoadProgress(60 + static_cast<int>(rootIndex * 15 / qMax(1, paths_.size())),
        rootIndex + 1, paths_.size(), "正在恢复文件夹结构");
  }
  for (int index = 0; index < rowPaths_.size(); ++index) {
    appendFileRow(index);
    updateLoadProgress(60 + static_cast<int>(index * 15 / rowPaths_.size()),
        index + 1, rowPaths_.size(), "正在补齐文件列表");
  }
  updateLoadProgress(75, rowPaths_.size(), rowPaths_.size(), "正在恢复文件夹结构");
}

int FileWorkspace::displayRowForFile(int fileIndex) const {
  for (int index = 0; index < displayRows_.size(); ++index) {
    if (displayRows_.at(index).fileIndices.contains(fileIndex)) return index;
  }
  return -1;
}

void FileWorkspace::updateLoadProgress(int value, int processed, int total,
                                       const QString& text) {
  if (!loadProgressDialog_) return;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (processed < total && processed % 256 != 0 &&
      lastLoadProgressUpdateMs_ >= 0 && now - lastLoadProgressUpdateMs_ < 50)
    return;
  lastLoadProgressUpdateMs_ = now;
  loadProgressDialog_->setValue(value);
  loadProgressDialog_->setLabelText(QString("%1（%2/%3）")
      .arg(text).arg(processed).arg(total));
  QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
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
    total += fileIndex < taskFiles_.size() &&
            fileIndex < taskFileSizes_.size() &&
            rowPaths_.at(fileIndex) == taskFiles_.at(fileIndex)
        ? taskFileSizes_.at(fileIndex)
        : QFileInfo(rowPaths_.at(fileIndex)).size();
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
    else if (legacyHeaderFiles_.contains(path)) hasLegacy = true;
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
    updateLoadProgress(80 + static_cast<int>(row * 15 / qMax(1, count)),
        row + 1, count, "正在刷新文件表格");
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
  updateLoadProgress(95, count, count, "正在刷新文件表格");
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
}

void FileWorkspace::refreshPasswordFileValidation() {
  fileValidation_.clear();
  const QHash<QByteArray, QString> passwordIndex = passwordIndex_;
  int matchedPasswordFiles = 0;
  int missingPasswordFiles = 0;
  for (int index = 0; index < rowPaths_.size(); ++index) {
    const QString& path = rowPaths_.at(index);
    if (!encryptedFiles_.contains(path)) continue;
    if (EncryptTools::CryptoService::headerVersion(path) < 10)
      legacyHeaderFiles_.insert(path);
    else
      legacyHeaderFiles_.remove(path);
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

void FileWorkspace::autoSelectMatchedPasswords() {
  if (encryptedFiles_.isEmpty()) return;

  QSet<QString> matchedPaths;
  for (const QString& path : encryptedFiles_) {
    const QList<QByteArray> hashes = EncryptTools::CryptoService::passwordFileHashes(path);
    if (hashes.isEmpty()) {
      appendLog("检测到旧版或无密码指纹的加密文件，请手动选择密码文件。");
      return;
    }
    for (const QByteArray& hash : hashes) {
      const auto matched = passwordIndex_.constFind(hash);
      if (matched != passwordIndex_.cend()) matchedPaths.insert(matched.value());
    }
  }
  if (matchedPaths.isEmpty()) return;

  QStringList addedPaths;
  for (const QString& path : matchedPaths) {
    if (!selectedPasswordPaths_.contains(path, Qt::CaseInsensitive)) {
      selectedPasswordPaths_.append(path);
      addedPaths.append(path);
    }
  }
  if (addedPaths.isEmpty()) return;

  std::sort(selectedPasswordPaths_.begin(), selectedPasswordPaths_.end(),
      [](const QString& first, const QString& second) {
    return first.compare(second, Qt::CaseInsensitive) < 0;
  });
  updatePasswordSelectionText();
  saveSettings();

  QStringList names;
  for (const QString& path : addedPaths) names.append(QFileInfo(path).fileName());
  appendLog(QString("已自动选择匹配的密码文件：%1").arg(names.join("、")));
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

bool FileWorkspace::eventFilter(QObject* watched, QEvent* event) {
  if (folderProgressPopup_ && watched == folderProgressPopup_.data() &&
      event->type() == QEvent::Leave) {
    folderProgressPopup_->deleteLater();
    folderProgressPopup_.clear();
    folderProgressTable_.clear();
    folderProgressRows_.clear();
    folderProgressFileIndices_.clear();
    folderProgressDisplayIndex_ = -1;
    folderProgressLoadIndices_.clear();
    folderProgressLoadOffset_ = 0;
    folderProgressLoading_ = false;
    return true;
  }
  if ((watched == workspaceSplitter_ || watched == contentSplitter_) &&
      (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
    const QPoint contentPosition = contentSplitter_->mapTo(this, QPoint(0, 0));
    const int buttonY = controlsCollapsed_ ? contentPosition.y() + 2
                                           : contentPosition.y() - collapseButton_->height();
    collapseButton_->move(contentPosition.x() +
                          (contentSplitter_->width() - collapseButton_->width()) / 2,
                          buttonY);
    collapseButton_->raise();
    updateFolderProgressPopupPosition();
  }
  if (watched == window() &&
      (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
    updatePasswordDetailsPopupPosition();
    updateFolderProgressPopupPosition();
  }
  if ((watched == table_ || watched == table_->viewport()) &&
      (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
    QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
    updateFolderProgressPopupPosition();
  }
  if (watched == table_->horizontalHeader()->viewport() &&
      event->type() == QEvent::MouseButtonRelease) {
    const auto* mouseEvent = static_cast<QMouseEvent*>(event);
    if (mouseEvent->button() == Qt::LeftButton)
      QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  }
  return QWidget::eventFilter(watched, event);
}

void FileWorkspace::updateFileProgress(int index, int value) {
  taskDirty_ = true;
  value = qBound(0, value, 100);
  fileStates_[index] = qMakePair(value, fileStates_.value(index, qMakePair(0, QString())).second);
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (now - lastFolderProgressUpdateMs_ < 150) return;
  lastFolderProgressUpdateMs_ = now;
  updateFolderProgressRow(index);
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
  taskDirty_ = true;
  if (index < 0 || index >= rowPaths_.size()) return;
  rowPaths_[index] = outputPath;
  if (index < taskFiles_.size()) taskFiles_[index] = outputPath;
  for (QString& root : paths_) {
    if (root.compare(sourcePath, Qt::CaseInsensitive) == 0) root = outputPath;
  }

  encryptedFiles_.remove(sourcePath);
  decryptedFiles_.remove(sourcePath);
  legacyHeaderFiles_.remove(sourcePath);
  updatedHeaderFiles_.remove(sourcePath);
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
  updateFolderProgressRow(index, true);
  refreshFolderProgressPopup();
}

void FileWorkspace::updateFileActiveOutput(int index, const QString& outputPath) {
  if (index < 0 || index >= taskFiles_.size()) return;
  if (outputPath.isEmpty())
    fileActiveOutputs_.remove(index);
  else
    fileActiveOutputs_.insert(index, outputPath);
}

void FileWorkspace::updateFileStatus(int index, const QString& status) {
  taskDirty_ = true;
  if (status == "已更新" && index >= 0 && index < rowPaths_.size())
    updatedHeaderFiles_.insert(rowPaths_.at(index));
  if (status == "已更新" && index >= 0 && index < rowPaths_.size())
    legacyHeaderFiles_.remove(rowPaths_.at(index));
  fileStates_[index] = qMakePair(fileStates_.value(index, qMakePair(0, QString())).first, status);
  updateFolderProgressRow(index, true);
  refreshFolderProgressPopup();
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

void FileWorkspace::updateOverallProgress(int completed, int total, int completedDataFiles,
                                          qint64 completedBytes,
                                          qint64 totalBytes, qint64 elapsedMilliseconds,
                                          qint64 remainingMilliseconds) {
  Q_UNUSED(completedDataFiles);
  taskElapsedMs_ = elapsedMilliseconds;
  const bool useBytes = totalBytes > 0;
  const int filePermille = total > 0 ? qBound(0, completed * 1000 / total, 1000) : 0;
  const int combinedPermille = useBytes
      ? (totalBytes > 0 ? qBound(0, static_cast<int>(completedBytes * 1000 / totalBytes), 1000)
                        : filePermille)
      : filePermille;
  totalProgress_->setRange(0, 1000);
  totalProgress_->setValue(taskKind_ == TaskKind::HeaderUpdate
      ? filePermille : combinedPermille);
  totalProgress_->setTextVisible(false);
  QString estimate = "--:--";
  const bool allFilesCompleted = total > 0 && completed >= total;
  const bool allBytesCompleted = !useBytes || completedBytes >= totalBytes;
  if (allFilesCompleted && allBytesCompleted) {
    estimate = "已完成";
  } else if (remainingMilliseconds >= 0) {
    const int safeMilliseconds = static_cast<int>(qMin<qint64>(
        remainingMilliseconds, std::numeric_limits<int>::max()));
    estimate = QTime(0, 0).addMSecs(qMax(1000, safeMilliseconds)).toString("HH:mm:ss");
  }
  const int displayCompleted = qBound(0, completed, total);
  if (taskKind_ == TaskKind::FileCrypto) {
    const QString filePercentText = total > 0
        ? QString::number(100.0 * displayCompleted / total, 'f', 1)
        : QString("0.0");
    const QString totalPercentText = QString::number(combinedPermille / 10.0, 'f', 1);
    totalProgressLabel_->setText(QString("文件 %1/%2（%3%）· 总进度 %4% · 预计剩余 %5")
        .arg(displayCompleted).arg(total).arg(filePercentText)
        .arg(totalPercentText).arg(estimate));
  } else {
    const QString filePercentText = QString::number(filePermille / 10.0, 'f', 1);
    totalProgressLabel_->setText(QString("文件 %1/%2（%3%）· 剩余 %4")
        .arg(displayCompleted).arg(total).arg(filePercentText).arg(estimate));
  }
}
