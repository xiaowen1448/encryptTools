#include "CreatePasswordDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>

#include "core/AppPaths.h"
#include "core/PasswordService.h"
#include "core/Logger.h"
#include "PasswordVisibility.h"

CreatePasswordDialog::CreatePasswordDialog(QWidget* parent,
                                           std::function<void(const QString&)> logHandler)
  : QDialog(parent), logHandler_(std::move(logHandler)) {
  setWindowTitle("创建密码文件");
  setFixedSize(380, 260);
  setStyleSheet(
    "QDialog { background: #ffffff; }"
    "QLineEdit { padding: 6px 8px; border: 1px solid #cbd5e1; border-radius: 6px; background: #ffffff; }"
    "QLineEdit:focus { border-color: #40a7e3; }");
  randomPassword_ = new QCheckBox("随机密码", this);
  randomPassword_->setChecked(true);
  randomName_ = new QCheckBox("随机文件名", this);
  randomName_->setChecked(true);
  password1_ = new QLineEdit(this);
  password1_->setEchoMode(QLineEdit::Password);
  password2_ = new QLineEdit(this);
  password2_->setEchoMode(QLineEdit::Password);
  name_ = new QLineEdit(this);
  auto* form = new QFormLayout(this);
  auto* visibility1 = addPasswordVisibilityToggle(password1_);
  auto* visibility2 = addPasswordVisibilityToggle(password2_);
  connect(visibility1, &QAction::toggled, visibility2, &QAction::setChecked);
  connect(visibility2, &QAction::toggled, visibility1, &QAction::setChecked);
  auto generatePasswords = [this] {
    password1_->setText(PasswordService::generatePassword());
    password2_->setText(password1_->text());
  };
  addRandomAction(password1_, "随机生成密码", generatePasswords);
  addRandomAction(password2_, "随机生成密码", generatePasswords);
  addRandomAction(name_, "随机生成文件名", [this] {
    name_->setText(PasswordService::generateFileName());
  });
  form->setContentsMargins(10, 10, 10, 10);
  form->setHorizontalSpacing(10);
  form->setVerticalSpacing(6);
  form->addRow(randomPassword_);
  form->addRow(randomName_);
  form->addRow("输入密码", password1_);
  form->addRow("再次输入", password2_);
  form->addRow("文件名", name_);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Close, this);
  buttons->button(QDialogButtonBox::Save)->setText("保存");
  buttons->button(QDialogButtonBox::Close)->setText("关闭");
  form->addRow(buttons);
  connect(buttons->button(QDialogButtonBox::Close), &QPushButton::clicked, this, &QDialog::reject);
  connect(buttons->button(QDialogButtonBox::Save), &QPushButton::clicked, this, &CreatePasswordDialog::save);

  if (randomPassword_->isChecked()) {
    password1_->setText(PasswordService::generatePassword());
    password2_->setText(password1_->text());
  }
  if (randomName_->isChecked()) name_->setText(PasswordService::generateFileName());
  connect(randomPassword_, &QCheckBox::toggled, this, [this](bool checked) {
    if (checked) {
      password1_->setText(PasswordService::generatePassword());
      password2_->setText(password1_->text());
    }
  });
  connect(randomName_, &QCheckBox::toggled, this, [this](bool checked) {
    if (checked) name_->setText(PasswordService::generateFileName());
  });
}

void CreatePasswordDialog::save() {
  const QString password = password1_->text();
  if (password != password2_->text()) {
    if (logHandler_) logHandler_("警告：两次输入的密码不一致。");
    return;
  }
  if (!PasswordService::validateComplexity(password)) {
    if (logHandler_) logHandler_("警告：密码至少12位，需包含大小写字母、数字和特殊字符。");
    return;
  }
  QString name = name_->text().trimmed();
  if (name.isEmpty()) {
    if (logHandler_) logHandler_("警告：请输入文件名。");
    return;
  }
  if (!name.endsWith(".pwd", Qt::CaseInsensitive)) name += ".pwd";
  try {
    PasswordService::save(password, AppPaths::passwordDirectory() + "/" + name);
    accept();
  } catch (const std::exception& error) {
    if (logHandler_) logHandler_(QString("警告：%1").arg(error.what()));
  }
}
