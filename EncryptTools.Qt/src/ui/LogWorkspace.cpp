#include "LogWorkspace.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>

#include "core/AppPaths.h"
#include "core/Logger.h"

LogWorkspace::LogWorkspace(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto* controls = new QHBoxLayout;
  files_ = new QComboBox(this);
  files_->setMinimumWidth(220);
  filter_ = new QLineEdit(this);
  filter_->setPlaceholderText("搜索日志内容…");
  refreshButton_ = new QPushButton("刷新", this);
  openButton_ = new QPushButton("打开日志目录", this);
  controls->addWidget(files_);
  controls->addWidget(filter_);
  controls->addWidget(refreshButton_);
  controls->addWidget(openButton_);
  controls->addStretch();
  auto* controlsPanel = new QFrame(this);
  controlsPanel->setObjectName("logControlsPanel");
  controlsPanel->setStyleSheet(
      "QFrame#logControlsPanel { background: #f8fafc; border: 1px solid #e2e8f0; "
      "border-bottom: none; }");
  auto* controlsFrameLayout = new QVBoxLayout(controlsPanel);
  controlsFrameLayout->setContentsMargins(8, 8, 8, 8);
  controlsFrameLayout->addLayout(controls);
  layout->addWidget(controlsPanel);
  text_ = new QTextEdit(this);
  text_->setReadOnly(true);
  text_->setStyleSheet("background:white;color:#111827;border:1px solid #e2e8f0;");
  layout->addWidget(text_);
  connect(refreshButton_, &QPushButton::clicked, this, &LogWorkspace::refresh);
  connect(openButton_, &QPushButton::clicked, this, &LogWorkspace::openFolder);
  connect(files_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { loadCurrent(); });
  connect(filter_, &QLineEdit::textChanged, this, [this](const QString&) { loadCurrent(); });
  refresh();
}

void LogWorkspace::refresh() {
  const QString current = files_->currentData().toString();
  files_->clear();
  const QStringList names = Logger::logFiles(true);
  for (const QString& name : names) {
    const QString label = name.startsWith("internal-")
        ? "程序内部日志 · " + name
        : "运行日志 · " + name;
    files_->addItem(label, name);
    files_->setItemData(files_->count() - 1, AppPaths::logDirectory() + "/" + name,
                        Qt::ToolTipRole);
  }
  if (!current.isEmpty()) {
    const int index = files_->findData(current);
    if (index >= 0) files_->setCurrentIndex(index);
  }
  loadCurrent();
}

void LogWorkspace::openFolder() {
  const QString path = AppPaths::logDirectory();
  if (!QDir().mkpath(path)) {
    const QString message = QString("警告：无法创建日志目录：%1").arg(path);
    text_->append(message);
    Logger::write(message);
    return;
  }
  if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
    const QString message = QString("警告：无法打开日志目录：%1").arg(path);
    text_->append(message);
    Logger::write(message);
  }
}

void LogWorkspace::loadCurrent() {
  const QString name = files_->currentData().toString();
  if (name.isEmpty()) { text_->clear(); return; }
  QString content = Logger::readFile(AppPaths::logDirectory() + "/" + name);
  const QString keyword = filter_->text();
  if (!keyword.isEmpty()) {
    QStringList lines = content.split('\n');
    QStringList filtered;
    for (const QString& line : lines)
      if (line.contains(keyword, Qt::CaseInsensitive)) filtered.append(line);
    content = filtered.join('\n');
  }
  text_->setPlainText(content);
}
