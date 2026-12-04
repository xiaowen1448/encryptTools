#pragma once

#include <QDialog>
#include <functional>

class QCheckBox;
class QLineEdit;
class QPushButton;

class CreatePasswordDialog : public QDialog {
  Q_OBJECT
public:
  explicit CreatePasswordDialog(QWidget* parent = nullptr,
                                std::function<void(const QString&)> logHandler = {});

private slots:
  void save();

private:
  QCheckBox* randomPassword_;
  QCheckBox* randomName_;
  QLineEdit* password1_;
  QLineEdit* password2_;
  QLineEdit* name_;
  std::function<void(const QString&)> logHandler_;
};
