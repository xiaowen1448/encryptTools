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
#include <QVBoxLayout>
#include <archive.h>
#include <archive_entry.h>

#include <stdexcept>

#include "core/AppPaths.h"
#include "core/PasswordImport.h"
#include "core/PasswordService.h"
#include "CreatePasswordDialog.h"
#include "PasswordVisibility.h"
#include "core/Logger.h"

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
  auto iconButton = [this](const QString& iconName, const QString& tooltip) {
    auto* button = new QPushButton(this);
    button->setIcon(QIcon(QString(":/icons/ico/actions/%1.ico").arg(iconName)));
    button->setIconSize(QSize(22, 22));
    button->setFixedSize(38, 38);
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setFocusPolicy(Qt::NoFocus);
    return button;
  };
  auto* newButton = iconButton("add", "新建密码文件");
  auto* importButton = iconButton("import", "导入密码文件");
  auto* deleteButton = iconButton("delete", "删除选中");
  auto* listButtons = new QHBoxLayout;
  listButtons->setSpacing(8);
  listButtons->setContentsMargins(0, 0, 0, 0);
  listButtons->addWidget(newButton);
  listButtons->addWidget(importButton);
  listButtons->addWidget(deleteButton);
  listButtons->addStretch();
  listButtons->setAlignment(Qt::AlignLeft);
  layout->addLayout(listButtons);

  auto* form = new QFormLayout;
  name_ = new QLineEdit(this);
  password_ = new QLineEdit(this);
  addPasswordVisibilityToggle(password_);
  addRandomAction(password_, "系统随机派生密码", [this] { generate(); });
  form->addRow("文件名", name_);
  form->addRow("文件内密码", password_);
  layout->addLayout(form);

  saveButton_ = iconButton("save", "保存修改");
  exportSuccessLabel_ = new QLabel("✓", this);
  exportSuccessLabel_->setStyleSheet("color:#16a34a;font-size:16px;font-weight:700;");
  exportSuccessLabel_->setToolTip("导出成功");
  exportSuccessLabel_->hide();
  auto* exportButton = iconButton("export", "导出密码文件");
  auto* closeButton = iconButton("close", "关闭");
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(8);
  buttons->setContentsMargins(0, 0, 0, 0);
  buttons->addWidget(saveButton_);
  buttons->addWidget(exportSuccessLabel_);
  buttons->addWidget(exportButton);
  buttons->addStretch();
  buttons->addWidget(closeButton);
  layout->addLayout(buttons);

  connect(newButton, &QPushButton::clicked, this, &PasswordManager::createPassword);
  connect(importButton, &QPushButton::clicked, this, &PasswordManager::importFiles);
  connect(deleteButton, &QPushButton::clicked, this, &PasswordManager::deleteSelected);
  connect(list_, &QListWidget::itemSelectionChanged, this, [this] { exportSuccessLabel_->hide(); });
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

  const PasswordImport::Result prepared =
      PasswordImport::prepare(files, AppPaths::passwordDirectory());
  if (prepared.candidates.isEmpty()) {
    QString details;
    for (const PasswordImport::Failure& failure : prepared.failures)
      details += failure.source + "：" + failure.reason + "\n";
    const QString message = "没有可导入的密码文件。\n" + details.trimmed();
    logMessage("警告：" + message);
    QMessageBox::warning(this, "导入失败", message);
    return;
  }

  int imported = 0;
  QStringList writeFailures;
  for (const PasswordImport::Candidate& candidate : prepared.candidates) {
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

  const int failed = prepared.failures.size() + static_cast<int>(writeFailures.size());
  QString message = QString("导入完成：成功 %1 个，失败 %2 个，覆盖 %3 个。")
      .arg(imported).arg(failed).arg(prepared.overwriteCount);
  QStringList details;
  for (const PasswordImport::Failure& failure : prepared.failures)
    details.append(failure.source + "：" + failure.reason);
  details.append(writeFailures);
  if (!details.isEmpty()) message += "\n\n" + details.join("\n");
  logMessage(message);
  if (failed == 0) {
    QMessageBox::information(this, "导入成功", message);
  } else {
    QMessageBox::warning(this, imported > 0 ? "部分导入成功" : "导入失败", message);
  }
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
