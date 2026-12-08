#include "PasswordManager.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QDateTime>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QVBoxLayout>
#include <archive.h>
#include <archive_entry.h>

#include <stdexcept>

#include "core/AppPaths.h"
#include "core/PasswordService.h"
#include "CreatePasswordDialog.h"
#include "core/Logger.h"

namespace {

struct ImportCandidate {
  QString name;
  QByteArray data;
  QString source;
};

struct ImportFailure {
  QString source;
  QString reason;
};

QString safeEntryName(const char* rawPath) {
  QString path = QString::fromUtf8(rawPath);
  path.replace('\\', '/');
  const QString name = QFileInfo(path).fileName();
  if (name.isEmpty() || name == "." || name == "..") return {};
  return name;
}

bool readZipPasswords(const QString& path, QList<ImportCandidate>& candidates,
                      QList<ImportFailure>& failures) {
  archive* reader = archive_read_new();
  archive_read_support_format_zip(reader);
  archive_read_support_filter_all(reader);
  if (archive_read_open_filename(reader, path.toUtf8().constData(), 10240) != ARCHIVE_OK) {
    failures.append({path, QString::fromUtf8(archive_error_string(reader))});
    archive_read_free(reader);
    return false;
  }

  bool ok = true;
  archive_entry* entry = nullptr;
  int status = ARCHIVE_OK;
  while ((status = archive_read_next_header(reader, &entry)) == ARCHIVE_OK) {
    if (archive_entry_filetype(entry) != AE_IFREG) {
      archive_read_data_skip(reader);
      continue;
    }
    const char* rawPath = archive_entry_pathname_utf8(entry);
    if (!rawPath) rawPath = archive_entry_pathname(entry);
    const QString name = safeEntryName(rawPath);
    if (name.isEmpty()) {
      archive_read_data_skip(reader);
      continue;
    }
    QByteArray data;
    char buffer[8192];
    la_ssize_t count = 0;
    while ((count = archive_read_data(reader, buffer, sizeof(buffer))) > 0)
      data.append(buffer, static_cast<int>(count));
    if (count < 0) {
      failures.append({path + "::" + name,
                       QString::fromUtf8(archive_error_string(reader))});
      ok = false;
      break;
    }
    candidates.append({name, data, path + "::" + name});
  }
  if (status != ARCHIVE_EOF) {
    failures.append({path, QString::fromUtf8(archive_error_string(reader))});
    ok = false;
  }
  archive_read_free(reader);
  return ok;
}

}

PasswordManager::PasswordManager(QWidget* parent,
                                 std::function<void(const QString&)> logHandler)
  : QDialog(parent), logHandler_(std::move(logHandler)) {
  setWindowTitle("管理密码文件");
  setMinimumSize(620, 240);
  resize(620, 280);
  setStyleSheet(
    "QDialog { background: #ffffff; }"
    "QListWidget { border: 1px solid #e2e8f0; border-radius: 0px; background: #ffffff; alternate-background-color: #fafafa; }"
    "QListWidget::item { padding: 6px 8px; }"
    "QListWidget::item:selected { background: #e5e5e5; color: #111827; }"
    "QLineEdit { padding: 6px 8px; border: 1px solid #cbd5e1; border-radius: 6px; background: #ffffff; }");
  auto* layout = new QVBoxLayout(this);
  list_ = new QListWidget(this);
  list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  layout->addWidget(list_, 3);
  auto* refreshButton = new QPushButton("刷新列表", this);
  auto* newButton = new QPushButton("新建密码文件", this);
  auto* importButton = new QPushButton("导入密码文件", this);
  auto* deleteButton = new QPushButton("删除选中", this);
  auto* selectAllButton = new QPushButton("全选", this);
  auto* listButtons = new QHBoxLayout;
  listButtons->setSpacing(8);
  listButtons->addWidget(refreshButton);
  listButtons->addWidget(newButton);
  listButtons->addWidget(importButton);
  listButtons->addWidget(deleteButton);
  listButtons->addWidget(selectAllButton);
  layout->addLayout(listButtons);

  auto* form = new QFormLayout;
  name_ = new QLineEdit(this);
  password_ = new QLineEdit(this);
  form->addRow("文件名", name_);
  form->addRow("文件内密码", password_);
  layout->addLayout(form);

  auto* generateButton = new QPushButton("系统随机派生", this);
  auto* copyButton = new QPushButton("复制密码", this);
  saveButton_ = new QPushButton("保存修改", this);
  exportSuccessLabel_ = new QLabel("✓", this);
  exportSuccessLabel_->setStyleSheet("color:#16a34a;font-size:16px;font-weight:700;");
  exportSuccessLabel_->setToolTip("导出成功");
  exportSuccessLabel_->hide();
  const QString exportButtonText = QString(QChar(0x5bfc)) + QChar(0x51fa) +
      QChar(0x5bc6) + QChar(0x7801) + QChar(0x6587) + QChar(0x4ef6);
  auto* exportButton = new QPushButton(exportButtonText, this);
  auto* closeButton = new QPushButton("关闭", this);
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(8);
  buttons->addWidget(generateButton);
  buttons->addWidget(copyButton);
  buttons->addWidget(saveButton_);
  buttons->addWidget(exportSuccessLabel_);
  buttons->addWidget(exportButton);
  buttons->addStretch();
  buttons->addWidget(closeButton);
  layout->addLayout(buttons);

  connect(newButton, &QPushButton::clicked, this, &PasswordManager::createPassword);
  connect(refreshButton, &QPushButton::clicked, this, &PasswordManager::refresh);
  connect(importButton, &QPushButton::clicked, this, &PasswordManager::importFiles);
  connect(deleteButton, &QPushButton::clicked, this, &PasswordManager::deleteSelected);
  connect(selectAllButton, &QPushButton::clicked, list_, &QListWidget::selectAll);
  connect(list_, &QListWidget::itemSelectionChanged, this, [this] { exportSuccessLabel_->hide(); });
  connect(generateButton, &QPushButton::clicked, this, &PasswordManager::generate);
  connect(copyButton, &QPushButton::clicked, this, &PasswordManager::copyPassword);
  connect(saveButton_, &QPushButton::clicked, this, &PasswordManager::saveSelected);
  connect(exportButton, &QPushButton::clicked, this, &PasswordManager::exportSelected);
  connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
  connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem*, QListWidgetItem*) { loadSelected(); });
  refresh();
}

void PasswordManager::createPassword() {
  CreatePasswordDialog dialog(this, logHandler_);
  if (dialog.exec() == QDialog::Accepted) refresh();
}

void PasswordManager::refresh() {
  list_->clear();
  list_->addItems(PasswordService::listFiles());
  const int rowHeight = list_->count() > 0 ? qMax(28, list_->sizeHintForRow(0)) : 28;
  const int desiredHeight = list_->count() > 0 ? list_->count() * rowHeight + 12 : 80;
  list_->setFixedHeight(qBound(80, desiredHeight, 360));
  adjustSize();
}

QString PasswordManager::selectedPath() const {
  QListWidgetItem* item = list_->currentItem();
  return item ? item->text() : QString();
}

void PasswordManager::logMessage(const QString& message) {
  if (logHandler_) logHandler_(message);
  else Logger::write(message);
}

void PasswordManager::loadSelected() {
  const QString path = selectedPath();
  if (path.isEmpty()) { name_->clear(); password_->clear(); saveButton_->setEnabled(false); return; }
  name_->setText(QFileInfo(path).fileName());
  try { password_->setText(PasswordService::load(path)); }
  catch (const std::exception& error) { password_->clear(); logMessage(QString("警告：%1").arg(error.what())); }
  saveButton_->setEnabled(true);
}

void PasswordManager::generate() {
  if (selectedPath().isEmpty()) { logMessage("警告：请先选择密码文件。"); return; }
  password_->setText(PasswordService::generateSystemPassword());
}

void PasswordManager::copyPassword() {
  QApplication::clipboard()->setText(password_->text());
}

void PasswordManager::importFiles() {
  const QStringList files = QFileDialog::getOpenFileNames(
      this, "导入密码文件或 ZIP 包", {},
      "所有文件 (*);;密码文件 (*.pwd);;ZIP 压缩包 (*.zip)");
  if (files.isEmpty()) return;

  QList<ImportCandidate> candidates;
  QList<ImportFailure> failures;
  for (const QString& source : files) {
    if (QFileInfo(source).suffix().compare("zip", Qt::CaseInsensitive) == 0) {
      const int before = candidates.size();
      if (!readZipPasswords(source, candidates, failures)) {
        while (candidates.size() > before) candidates.removeLast();
      }
      continue;
    }
    QFile file(source);
    if (!file.open(QIODevice::ReadOnly)) {
      failures.append({source, file.errorString()});
      continue;
    }
    candidates.append({QFileInfo(source).fileName(), file.readAll(), source});
  }

  QList<ImportCandidate> valid;
  for (const ImportCandidate& candidate : candidates) {
    if (PasswordService::validate(candidate.data))
      valid.append(candidate);
    else
      failures.append({candidate.source, "密码文件格式或内容校验失败"});
  }

  QSet<QString> usedNames;
  int overwriteCount = 0;
  for (ImportCandidate& candidate : valid) {
    const QFileInfo info(candidate.name);
    const QString base = info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : "." + info.suffix();
    QString name = candidate.name;
    int index = 1;
    while (usedNames.contains(name.toCaseFolded()))
      name = QString("%1_%2%3").arg(base).arg(index++).arg(suffix);
    usedNames.insert(name.toCaseFolded());
    candidate.name = name;
    const QString destination = AppPaths::passwordDirectory() + "/" + name;
    if (QFileInfo::exists(destination)) ++overwriteCount;
  }

  if (valid.isEmpty()) {
    QString details;
    for (const ImportFailure& failure : failures)
      details += failure.source + "：" + failure.reason + "\n";
    logMessage("警告：没有可导入的密码文件。\n" + details);
    return;
  }

  QString failureDetails;
  for (const ImportFailure& failure : failures)
    failureDetails += failure.source + "：" + failure.reason + "\n";
  logMessage(QString("密码文件校验完成：有效 %1 个，失败 %2 个，覆盖 %3 个。")
      .arg(valid.size()).arg(failures.size()).arg(overwriteCount));
  if (!failureDetails.isEmpty()) logMessage(failureDetails);

  int imported = 0;
  QStringList writeFailures;
  for (const ImportCandidate& candidate : valid) {
    const QString destination = AppPaths::passwordDirectory() + "/" + candidate.name;
    QSaveFile output(destination);
    if (!output.open(QIODevice::WriteOnly) ||
        output.write(candidate.data) != candidate.data.size() ||
        !output.commit()) {
      writeFailures.append(candidate.name + "：" + output.errorString());
    } else {
      ++imported;
      const QByteArray hash = PasswordService::fingerprint(destination);
      PasswordService::rememberPasswordFile(hash, candidate.name);
    }
  }
  refresh();
  QString result = QString("导入完成：成功 %1 个，失败 %2 个，覆盖 %3 个。")
      .arg(imported).arg(writeFailures.size()).arg(overwriteCount);
  if (!writeFailures.isEmpty()) result += "\n\n" + writeFailures.join("\n");
  logMessage(result);
}

void PasswordManager::deleteSelected() {
  const QList<QListWidgetItem*> items = list_->selectedItems();
  if (items.isEmpty()) {
    logMessage("警告：请先选择要删除的密码文件。");
    return;
  }
  QStringList names;
  for (const QListWidgetItem* item : items)
    names.append(QFileInfo(item->text()).fileName());
  logMessage(QString("警告：正在删除选中的 %1 个密码文件，删除后将无法自动匹配或解密。\n%2")
      .arg(items.size()).arg(names.join("\n")));

  QStringList failures;
  int deleted = 0;
  for (const QListWidgetItem* item : items) {
    if (QFile::remove(item->text()))
      ++deleted;
    else
      failures.append(item->text());
  }
  refresh();
  name_->clear();
  password_->clear();
  saveButton_->setEnabled(false);
  if (failures.isEmpty()) {
    logMessage(QString("已删除 %1 个密码文件。").arg(deleted));
  } else {
    logMessage(QString("警告：已删除 %1 个，以下文件删除失败：\n%2")
        .arg(deleted).arg(failures.join("\n")));
  }
}

void PasswordManager::saveSelected() {
  const QString oldPath = selectedPath();
  if (oldPath.isEmpty()) return;
  QString newName = name_->text().trimmed();
  if (!newName.endsWith(".pwd", Qt::CaseInsensitive)) newName += ".pwd";
  const QString newPath = AppPaths::passwordDirectory() + "/" + newName;
  try {
    PasswordService::save(password_->text(), newPath);
    if (newPath.compare(oldPath, Qt::CaseInsensitive) != 0 && !QFile::remove(oldPath))
      logMessage("警告：新文件已保存，但旧文件删除失败。");
    refresh();
  } catch (const std::exception& error) {
    logMessage(QString("警告：%1").arg(error.what()));
  }
}

void PasswordManager::exportSelected() {
  exportSuccessLabel_->hide();
  auto showExportError = [this](const QString& message) {
    logMessage(message);
    QMessageBox::warning(this, "导出失败", message);
  };
  const QList<QListWidgetItem*> items = list_->selectedItems();
  if (items.isEmpty()) { logMessage("警告：请先选择要导出的密码文件。"); return; }
  const QString passwordFileText = QString(QChar(0x5bc6)) + QChar(0x7801) +
      QChar(0x6587) + QChar(0x4ef6);
  const QString defaultName = items.size() == 1
      ? passwordFileText + ".zip"
      : QString("%1_%2.zip").arg(passwordFileText)
      .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
  QString destination = QFileDialog::getSaveFileName(
      this, "保存 ZIP 文件", QDir::homePath() + "/" + defaultName, "ZIP (*.zip)");
  if (destination.isEmpty()) return;
  if (!destination.endsWith(".zip", Qt::CaseInsensitive)) destination += ".zip";

  archive* writer = archive_write_new();
  if (!writer) { showExportError("警告：无法创建 ZIP 写入器。"); return; }
  archive_write_add_filter_none(writer);
  archive_write_set_format_zip(writer);
  int openStatus = ARCHIVE_OK;
#ifdef Q_OS_WIN
  openStatus = archive_write_open_filename_w(
      writer, reinterpret_cast<const wchar_t*>(destination.utf16()));
#else
  openStatus = archive_write_open_filename(writer, destination.toUtf8().constData());
#endif
  if (openStatus != ARCHIVE_OK) {
    const QString error = QString::fromUtf8(archive_error_string(writer));
    archive_write_free(writer);
    showExportError("警告：无法创建 ZIP 文件：" + destination +
                    (error.isEmpty() ? QString() : "\n" + error));
    return;
  }
  QStringList failures;
  bool writeFailed = false;
  for (QListWidgetItem* item : items) {
    QFile file(item->text());
    if (!file.open(QIODevice::ReadOnly)) {
      failures.append(item->text() + "：" + file.errorString());
      continue;
    }
    const QByteArray fileData = file.readAll();
    if (file.error() != QFileDevice::NoError) {
      failures.append(item->text() + "：" + file.errorString());
      continue;
    }
    archive_entry* entry = archive_entry_new();
    const QByteArray entryName = QFileInfo(item->text()).fileName().toUtf8();
    archive_entry_set_pathname_utf8(entry, entryName.constData());
    archive_entry_set_size(entry, fileData.size());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0600);
    if (archive_write_header(writer, entry) != ARCHIVE_OK) {
      failures.append(item->text() + "：" + QString::fromUtf8(archive_error_string(writer)));
      writeFailed = true;
    } else if (archive_write_data(writer, fileData.constData(), fileData.size()) !=
               static_cast<la_ssize_t>(fileData.size())) {
      failures.append(item->text() + "：" + QString::fromUtf8(archive_error_string(writer)));
      writeFailed = true;
    }
    archive_entry_free(entry);
  }
  const int closeStatus = archive_write_close(writer);
  const QString archiveError = QString::fromUtf8(archive_error_string(writer));
  archive_write_free(writer);
  if (closeStatus != ARCHIVE_OK) {
    QFile::remove(destination);
    showExportError("警告：ZIP 文件写入失败：" + archiveError);
    return;
  }
  if (writeFailed) {
    showExportError(QString("警告：ZIP 文件包含失败项，请重新导出：%1\n%2")
        .arg(destination, failures.join("\n")));
    return;
  }
  if (!failures.isEmpty()) {
    showExportError(QString("警告：ZIP 包已生成，但以下文件导出失败：%1\n%2")
        .arg(destination, failures.join("\n")));
    return;
  }
  const QFileInfo outputInfo(destination);
  if (!outputInfo.exists() || outputInfo.size() <= 0) {
    showExportError("警告：ZIP 文件保存失败，请检查保存路径和写入权限。");
    return;
  }
  exportSuccessLabel_->show();
  logMessage(QString("已将 %1 个密码文件导出为 ZIP：%2")
      .arg(items.size()).arg(destination));
  QMessageBox::information(this, "导出成功", destination);
}
