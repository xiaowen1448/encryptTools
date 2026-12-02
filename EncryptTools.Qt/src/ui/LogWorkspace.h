#pragma once

#include <QWidget>

class QComboBox;
class QLineEdit;
class QPushButton;
class QTextEdit;

class LogWorkspace : public QWidget {
  Q_OBJECT
public:
  explicit LogWorkspace(QWidget* parent = nullptr);

private slots:
  void refresh();
  void openFolder();

private:
  void loadCurrent();

  QComboBox* files_;
  QLineEdit* filter_;
  QPushButton* refreshButton_;
  QPushButton* openButton_;
  QTextEdit* text_;
};
