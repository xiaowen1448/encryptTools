#include "PasswordManager.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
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

PasswordManager::PasswordManager(QWidget* parent) : QDialog(parent) {
  setWindowTitle("管理密码文件");
  setMinimumSize(620, 240);
  resize(620, 280);
  setStyleSheet(
    "QDialog { background: #ffffff; }"
    "QListWidget { border: 1px solid #e2e8f0; border-radius: 6px; background: #ffffff; alternate-background-color: #fafafa; }"
    "QListWidget::item { padding: 6px 8px; }"
    "QListWidget::item:selected { background: #e5e5e5; color: #111827; }"
    "QLineEdit { padding: 6px 8px; border: 1px solid #cbd5e1; border-radius: 6px; background: #ffffff; }"
    "QPushButton { padding: 6px 12px; border: 1px solid #cbd5e1; border-radius: 6px; background: #ffffff; }"
    "QPushButton:hover { background: #f1f1f1; }");
  auto* layout = new QVBoxLayout(this);
  list_ = new QListWidget(this);
  list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  layout->addWidget(list_, 3);
  auto* refreshButton = new QPushButton("刷新列表", this);
  auto* newButton = new QPushButton("新建密码文件", this);
  auto* importButton = new QPushButton("导入密码文件", this);
  auto* deleteButton = new QPushButton("删除选中", this);
  deleteButton->setStyleSheet("color:#dc2626;border-color:#fecaca;");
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
  auto* exportButton = new QPushButton("导出选中为 ZIP", this);
  auto* closeButton = new QPushButton("关闭", this);
  auto* buttons = new QHBoxLayout;
  buttons->addWidget(generateButton);
  buttons->addWidget(copyButton);
  buttons->addWidget(saveButton_);
  buttons->addWidget(exportButton);
  buttons->addStretch();
  buttons->addWidget(closeButton);
  layout->addLayout(buttons);

  connect(newButton, &QPushButton::clicked, this, &PasswordManager::createPassword);
  connect(refreshButton, &QPushButton::clicked, this, &PasswordManager::refresh);
  connect(importButton, &QPushButton::clicked, this, &PasswordManager::importFiles);
  connect(deleteButton, &QPushButton::clicked, this, &PasswordManager::deleteSelected);
  connect(selectAllButton, &QPushButton::clicked, list_, &QListWidget::selectAll);
  connect(generateButton, &QPushButton::clicked, this, &PasswordManager::generate);
  connect(copyButton, &QPushButton::clicked, this, &PasswordManager::copyPassword);
  connect(saveButton_, &QPushButton::clicked, this, &PasswordManager::saveSelected);
  connect(exportButton, &QPushButton::clicked, this, &PasswordManager::exportSelected);
  connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
  connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem*, QListWidgetItem*) { loadSelected(); });
  refresh();
}

void PasswordManager::createPassword() {
  CreatePasswordDialog dialog(this);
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

void PasswordManager::loadSelected() {
  const QString path = selectedPath();
  if (path.isEmpty()) { name_->clear(); password_->clear(); saveButton_->setEnabled(false); return; }
  name_->setText(QFileInfo(path).fileName());
  try { password_->setText(PasswordService::load(path)); }
  catch (const std::exception& error) { password_->clear(); QMessageBox::warning(this, "提示", error.what()); }
  saveButton_->setEnabled(true);
}

void PasswordManager::generate() {
  if (selectedPath().isEmpty()) { QMessageBox::information(this, "提示", "请先选择密码文件。"); return; }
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
    QMessageBox::warning(this, "没有可导入的密码文件", details);
    return;
  }

  QString failureDetails;
  for (const ImportFailure& failure : failures)
    failureDetails += failure.source + "：" + failure.reason + "\n";
  QMessageBox confirm(this);
  confirm.setWindowTitle("校验完成");
  confirm.setIcon(QMessageBox::Question);
  confirm.setText(QString("校验完成：有效 %1 个，失败 %2 个，覆盖 %3 个。\n\n是否导入有效文件？")
                      .arg(valid.size()).arg(failures.size()).arg(overwriteCount));
  if (!failureDetails.isEmpty()) confirm.setDetailedText(failureDetails);
  confirm.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
  confirm.setDefaultButton(QMessageBox::No);
  if (confirm.exec() != QMessageBox::Yes) return;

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
  QMessageBox::information(this, "导入结果", result);
}

void PasswordManager::deleteSelected() {
  const QList<QListWidgetItem*> items = list_->selectedItems();
  if (items.isEmpty()) {
    QMessageBox::information(this, "提示", "请先选择要删除的密码文件。");
    return;
  }
  QStringList names;
  for (const QListWidgetItem* item : items)
    names.append(QFileInfo(item->text()).fileName());
  const QMessageBox::StandardButton answer = QMessageBox::warning(
      this, "确认删除密码文件",
      QString("确定删除选中的 %1 个密码文件吗？\n\n"
              "删除后，使用这些密码文件加密的文件将无法自动匹配或解密。\n\n%2")
          .arg(items.size()).arg(names.join("\n")),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
  if (answer != QMessageBox::Yes) return;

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
    QMessageBox::information(this, "提示", QString("已删除 %1 个密码文件。").arg(deleted));
  } else {
    QMessageBox::warning(this, "部分删除失败",
        QString("已删除 %1 个，以下文件删除失败：\n%2")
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
      QMessageBox::warning(this, "提示", "新文件已保存，但旧文件删除失败。");
    refresh();
  } catch (const std::exception& error) {
    QMessageBox::warning(this, "错误", error.what());
  }
}

void PasswordManager::exportSelected() {
  const QList<QListWidgetItem*> items = list_->selectedItems();
  if (items.isEmpty()) { QMessageBox::information(this, "提示", "请先选择要导出的密码文件。"); return; }
  const QString destination = QFileDialog::getSaveFileName(this, "导出 ZIP", {}, "ZIP (*.zip)");
  if (destination.isEmpty()) return;
  archive* writer = archive_write_new();
  archive_write_add_filter_none(writer);
  archive_write_set_format_zip(writer);
  if (archive_write_open_filename(writer, destination.toUtf8().constData()) != ARCHIVE_OK) {
    archive_write_free(writer);
    QMessageBox::warning(this, "错误", "无法创建 ZIP 文件。");
    return;
  }
  for (QListWidgetItem* item : items) {
    QFile file(item->text());
    if (!file.open(QIODevice::ReadOnly)) continue;
    const QByteArray data = file.readAll();
    archive_entry* entry = archive_entry_new();
    const QByteArray entryName = QFileInfo(item->text()).fileName().toUtf8();
    archive_entry_set_pathname_utf8(entry, entryName.constData());
    archive_entry_set_size(entry, data.size());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0600);
    archive_write_header(writer, entry);
    archive_write_data(writer, data.constData(), data.size());
    archive_entry_free(entry);
  }
  archive_write_close(writer);
  archive_write_free(writer);
}
