#include "FileWorkspaceCommon.h"


void FileWorkspace::pauseTask() {
  if (busy_) cancel();
}

void FileWorkspace::startTask() {
  if (resumeAvailable_ && taskKind_ == TaskKind::HeaderUpdate)
    runHeaderUpdateTask(true);
  else if (resumeAvailable_)
    runTask(lastEncrypt_, true, lastAllowEncrypted_);
  else startEncrypt();
}

void FileWorkspace::clearList() {
  if (busy_) return;
  paths_.clear();
  rowPaths_.clear();
  displayRows_.clear();
  table_->setRowCount(0);
  resumeAvailable_ = false;
  taskKind_ = TaskKind::FileCrypto;
  taskFiles_.clear();
  taskFileSizes_.clear();
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  encryptedFiles_.clear();
  decryptedFiles_.clear();
  updatedHeaderFiles_.clear();
  legacyHeaderFiles_.clear();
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
  if (resumeAvailable_ || !taskFiles_.isEmpty()) {
    appendLog("警告：请先完成或清空当前文件任务，再更新头信息。");
    return;
  }
  runHeaderUpdateTask(false);
}

void FileWorkspace::runHeaderUpdateTask(bool resume) {
  const QStringList files = rowPaths_;
  if (files.isEmpty()) {
    appendLog("警告：请先粘贴路径和文件，或将文件拖入工作区。");
    return;
  }

  int startIndex = 0;
  int completedBefore = 0;
  qint64 elapsedBefore = 0;
  if (resume) {
    if (taskFiles_.isEmpty()) return;
    auto isTerminalStatus = [](const QString& status) {
      return status == "已更新" || status == "已跳过" || status == "更新失败";
    };
    while (startIndex < taskFiles_.size() &&
           isTerminalStatus(fileStates_.value(startIndex).second))
      ++startIndex;
    startIndex = qBound(0, startIndex, taskFiles_.size());
    completedBefore = startIndex;
    taskCompleted_ = startIndex;
    elapsedBefore = taskElapsedMs_;
    for (int index = startIndex; index < taskFiles_.size(); ++index) {
      if (fileStates_.value(index).second == "已停止")
        fileStates_[index] = qMakePair(fileStates_.value(index).first, QString("待处理"));
    }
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
  if (!resume) {
    taskFiles_ = files;
    taskFileSizes_.resize(files.size());
    fileStates_.clear();
    fileActiveOutputs_.clear();
    for (int index = 0; index < files.size(); ++index) {
      taskFileSizes_[index] = QFileInfo(files.at(index)).size();
      fileStates_.insert(index, qMakePair(0, QString("待处理")));
    }
    taskCompleted_ = 0;
    taskElapsedMs_ = 0;
    rebuildTable();
  }
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  taskStateLabel_->setText("正在更新头信息");
  taskStateLabel_->show();
  totalProgress_->show();
  totalProgressLabel_->show();
  emit overallProgressChanged(completedBefore, taskFiles_.size(), completedBefore,
      0, 0, elapsedBefore, -1);
  saveTaskProgress(AppPaths::taskProgressPath());
  appendLog("开始更新加密文件头信息：仅处理密码文件匹配的旧版加密文件。");

  const QStringList taskFiles = taskFiles_;
  const auto statesSnapshot = fileStates_;
  QThreadPool::globalInstance()->start([this, taskFiles, startIndex, completedBefore,
                                        elapsedBefore, passwordFilesByHash, statesSnapshot] {
    int updated = 0;
    int skipped = 0;
    int failed = 0;
    int completed = completedBefore;
    QElapsedTimer timer;
    timer.start();
    for (int index = startIndex; index < taskFiles.size(); ++index) {
      if (cancelRequested_.load()) break;
      const QString& file = taskFiles.at(index);
      const QString status = statesSnapshot.value(index).second;
      if (status == "已更新" || status == "已跳过" || status == "更新失败") continue;
      const QString tempPath = file + ".header-updating.tmp";
      emit fileActiveOutputChanged(index, tempPath);
      if (!EncryptTools::CryptoService::isWxEncryptedFile(file)) {
        ++skipped;
        emit fileProgressChanged(index, 100);
        emit fileStatusChanged(index, "已跳过");
        emit fileActiveOutputChanged(index, QString());
      } else if (!EncryptTools::CryptoService::needsHeaderUpdate(file)) {
        ++skipped;
        emit fileProgressChanged(index, 100);
        emit fileStatusChanged(index, "已跳过");
        emit fileActiveOutputChanged(index, QString());
      } else {
        QString error;
        emit fileStatusChanged(index, "正在更新");
        const bool updateSucceeded = EncryptTools::CryptoService::updateHeaderInfo(
            file, passwordFilesByHash, &error, [this, index](int percent) {
          emit fileProgressChanged(index, percent);
        }, [this] { return cancelRequested_.load(); }, tempPath);
        if (cancelRequested_.load()) {
          emit fileStatusChanged(index, "已停止");
          emit logMessage(QString("已暂停：%1").arg(file));
          break;
        }
        if (updateSucceeded) {
          ++updated;
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "已更新");
          emit fileActiveOutputChanged(index, QString());
          emit logMessage(QString("已更新加密文件信息: %1").arg(file));
        } else {
          if (error.contains("不匹配") || error.contains("没有可匹配")) ++skipped;
          else ++failed;
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, error.contains("不匹配") || error.contains("没有可匹")
              ? "已跳过" : "更新失败");
          emit fileActiveOutputChanged(index, QString());
          QFile::remove(tempPath);
          emit logMessage(QString("跳过: %1 (%2)").arg(file, error));
        }
      }
      ++completed;
      emit taskPositionChanged(completed);
      const qint64 remainingMilliseconds = completed > 0 && completed < taskFiles.size()
          ? timer.elapsed() * (taskFiles.size() - completed) / completed
          : (completed >= taskFiles.size() ? 0 : -1);
      emit overallProgressChanged(completed, taskFiles.size(), completed, 0, 0,
          elapsedBefore + timer.elapsed(), remainingMilliseconds);
    }
    if (!cancelRequested_.load())
      emit logMessage(QString("头信息更新完成：更新 %1，跳过 %2，失败 %3。")
                          .arg(updated).arg(skipped).arg(failed));
    emit taskFinished();
  });
}

void FileWorkspace::cancel() {
  if (resumeAvailable_) {
    resumeAvailable_ = false;
    if (taskKind_ == TaskKind::HeaderUpdate) runHeaderUpdateTask(true);
    else runTask(lastEncrypt_, true, lastAllowEncrypted_);
    if (!busy_) resumeAvailable_ = true;
    return;
  }
  cancelRequested_.store(true);
  if (taskKind_ == TaskKind::HeaderUpdate)
    taskStateLabel_->setText("正在暂停…");
  else
    taskStateLabel_->setText("正在暂停，等待当前数据块完成…");
  taskStateLabel_->show();
  cancelButton_->setEnabled(false);
  appendLog("正在停止…");
}

void FileWorkspace::requestStop() {
  cancelRequested_.store(true);
  scanCanceled_.store(true);
}

void FileWorkspace::setBusy(bool busy) {
  busy_ = busy;
  if (taskAutosaveTimer_) {
    if (busy && (taskKind_ == TaskKind::FileCrypto || taskKind_ == TaskKind::HeaderUpdate))
      taskAutosaveTimer_->start();
    else taskAutosaveTimer_->stop();
  }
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
      if (encryptedFiles_.contains(files.at(index)))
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
  bool needsPassword = encrypt || !selectedPasswordPaths_.isEmpty();
  for (int index = startIndex; index < files.size(); ++index) {
    if (isTemporaryEncryptionFile(files.at(index)) && !allowTemporary) continue;
    const bool encrypted = encryptedFiles_.contains(files.at(index));
    if ((encrypt && (!encrypted || allowEncrypted)) || (!encrypt && encrypted)) {
      hasProcessableFile = true;
      if (encrypt || needsPassword) break;
      const QList<QList<QByteArray>> layers =
          EncryptTools::CryptoService::passwordFileLayers(files.at(index));
      if (layers.isEmpty() || layers.constFirst().isEmpty()) {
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
      const QString message = QString("警告：%1").arg(error.what());
      appendLog(message);
      QMessageBox::warning(this, "无法开始任务", message);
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
  if (!encrypt && !needsPassword)
    appendLog("未手动选择密码文件，将根据加密文件头自动匹配密码文件。");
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
        totalBytes += fileSizes.at(index);
      }
      QVector<qint64> suffixBytes(files.size() + 1, 0);
      for (int index = files.size() - 1; index >= 0; --index)
        suffixBytes[index] = suffixBytes[index + 1] +
            (processable.at(index) ? fileSizes.at(index) : 0);
      qint64 completedBytesBefore = 0;
      int completedProcessableBefore = 0;
      for (int index = 0; index < startIndex; ++index) {
        completedBytesBefore += fileSizes.at(index);
        if (processable.at(index)) ++completedProcessableBefore;
      }
      EncryptTools::TaskEtaEstimator etaEstimator;
      int remainingProcessableFiles = 0;
      for (int index = startIndex; index < files.size(); ++index) {
        if (isTemporaryEncryptionFile(files.at(index)) && !allowTemporary) continue;
        const bool encrypted = encryptedSnapshot.contains(files.at(index));
        if ((encrypt && (!encrypted || allowEncrypted)) || (!encrypt && encrypted))
          ++remainingProcessableFiles;
      }
#if 0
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
#endif
      std::atomic_int completed{completedBefore};
      std::atomic_int completedProcessable{completedProcessableBefore};
      std::atomic<qint64> completedBytes{completedBytesBefore};
      std::atomic_int skipped{0};
      std::atomic_int remainingFiles{remainingProcessableFiles};
      QMutex stateMutex;
      QMutex activeOutputsMutex;
      qint64 lastOverallReportMs = 0;
      qint64 processingStartMs = 0;

      auto estimateRemainingParallel = [&](int nextIndex, int remainingCount,
                                       qint64 currentRemainingBytes, bool currentActive,
                                       qint64 currentProcessedBytes = 0,
                                       qint64 currentElapsedMs = 0) {
        QMutexLocker locker(&stateMutex);
        const qint64 futureBytes = nextIndex < files.size() ? suffixBytes[nextIndex + 1] : 0;
        if (futureBytes <= 0 && remainingCount <= 0 && !currentActive) return qint64{0};
        return etaEstimator.remainingMs(futureBytes, remainingCount, currentRemainingBytes,
            currentActive, currentProcessedBytes, currentElapsedMs, systemCpuLoad());
      };
      auto reportOverallParallel = [&](qint64 remainingMs = -1) {
        const qint64 processingElapsed = processingStartMs > 0
            ? qMax<qint64>(0, elapsedTimer.elapsed() - processingStartMs) : 0;
        emit overallProgressChanged(completed.load(), files.size(), completedProcessable.load(),
            completedBytes.load(), totalBytes, elapsedBefore + processingElapsed, remainingMs);
      };
      auto finishFile = [&](int index, qint64 fileSize, qint64 accountedBytes,
                            bool wasSkipped) {
        if (wasSkipped) skipped.fetch_add(1);
        completed.fetch_add(1);
        completedProcessable.fetch_add(1);
        completedBytes.fetch_add(qMax<qint64>(0, fileSize - accountedBytes));
        emit taskPositionChanged(completed.load());
        reportOverallParallel(estimateRemainingParallel(index + 1, remainingFiles.load(), 0, false));
      };
      auto getActiveOutput = [&](int index) {
        QMutexLocker locker(&activeOutputsMutex);
        return activeOutputs.value(index);
      };
      auto setActiveOutput = [&](int index, const QString& output) {
        QMutexLocker locker(&activeOutputsMutex);
        if (output.isEmpty()) activeOutputs.remove(index);
        else activeOutputs.insert(index, output);
      };

      QHash<QString, QList<int>> skipBatches;
      QList<int> taskIndices;
      int classifiedSinceReport = 0;
      auto flushSkipBatch = [&](const QString& status) {
        auto it = skipBatches.find(status);
        if (it == skipBatches.end()) return;
        const QList<int> batch = it.value();
        skipBatches.remove(status);
        if (!batch.isEmpty()) emit fileSkipBatchChanged(batch, status);
      };
      for (int index = startIndex; index < files.size(); ++index) {
        if (cancelRequested_.load()) break;
        const QString& file = files.at(index);
        const bool alreadyEncrypted = encryptedSnapshot.contains(file);
        const bool temporaryFile = isTemporaryEncryptionFile(file);
        const bool expectedEncrypted = encryptedSnapshot.contains(file);
        const bool actualProcessable = (!temporaryFile || allowTemporary) &&
            (encrypt ? (!alreadyEncrypted || allowEncrypted) : alreadyEncrypted);
        const bool expectedProcessable = (!temporaryFile || allowTemporary) &&
            (encrypt ? (!expectedEncrypted || allowEncrypted) : expectedEncrypted);
        if (actualProcessable != expectedProcessable)
          remainingFiles.fetch_add(actualProcessable ? 1 : -1);
        remainingFiles = qMax(0, remainingFiles.load());

        QString skipStatus;
        if (temporaryFile && !allowTemporary) skipStatus = "临时文件-跳过";
        else if (encrypt && alreadyEncrypted && !allowEncrypted) skipStatus = "已加密-跳过";
        else if (!encrypt && !alreadyEncrypted) skipStatus = "跳过";
        if (!skipStatus.isEmpty()) {
          skipBatches[skipStatus].append(index);
          completed.fetch_add(1);
          completedBytes.fetch_add(fileSizes.at(index));
          if (skipBatches[skipStatus].size() >= 256) flushSkipBatch(skipStatus);
          if (++classifiedSinceReport >= 256) {
            classifiedSinceReport = 0;
            emit taskPositionChanged(completed.load());
            reportOverallParallel(estimateRemainingParallel(index + 1,
                remainingFiles.load(), 0, false));
          }
          continue;
        }
        remainingFiles.fetch_sub(1);
        remainingFiles = qMax(0, remainingFiles.load());
        taskIndices.append(index);
        if (++classifiedSinceReport >= 256) {
          classifiedSinceReport = 0;
          emit taskPositionChanged(completed.load());
          reportOverallParallel(estimateRemainingParallel(index + 1,
              remainingFiles.load(), 0, false));
        }
      }
      for (const QString& status : skipBatches.keys()) flushSkipBatch(status);
      processingStartMs = elapsedTimer.elapsed();
      emit taskPositionChanged(completed.load());
      reportOverallParallel(estimateRemainingParallel(startIndex, remainingFiles.load(), 0, false));

      if (taskIndices.isEmpty()) {
        if (!cancelRequested_.load()) {
          emit logMessage(QString("处理完成：%1，跳过：%2，总计：%3")
              .arg(completed.load()).arg(skipped.load()).arg(files.size()));
          reportOverallParallel(0);
        }
        emit taskFinished();
        return;
      }

      auto processFile = [&](int index) {
        const QString file = files.at(index);
        const qint64 fileSize = fileSizes.at(index);
        const bool alreadyEncrypted = EncryptTools::CryptoService::isWxEncryptedFile(file);
        QString resumeOutput = resume ? getActiveOutput(index) : QString();
        EncryptTools::ResumeSnapshot resumeSnapshot;
        if (!resumeOutput.isEmpty() && QFileInfo::exists(resumeOutput))
          resumeSnapshot = EncryptTools::CryptoService::prepareResume(file, resumeOutput, encrypt);
        if (!resumeOutput.isEmpty() && !resumeSnapshot.valid) {
          QFile::remove(resumeOutput);
          resumeOutput.clear();
          setActiveOutput(index, QString());
          emit fileActiveOutputChanged(index, QString());
        }
        qint64 fileProcessed = resumeSnapshot.valid ? resumeSnapshot.processedBytes : 0;
        const int initialProgress = fileSize > 0
            ? static_cast<int>(qMin<qint64>(100, fileProcessed * 100 / fileSize))
            : (resumeSnapshot.complete ? 100 : 0);
        emit fileStatusChanged(index, "处理中");
        emit fileProgressChanged(index, initialProgress);
        emit logMessage(QString("处理第 %1/%2 个文件: %3")
            .arg(index + 1).arg(files.size()).arg(file));
        if (resumeSnapshot.valid)
          emit logMessage(QString("检测到有效断点，从 %1/%2 字节继续。")
              .arg(fileProcessed).arg(fileSize));
        qint64 accountedBytes = qBound<qint64>(0, fileProcessed,
            qMax<qint64>(0, fileSize));
        completedBytes.fetch_add(accountedBytes);

        QElapsedTimer fileTimer;
        fileTimer.start();
        qint64 lastFileReportMs = 0;
        auto reportProgress = [&](qint64 bytes) {
          fileProcessed += bytes;
          const qint64 newlyAccounted = qMin<qint64>(qMax<qint64>(0, bytes),
              qMax<qint64>(0, fileSize - accountedBytes));
          accountedBytes += newlyAccounted;
          completedBytes.fetch_add(newlyAccounted);
          const int value = fileSize > 0
              ? static_cast<int>(qMin<qint64>(99, fileProcessed * 100 / fileSize)) : 0;
          const qint64 now = elapsedTimer.elapsed();
          if (now - lastFileReportMs >= 100) {
            lastFileReportMs = now;
            emit fileProgressChanged(index, value);
          }
          bool report = false;
          {
            QMutexLocker locker(&stateMutex);
            if (now - lastOverallReportMs >= 100) {
              lastOverallReportMs = now;
              report = true;
            }
          }
          if (report)
            reportOverallParallel(estimateRemainingParallel(index, remainingFiles.load(),
                qMax<qint64>(0, fileSize - fileProcessed), true,
                fileProcessed, fileTimer.elapsed()));
        };

        EncryptTools::CryptoService crypto;
        bool cryptoCompleted = false;
        QString activeOutput;
        QString finalOutput = file;
        try {
          if (encrypt) {
            const bool secondaryEncrypt = alreadyEncrypted;
            const QString output = resumeSnapshot.valid ? resumeOutput
                : outputPath(file, true, inPlace, suffix, randomName, secondaryEncrypt);
            const bool encryptToSameName = output == file + ".encrypting.tmp";
            activeOutput = output;
            setActiveOutput(index, output);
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
                if (cancelRequested_.load()) throw std::runtime_error("任务已取消。");
                if (!replaceFileAtomically(output, file,
                    [this] { return cancelRequested_.load(); }))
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
              if (cancelRequested_.load()) throw std::runtime_error("任务已取消。");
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
                    if (matched == passwordFilesByHash.cend()) { missing = true; break; }
                    const QString matchedPassword = PasswordService::load(matched.value());
                    if (matchedPassword.isEmpty() ||
                        PasswordService::fingerprint(matched.value()) != hash)
                      throw std::runtime_error("密码文件校验失败。");
                    layerPasswords.append(matchedPassword);
                  }
                } catch (const std::exception& error) {
                  layerFailureStatus = "密码文件错误";
                  emit logMessage(QString("第 %1 层密码文件错误: %2 (%3)")
                      .arg(layer).arg(currentInput, QString::fromUtf8(error.what())));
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
              const QString output = resumeCurrentLayer ? resumeOutput
                  : outputPath(currentInput, false, inPlace, suffix, false, false);
              QString layerFinalOutput = inPlace
                  ? decryptedDestinationPath(currentInput, suffix) : output;
              activeOutput = output;
              setActiveOutput(index, output);
              emit fileActiveOutputChanged(index, output);
              cryptoCompleted = false;
              emit logMessage(QString("解密第 %1 层: %2").arg(layer).arg(currentInput));
              crypto.decryptFile(currentInput, output, layerPassword, layerFingerprints,
                  reportProgress, {}, [this] { return cancelRequested_.load(); }, resumeCurrentLayer);
              cryptoCompleted = true;
              if (!inPlace) {
                const QString originalPath = decryptedDestinationPath(currentInput, suffix);
                if (output.compare(originalPath, Qt::CaseInsensitive) != 0 &&
                    QFileInfo::exists(originalPath) && filesIdentical(output, originalPath)) {
                  layerFinalOutput = originalPath;
                  if (!QFile::remove(output)) throw std::runtime_error("清理临时解密文件失败。");
                  emit logMessage(QString("原文件已存在且内容一致，复用: %1").arg(originalPath));
                }
              } else {
                if (cancelRequested_.load()) throw std::runtime_error("任务已取消。");
                if (!replaceFileAtomically(output, layerFinalOutput,
                    [this] { return cancelRequested_.load(); }))
                  throw std::runtime_error("替换原文件失败。");
                if (layerFinalOutput.compare(currentInput, Qt::CaseInsensitive) != 0 &&
                    !removeFileAllowingReadOnly(currentInput))
                  throw std::runtime_error("解密文件已生成，但删除源加密文件失败。");
              }
              finalOutput = layerFinalOutput;
              currentInput = layerFinalOutput;
              emit logMessage(QString("第 %1 层解密完成: %2").arg(layer).arg(currentInput));
            }
            if (!layerFailureStatus.isEmpty()) {
              setActiveOutput(index, QString());
              emit fileActiveOutputChanged(index, QString());
              if (currentInput.compare(file, Qt::CaseInsensitive) != 0)
                emit filePathChanged(index, file, currentInput);
              emit fileProgressChanged(index, 100);
              emit fileStatusChanged(index, layerFailureStatus);
              finishFile(index, fileSize, accountedBytes, true);
              return;
            }
          }
          {
            QMutexLocker locker(&stateMutex);
            etaEstimator.addSample(fileSize, fileTimer.elapsed(), systemCpuLoad());
          }
          emit logMessage(QString("输出: %1").arg(finalOutput));
          emit filePathChanged(index, file, finalOutput);
          setActiveOutput(index, QString());
          emit fileActiveOutputChanged(index, QString());
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "已完成");
          finishFile(index, fileSize, accountedBytes, false);
        } catch (const std::exception& error) {
          const QString errorText = QString::fromUtf8(error.what());
          if (!encrypt && finalOutput.compare(file, Qt::CaseInsensitive) != 0 &&
              QFileInfo::exists(finalOutput))
            emit filePathChanged(index, file, finalOutput);
          if (cancelRequested_.load()) {
            emit fileStatusChanged(index, "已停止");
            emit logMessage(QString("已停止: %1").arg(file));
            reportOverallParallel(estimateRemainingParallel(index, remainingFiles.load(),
                qMax<qint64>(0, fileSize - fileProcessed), true,
                fileProcessed, fileTimer.elapsed()));
            return;
          }
          if (!cryptoCompleted && !activeOutput.isEmpty()) QFile::remove(activeOutput);
          setActiveOutput(index, QString());
          emit fileActiveOutputChanged(index, QString());
          if (!encrypt && (errorText.contains("密码") || errorText.contains("验证") ||
                           errorText.contains("完整性校验") || errorText.contains("解密失败"))) {
            emit fileProgressChanged(index, 100);
            emit fileStatusChanged(index, "密码文件错误");
            emit logMessage(QString("密码文件错误，已跳过: %1 (%2)").arg(file, errorText));
            finishFile(index, fileSize, accountedBytes, true);
            return;
          }
          emit fileProgressChanged(index, 100);
          emit fileStatusChanged(index, "失败");
          emit logMessage(QString("失败: %1 (%2)").arg(file, errorText));
          finishFile(index, fileSize, accountedBytes, false);
        }
      };

      QThreadPool pool;
      QSettings settings;
      pool.setMaxThreadCount(qBound(1, settings.value("System/WorkerThreads", 1).toInt(),
                                    qMax(1, QThread::idealThreadCount())));
      QSemaphore completedTasks(0);
      int startedTasks = 0;
      for (int index : taskIndices) {
        if (cancelRequested_.load()) break;
        pool.start([&, index] {
          if (cancelRequested_.load()) {
            completedTasks.release();
            return;
          }
          try { processFile(index); }
          catch (const std::exception& error) {
            emit logMessage(QString("任务失败: %1").arg(QString::fromUtf8(error.what())));
          } catch (...) {
            emit logMessage("任务失败: unknown error");
          }
          completedTasks.release();
        });
        ++startedTasks;
      }
      completedTasks.acquire(startedTasks);
      if (!cancelRequested_.load()) {
        emit logMessage(QString("处理完成：%1，跳过：%2，总计：%3")
            .arg(completed.load()).arg(skipped.load()).arg(files.size()));
        reportOverallParallel(0);
      }
    } catch (const std::exception& error) {
      emit logMessage(QString("任务失败: %1").arg(QString::fromUtf8(error.what())));
    }
    emit taskFinished();
    return;
  });

}

