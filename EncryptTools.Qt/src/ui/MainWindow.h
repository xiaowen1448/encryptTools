#pragma once

#include <QMainWindow>
#include <QPoint>
#include <QHash>
#include <QKeySequence>

class QEvent;
class QCloseEvent;
class QStackedWidget;
class QListWidget;
class QSplitter;
class QToolButton;
class FileWorkspace;
class ImageWorkspace;
class LogWorkspace;

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

protected:
#ifndef Q_OS_WIN
  bool eventFilter(QObject* watched, QEvent* event) override;
#endif
  void changeEvent(QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void closeEvent(QCloseEvent* event) override;

private slots:
  void onNavigationChanged(int row);
  void managePasswords();
  void showHelp();
  void showAbout();
  void showSystemSettings();
  void loadShortcuts();
  void applyShortcuts();
  void toggleNavigationCollapsed();
  void updateNavigationButtonPosition();
  void promptRestoreTask();

private:
#ifndef Q_OS_WIN
  QWidget* titleBar_ = nullptr;
  QPoint dragPosition_;
#endif
  QListWidget* navigation_;
  QStackedWidget* pages_;
  QSplitter* mainSplitter_ = nullptr;
  QToolButton* navigationCollapseButton_ = nullptr;
  QList<int> expandedSidebarSizes_;
  bool navigationCollapsed_ = false;
  FileWorkspace* fileWorkspace_;
  ImageWorkspace* imageWorkspace_;
  LogWorkspace* logWorkspace_;
  QHash<QString, QKeySequence> shortcuts_;
#ifndef Q_OS_WIN
  Qt::Edges resizeEdges_ = {};
  QPoint resizeStartPosition_;
  QRect resizeStartGeometry_;
  bool dragging_ = false;
  bool resizing_ = false;
  bool resizeCursorActive_ = false;

  Qt::Edges edgesAt(const QPoint& globalPosition) const;
  void updateResizeCursor(Qt::Edges edges);
#endif
};
