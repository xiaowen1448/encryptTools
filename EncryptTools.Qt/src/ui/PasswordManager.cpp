#include "PasswordManager.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <archive.h>
#include <archive_entry.h>

#include <stdexcept>

#include "core/AppPaths.h"
#include "core/PasswordService.h"
#include "CreatePasswordDialog.h"

PasswordManager::PasswordManager(QWidget* parent) : QDialog(parent) {
  setWindowTitle("管理密码文件");
  setFixedSize(547, 373);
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
  auto* selectAllButton = new QPushButton("全选", this);
  auto* listButtons = new QHBoxLayout;
  listButtons->setSpacing(8);
  listButtons->addWidget(refreshButton);
  listButtons->addWidget(newButton);
  listButtons->addWidget(importButton);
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
  const QStringList files = QFileDialog::getOpenFileNames(this, "导入密码文件", {}, "密码文件 (*.pwd)");
  for (const QString& source : files) {
    QFileInfo info(source);
    QString destination = AppPaths::passwordDirectory() + "/" + info.fileName();
    if (QDir::cleanPath(info.absoluteFilePath()).compare(QDir::cleanPath(destination), Qt::CaseInsensitive) == 0)
      continue;
    if (QFileInfo::exists(destination) && QMessageBox::question(this, "覆盖", "文件已存在，是否覆盖？") != QMessageBox::Yes)
      continue;
    if (!QFile::copy(source, destination)) QMessageBox::warning(this, "错误", "导入失败: " + source);
  }
  refresh();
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
    archive_entry_set_pathname(entry, QFileInfo(item->text()).fileName().toUtf8().constData());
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
