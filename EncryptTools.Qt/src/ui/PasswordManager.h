#pragma once

#include <QDialog>

class QListWidget;
class QLineEdit;
class QPushButton;
class QTextEdit;

class PasswordManager : public QDialog {
  Q_OBJECT
public:
  explicit PasswordManager(QWidget* parent = nullptr);

private slots:
  void createPassword();
  void refresh();
  void loadSelected();
  void generate();
  void copyPassword();
  void importFiles();
  void deleteSelected();
  void saveSelected();
  void exportSelected();

private:
  QString selectedPath() const;

  QListWidget* list_;
  QLineEdit* name_;
  QLineEdit* password_;
  QPushButton* saveButton_;
};
