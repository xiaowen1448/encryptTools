#pragma once

#include <QMainWindow>
#include <QPoint>

class QEvent;
class QCloseEvent;
class QStackedWidget;
class QListWidget;
class FileWorkspace;
class ImageWorkspace;
class LogWorkspace;

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void changeEvent(QEvent* event) override;
  void closeEvent(QCloseEvent* event) override;

private slots:
  void onNavigationChanged(int row);
  void managePasswords();
  void showHelp();
  void showAbout();
  void promptRestoreTask();

private:
  QWidget* titleBar_ = nullptr;
  QPoint dragPosition_;
  QListWidget* navigation_;
  QStackedWidget* pages_;
  FileWorkspace* fileWorkspace_;
  ImageWorkspace* imageWorkspace_;
  LogWorkspace* logWorkspace_;
  Qt::Edges resizeEdges_ = {};
  QPoint resizeStartPosition_;
  QRect resizeStartGeometry_;
  bool dragging_ = false;
  bool resizing_ = false;
  bool resizeCursorActive_ = false;

  Qt::Edges edgesAt(const QPoint& globalPosition) const;
  void updateResizeCursor(Qt::Edges edges);
};
