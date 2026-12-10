#include "FileWorkspaceCommon.h"
#include <QProgressDialog>
#include <QEventLoop>
#include <QScopedValueRollback>

bool FileWorkspace::saveTaskProgress(const QString& filePath) const {
  if (taskFiles_.isEmpty() && rowPaths_.isEmpty()) return false;
  const QStringList files = taskFiles_.isEmpty() ? rowPaths_ : taskFiles_;

  QJsonObject root;
  root["version"] = 1;
  root["savedAt"] = QDateTime::currentDateTime().toString(Qt::ISODate);
  root["taskStarted"] = !taskFiles_.isEmpty();
  root["taskKind"] = taskKind_ == TaskKind::HeaderUpdate ? "headerUpdate" : "fileCrypto";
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
  QJsonArray legacyHeaderFiles;
  for (const QString& path : legacyHeaderFiles_) legacyHeaderFiles.append(path);
  root["legacyHeaderFiles"] = legacyHeaderFiles;
  QJsonArray updatedHeaderFiles;
  for (const QString& path : updatedHeaderFiles_) updatedHeaderFiles.append(path);
  root["updatedHeaderFiles"] = updatedHeaderFiles;

  QJsonArray states;
  for (int index = 0; index < files.size(); ++index) {
    const auto state = fileStates_.value(index, qMakePair(0, QString("待处理")));
    QJsonObject stateObject;
    stateObject["progress"] = state.first;
    stateObject["status"] = state.second;
    stateObject["validation"] = fileValidation_.value(index);
    states.append(stateObject);
  }
  root["states"] = states;

  QJsonObject activeOutputs;
  for (auto it = fileActiveOutputs_.constBegin(); it != fileActiveOutputs_.constEnd(); ++it)
    activeOutputs.insert(QString::number(it.key()), it.value());
  root["activeOutputs"] = activeOutputs;

  QSaveFile output(filePath);
  if (!output.open(QIODevice::WriteOnly)) return false;
  const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Compact);
  if (output.write(payload) != payload.size()) return false;
  if (!output.commit()) return false;
  Logger::writeInternal(QString("Task progress saved: %1").arg(filePath));
  return true;
}

bool FileWorkspace::loadTaskProgress(const QString& filePath) {
  lastLoadProgressUpdateMs_ = -1;
  QProgressDialog progressDialog("正在加载上次任务…", QString(), 0, 100, this);
  progressDialog.setWindowModality(Qt::WindowModal);
  progressDialog.setMinimumDuration(0);
  progressDialog.setCancelButton(nullptr);
  progressDialog.show();
  QScopedValueRollback<QProgressDialog*> progressGuard(loadProgressDialog_, &progressDialog);
  auto updateProgress = [&progressDialog](int value, const QString& text) {
    progressDialog.setValue(value);
    progressDialog.setLabelText(text);
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  };
  updateProgress(5, "正在读取任务进度文件…");
  QFile input(filePath);
  if (!input.open(QIODevice::ReadOnly)) return false;
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(input.readAll(), &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isObject()) return false;
  const QJsonObject root = document.object();
  updateProgress(25, "正在解析任务进度…");
  if (root.value("version").toInt() != 1) return false;

  const QJsonArray filesArray = root.value("files").toArray();
  if (filesArray.isEmpty()) return false;
  QStringList files;
  for (int index = 0; index < filesArray.size(); ++index) {
    const QJsonValue& value = filesArray.at(index);
    const QString path = value.toString();
    if (!path.isEmpty()) files.append(path);
    updateLoadProgress(5 + static_cast<int>((index + 1) * 10 / filesArray.size()),
        index + 1, filesArray.size(), "正在读取文件列表");
  }
  if (files.isEmpty()) return false;

  QVector<qint64> fileSizes;
  for (const QJsonValue& value : root.value("fileSizes").toArray())
    fileSizes.append(value.toVariant().toLongLong());
  if (fileSizes.size() != files.size()) {
    fileSizes.clear();
    for (int index = 0; index < files.size(); ++index) {
      fileSizes.append(QFileInfo(files.at(index)).size());
      updateLoadProgress(15 + static_cast<int>((index + 1) * 20 / files.size()),
          index + 1, files.size(), "正在读取文件大小");
    }
  }

  QHash<int, QPair<int, QString>> states;
  QHash<int, QString> validations;
  const QJsonArray statesArray = root.value("states").toArray();
  for (int index = 0; index < files.size() && index < statesArray.size(); ++index) {
    const QJsonObject stateObject = statesArray.at(index).toObject();
    const QString status = stateObject.value("status").toString("待处理");
    const bool terminal = status == "已完成" || status == "已加密-跳过" ||
        status == "跳过" || status == "临时文件-跳过" || status == "密码文件错误" ||
        status == "密码文件缺失" || status == "解密失败" || status == "失败" ||
        status == "已更新" || status == "已跳过" || status == "更新失败";
    states.insert(index, qMakePair(terminal ? 100
        : qBound(0, stateObject.value("progress").toInt(), 100), status));
    validations.insert(index, stateObject.value("validation").toString());
    updateLoadProgress(35 + static_cast<int>((index + 1) * 15 / files.size()),
        index + 1, files.size(), "正在恢复文件状态");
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
  const QJsonArray pathsArray = root.value("paths").toArray();
  for (int index = 0; index < pathsArray.size(); ++index) {
    const QJsonValue& value = pathsArray.at(index);
    paths.append(value.toString());
    updateLoadProgress(35 + static_cast<int>((index + 1) * 5 / qMax(1, pathsArray.size())),
        index + 1, pathsArray.size(), "正在恢复来源路径");
  }
  QSet<QString> encryptedFiles;
  const QJsonArray encryptedArray = root.value("encryptedFiles").toArray();
  for (int index = 0; index < encryptedArray.size(); ++index) {
    const QJsonValue& value = encryptedArray.at(index);
    encryptedFiles.insert(value.toString());
    updateLoadProgress(40 + static_cast<int>((index + 1) * 5 / encryptedArray.size()),
        index + 1, encryptedArray.size(), "正在恢复加密状态");
  }
  QSet<QString> decryptedFiles;
  const QJsonArray decryptedArray = root.value("decryptedFiles").toArray();
  for (int index = 0; index < decryptedArray.size(); ++index) {
    const QJsonValue& value = decryptedArray.at(index);
    decryptedFiles.insert(value.toString());
    updateLoadProgress(45 + static_cast<int>((index + 1) * 5 / decryptedArray.size()),
        index + 1, decryptedArray.size(), "正在恢复解密状态");
  }
  QSet<QString> legacyHeaderFiles;
  for (const QJsonValue& value : root.value("legacyHeaderFiles").toArray())
    legacyHeaderFiles.insert(value.toString());
  QSet<QString> updatedHeaderFiles;
  for (const QJsonValue& value : root.value("updatedHeaderFiles").toArray())
    updatedHeaderFiles.insert(value.toString());
  updateProgress(55, "正在恢复文件列表和状态…");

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
  overwriteCheck_->setChecked(true);
  recursiveCheck_->setChecked(true);
  randomNameCheck_->setChecked(root.value("randomName").toBool(false));
  pageSize_ = qBound(1, root.value("pageSize").toInt(500), 1000);
  const int pageIndex = pageSizeCombo_->findData(pageSize_);
  if (pageIndex >= 0) {
    pageSizeCombo_->setCurrentIndex(pageIndex);
  } else {
    pageSize_ = 500;
    pageSizeCombo_->setCurrentIndex(pageSizeCombo_->findData(500));
  }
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
  legacyHeaderFiles_ = legacyHeaderFiles;
  updatedHeaderFiles_ = updatedHeaderFiles;
  fileValidation_ = validations;
  const bool taskStarted = root.value("taskStarted").toBool(true);
  taskKind_ = root.value("taskKind").toString("fileCrypto") == "headerUpdate"
      ? TaskKind::HeaderUpdate : TaskKind::FileCrypto;
  taskFiles_ = taskStarted ? files : QStringList{};
  taskFileSizes_ = fileSizes;
  fileStates_ = states;
  taskDirty_ = false;
  fileActiveOutputs_ = activeOutputs;
  int recoveredCompleted = 0;
  for (int index = 0; index < files.size(); ++index) {
    const auto state = states.value(index);
    const QString& status = state.second;
    if (state.first >= 100 || status == "已完成" || status == "已加密-跳过" ||
        status == "跳过" || status == "临时文件-跳过" || status == "密码文件错误" ||
        status == "密码文件缺失" || status == "解密失败" || status == "失败" ||
        status == "已更新" || status == "已跳过" || status == "更新失败")
      ++recoveredCompleted;
  }
  taskCompleted_ = recoveredCompleted;
  taskElapsedMs_ = qMax<qint64>(0, root.value("elapsedMs").toVariant().toLongLong());
  currentPage_ = qBound(0, root.value("currentPage").toInt(),
      qMax(0, (files.size() - 1) / pageSize_));
  lastEncrypt_ = root.value("mode").toString("encrypt") != "decrypt";
  lastAllowEncrypted_ = root.value("allowEncrypted").toBool();
  resumeAvailable_ = taskStarted && taskCompleted_ < files.size();
  cancelRequested_.store(false);
  setBusy(false);
  updateProgress(75, "正在刷新文件表格…");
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
    int completedDataFiles = 0;
    for (int index = 0; index < taskFiles_.size(); ++index) {
      const qint64 fileSize = taskFileSizes_.value(index, 0);
      totalBytes += fileSize;
      const auto stateIt = fileStates_.constFind(index);
      if (stateIt == fileStates_.cend()) {
        if (index < taskCompleted_) completedBytes += fileSize;
        if (index < taskCompleted_) ++completedDataFiles;
        continue;
      }
      const int progress = stateIt->first;
      const QString& status = stateIt->second;
      const bool skipped = status == "已加密-跳过" || status == "跳过" ||
          status == "临时文件-跳过" || status == "密码文件缺失";
      if (skipped) {
        completedBytes += fileSize;
        continue;
      }
      const bool completed = status == "已完成" || status == "失败" ||
          status == "密码文件错误" || status == "解密失败";
      if (completed) {
        completedBytes += fileSize;
        ++completedDataFiles;
      } else if (status == "已停止" || status == "处理中") {
        completedBytes += fileSize * progress / 100;
      }
    }
    if (taskKind_ == TaskKind::HeaderUpdate) {
      updateOverallProgress(taskCompleted_, taskFiles_.size(), taskCompleted_, 0, 0,
          taskElapsedMs_, -1);
    } else {
      updateOverallProgress(taskCompleted_, taskFiles_.size(), completedDataFiles,
          completedBytes, totalBytes, taskElapsedMs_, -1);
    }
    if (taskKind_ == TaskKind::HeaderUpdate && resumeAvailable_) {
      taskStateLabel_->setText("已暂停");
      taskStateLabel_->show();
    }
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
  updateLoadProgress(98, files.size(), files.size(), "正在完成任务进度加载");
  updateProgress(100, "任务进度加载完成。");
  Logger::writeInternal(QString("Task progress loaded: %1").arg(filePath));
  return true;
}

bool FileWorkspace::recoverInterruptedTask(const QStringList& roots) {
  if (busy_ || scanning_ || resumeAvailable_ || roots.isEmpty()) return false;
  QStringList files;
  QStringList temporaryOutputs;
  QSet<QString> seen;
  QSet<QString> modes;
  auto considerTemporary = [&](const QString& temporaryPath) {
      const QFileInfo temporaryInfo(temporaryPath);
      if (!temporaryInfo.isFile() || temporaryInfo.size() <= 0) return;
      const QString fileName = temporaryInfo.fileName();
      bool encrypt = false;
      QString suffix;
      if (fileName.endsWith(".encrypting.tmp", Qt::CaseInsensitive)) {
        encrypt = true;
        suffix = ".encrypting.tmp";
      } else if (fileName.endsWith(".decrypting.tmp", Qt::CaseInsensitive)) {
        suffix = ".decrypting.tmp";
      } else {
        return;
      }
      const QString originalPath = temporaryInfo.absolutePath() + "/" +
          fileName.left(fileName.size() - suffix.size());
      const QFileInfo originalInfo(originalPath);
      if (!originalInfo.isFile()) return;
      const QString key = QDir::cleanPath(originalPath).toCaseFolded();
      if (seen.contains(key)) return;
      seen.insert(key);
      files.append(originalPath);
      temporaryOutputs.append(temporaryPath);
      modes.insert(encrypt ? "encrypt" : "decrypt");
  };
  for (const QString& root : roots) {
    const QFileInfo rootInfo(root);
    if (rootInfo.isFile()) {
      considerTemporary(root + ".encrypting.tmp");
      considerTemporary(root + ".decrypting.tmp");
      continue;
    }
    QDirIterator it(root, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) considerTemporary(it.next());
  }
  if (files.isEmpty()) return false;
  if (modes.size() > 1) {
    appendLog("检测到加密和解密两类临时残留，已保留文件，暂不自动恢复。");
    return false;
  }

  lastEncrypt_ = modes.contains("encrypt");
  lastAllowEncrypted_ = false;
  overwriteCheck_->setChecked(true);
  taskKind_ = TaskKind::FileCrypto;
  paths_ = roots;
  QStringList allFiles = discover(roots, recursiveCheck_->isChecked(), {});
  for (int index = allFiles.size() - 1; index >= 0; --index) {
    if (isTemporaryEncryptionFile(allFiles.at(index))) allFiles.removeAt(index);
  }
  rowPaths_ = allFiles;
  rebuildDisplayRows();
  encryptedFiles_.clear();
  decryptedFiles_.clear();
  updatedHeaderFiles_.clear();
  legacyHeaderFiles_.clear();
  for (const QString& path : allFiles) {
    if (EncryptTools::CryptoService::isWxEncryptedFile(path)) encryptedFiles_.insert(path);
  }
  refreshPasswordFileValidation();
  taskFiles_ = allFiles;
  taskFileSizes_.resize(allFiles.size());
  fileStates_.clear();
  fileActiveOutputs_.clear();
  for (int index = 0; index < allFiles.size(); ++index) {
    taskFileSizes_[index] = QFileInfo(allFiles.at(index)).size();
    fileStates_.insert(index, qMakePair(0, QString("待处理")));
  }
  for (int residualIndex = 0; residualIndex < files.size(); ++residualIndex) {
    const QString residualKey = QDir::cleanPath(files.at(residualIndex)).toCaseFolded();
    for (int index = 0; index < allFiles.size(); ++index) {
      if (QDir::cleanPath(allFiles.at(index)).toCaseFolded() == residualKey) {
        fileStates_[index] = qMakePair(0, QString("处理中"));
        fileActiveOutputs_.insert(index, temporaryOutputs.at(residualIndex));
        break;
      }
    }
  }
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  currentPage_ = 0;
  resumeAvailable_ = true;
  cancelRequested_.store(false);
  showLoadedFileCounts_ = false;
  setBusy(false);
  rebuildTable();
  updatePager();
  updateFileCounts();
  fileCountLabel_->hide();
  completionLabel_->hide();
  progressPanel_->show();
  totalProgress_->show();
  totalProgress_->setValue(0);
  totalProgressLabel_->show();
  totalProgressLabel_->setText(QString("检测到残留任务 · %1 个文件待继续").arg(files.size()));
  taskStateLabel_->setText("待继续");
  taskStateLabel_->show();
  cancelButton_->setIcon(QIcon(":/icons/ico/controls/continue.ico"));
  cancelButton_->setToolTip("继续");
  cancelButton_->setEnabled(true);
  cancelButton_->show();
  saveTaskProgress(AppPaths::taskProgressPath());
  saveSettings();
  appendLog(QString("已识别上次崩溃残留任务：%1 个文件，点击继续恢复。").arg(files.size()));
  return true;
}
