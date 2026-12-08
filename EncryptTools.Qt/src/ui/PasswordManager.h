#pragma once

#include <QDialog>
#include <functional>

class QListWidget;
class QLineEdit;
class QPushButton;
class QLabel;
class QTextEdit;

class PasswordManager : public QDialog {
  Q_OBJECT
public:
  explicit PasswordManager(QWidget* parent = nullptr,
                           std::function<void(const QString&)> logHandler = {});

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
  void logMessage(const QString& message);

  QListWidget* list_;
  QLineEdit* name_;
  QLineEdit* password_;
  QPushButton* saveButton_;
  QLabel* exportSuccessLabel_ = nullptr;
  std::function<void(const QString&)> logHandler_;
};
