#pragma once

#include <QDialog>

class QCheckBox;
class QLineEdit;
class QPushButton;

class CreatePasswordDialog : public QDialog {
  Q_OBJECT
public:
  explicit CreatePasswordDialog(QWidget* parent = nullptr);

private slots:
  void save();

private:
  QCheckBox* randomPassword_;
  QCheckBox* randomName_;
  QLineEdit* password1_;
  QLineEdit* password2_;
  QLineEdit* name_;
};
