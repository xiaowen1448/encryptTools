#include "MainWindow.h"
#include "PasswordManager.h"
#include "FileWorkspace.h"
#include "ImageWorkspace.h"
#include "LogWorkspace.h"
#include "core/AppPaths.h"
#include "core/Logger.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCoreApplication>
#include <QCloseEvent>
#include <QColor>
#include <QDesktopServices>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QCursor>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPalette>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QSizeGrip>
#include <QStyle>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolButton>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
#ifdef Q_OS_WIN
class NativeCaptionButton : public QToolButton {
public:
  enum class Kind { Minimize, Maximize, Close };

  NativeCaptionButton(Kind kind, QWidget* parent)
    : QToolButton(parent), kind_(kind) {
    const qreal scale = qMax(1.0, devicePixelRatioF());
    const uint dpi = qMax(96u, static_cast<uint>(qRound(scale * 96.0)));
    nativeSize_ = QSize(qMax(32, qRound(GetSystemMetricsForDpi(SM_CXSIZE, dpi) / scale)),
                        qMax(22, qRound(GetSystemMetricsForDpi(SM_CYSIZE, dpi) / scale)));
    setFixedSize(nativeSize_);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setAttribute(Qt::WA_Hover);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setStyleSheet("QToolButton { background: transparent; border: none; padding: 0; margin: 0; }");
  }

  void setRestored(bool restored) {
    if (restored_ == restored) return;
    restored_ = restored;
    update();
  }

protected:
  QSize sizeHint() const override { return nativeSize_; }

  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    if (isEnabled() && (underMouse() || isDown())) {
      QColor hover = kind_ == Kind::Close
          ? (isDown() ? QColor(164, 29, 29) : QColor(196, 43, 28))
          : (isDown() ? QColor(212, 212, 212) : QColor(233, 233, 233));
      painter.fillRect(rect(), hover);
    }
    painter.setPen(kind_ == Kind::Close
        ? (isEnabled() && (underMouse() || isDown()) ? QColor(Qt::white)
                                                    : palette().color(QPalette::Text))
        : QColor(95, 99, 104));
    QFont font("Segoe UI", 9);
    painter.setFont(font);
    const QString text = kind_ == Kind::Close ? "×"
        : kind_ == Kind::Minimize ? "−"
        : restored_ ? "❐" : "□";
    painter.drawText(rect(), Qt::AlignCenter, text);
  }

private:
  Kind kind_;
  QSize nativeSize_;
  bool restored_ = false;
};
#endif
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowFlags(Qt::FramelessWindowHint | Qt::Window);
  setWindowTitle("encryptTools");
  setWindowIcon(QIcon());
  QScreen* screen = QApplication::screenAt(QCursor::pos());
  if (!screen) screen = QApplication::primaryScreen();
  if (screen) {
    const QRect available = screen->availableGeometry();
    setMinimumSize(qMin(720, available.width()), qMin(520, available.height()));
    resize(qMin(720, available.width()), qMin(700, available.height()));
    move(available.center() - rect().center());
  } else {
    resize(720, 700);
    setMinimumSize(720, 520);
  }
  setStyleSheet(
    "QWidget { color: #1e293b; }"
    "QPushButton { padding: 6px 12px; border: 1px solid #cbd5e1; border-radius: 6px; background: #ffffff; }"
    "QPushButton:hover { background: #f1f5f9; border-color: #94a3b8; }"
    "QPushButton:pressed { background: #e2e8f0; }"
    "QComboBox { padding: 7px 10px; border: 1px solid #e2e8f0; border-radius: 10px; background: #ffffff; color: #1e293b; }"
    "QComboBox:hover { border-color: #cbd5e1; background: #f8fafc; }"
    "QComboBox:focus { border-color: #2563eb; }"
    "QComboBox:disabled { color: #94a3b8; background: #f8fafc; border-color: #e2e8f0; }"
    "QComboBox::drop-down { border: none; width: 26px; }"
    "QComboBox::down-arrow { image: url(:/icons/chevron-down.svg); width: 16px; height: 16px; margin-right: 6px; }"
    "QComboBox QAbstractItemView { background: #ffffff; color: #1e293b; border: 1px solid #e2e8f0; border-radius: 10px; padding: 6px; outline: 0; selection-background-color: #eaf2ff; selection-color: #1e293b; }"
    "QComboBox QAbstractItemView::item { border-radius: 7px; padding: 7px 9px; min-height: 18px; }"
    "QComboBox QAbstractItemView::item:hover { background: #f1f5f9; }"
    "QComboBox QAbstractItemView::item:selected { background: #eaf2ff; color: #1d4ed8; }"
    "QGroupBox { margin-top: 10px; padding: 10px; border: 1px solid #e2e8f0; border-radius: 8px; font-weight: 600; }"
    "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 10px; padding: 0 4px; color: #334155; }"
    "QCheckBox { spacing: 6px; }"
    "QScrollBar:vertical { background: transparent; width: 8px; margin: 2px 2px 2px 0; }"
    "QScrollBar::handle:vertical { background: #cbd5e1; min-height: 20px; border-radius: 3px; }"
    "QScrollBar::handle:vertical:hover { background: #94a3b8; }"
    "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
    "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
    "QScrollBar:horizontal { background: transparent; height: 8px; margin: 0 2px 2px 2px; }"
    "QScrollBar::handle:horizontal { background: #cbd5e1; min-width: 20px; border-radius: 3px; }"
    "QScrollBar::handle:horizontal:hover { background: #94a3b8; }"
    "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }"
    "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }");

  auto* central = new QWidget(this);
  qApp->installEventFilter(this);
  auto* centralLayout = new QVBoxLayout(central);
  centralLayout->setContentsMargins(0, 0, 0, 0);
  centralLayout->setSpacing(0);

  titleBar_ = new QFrame(central);
  titleBar_->setFixedHeight(52);
  titleBar_->setStyleSheet("QFrame { background: #f8fafc; border-bottom: 1px solid #e2e8f0; }");
  titleBar_->installEventFilter(this);
  auto* titleLayout = new QHBoxLayout(titleBar_);
#ifdef Q_OS_MACOS
  titleLayout->setContentsMargins(14, 0, 12, 0);
  titleLayout->setSpacing(12);
#else
  titleLayout->setContentsMargins(12, 0, 0, 0);
  titleLayout->setSpacing(12);
#endif

#ifdef Q_OS_WIN
  auto* minimizeButton = new NativeCaptionButton(NativeCaptionButton::Kind::Minimize, titleBar_);
#else
  auto* minimizeButton = new QToolButton(titleBar_);
#endif
#ifdef Q_OS_MACOS
  minimizeButton->setText("−");
  minimizeButton->setObjectName("minimizeButton");
  minimizeButton->setFixedSize(14, 14);
#else
  minimizeButton->setIcon(style()->standardIcon(QStyle::SP_TitleBarMinButton));
  minimizeButton->setIconSize(QSize(18, 18));
  minimizeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
#ifndef Q_OS_WIN
  minimizeButton->setFixedSize(46, 32);
#endif
#endif
  minimizeButton->setFocusPolicy(Qt::NoFocus);
  minimizeButton->setAccessibleName("最小化");
#ifdef Q_OS_WIN
  auto* maximizeButton = new NativeCaptionButton(NativeCaptionButton::Kind::Maximize, titleBar_);
#else
  auto* maximizeButton = new QToolButton(titleBar_);
#endif
#ifdef Q_OS_MACOS
  maximizeButton->setText("+");
  maximizeButton->setObjectName("maximizeButton");
  maximizeButton->setFixedSize(14, 14);
#else
  maximizeButton->setIcon(style()->standardIcon(QStyle::SP_TitleBarMaxButton));
  maximizeButton->setIconSize(QSize(18, 18));
  maximizeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
  maximizeButton->setObjectName("maximizeButton");
#ifndef Q_OS_WIN
  maximizeButton->setFixedSize(46, 32);
#endif
#endif
  maximizeButton->setFocusPolicy(Qt::NoFocus);
  maximizeButton->setAccessibleName("最大化或还原");
#ifdef Q_OS_WIN
  auto* closeButton = new NativeCaptionButton(NativeCaptionButton::Kind::Close, titleBar_);
#else
  auto* closeButton = new QToolButton(titleBar_);
#endif
#ifdef Q_OS_MACOS
  closeButton->setText("×");
  closeButton->setObjectName("closeButton");
  closeButton->setFixedSize(14, 14);
#else
  closeButton->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton));
  closeButton->setIconSize(QSize(18, 18));
  closeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
  closeButton->setObjectName("closeButton");
#ifndef Q_OS_WIN
  closeButton->setFixedSize(46, 32);
#endif
#endif
  closeButton->setFocusPolicy(Qt::NoFocus);
  closeButton->setAccessibleName("关闭");
#ifdef Q_OS_MACOS
  titleBar_->setStyleSheet(
    "QFrame { background: #f8fafc; border-bottom: 1px solid #e2e8f0; }"
    "QToolButton { border: 1px solid rgba(0,0,0,0.08); border-radius: 7px; padding: 0; font-size: 10px; font-weight: 700; }"
    "QToolButton#closeButton { background: #ff5f57; color: transparent; }"
    "QToolButton#minimizeButton { background: #febc2e; color: transparent; }"
    "QToolButton#maximizeButton { background: #28c840; color: transparent; }"
    "QToolButton#closeButton:hover { color: #6e1111; }"
    "QToolButton#minimizeButton:hover { color: #7a4b00; }"
    "QToolButton#maximizeButton:hover { color: #0b5f1d; }");
  titleLayout->addWidget(closeButton);
  titleLayout->addWidget(minimizeButton);
  titleLayout->addWidget(maximizeButton);
  titleLayout->addSpacing(10);
#else
  titleBar_->setStyleSheet(
    "QFrame { background: #f8fafc; border-bottom: 1px solid #e2e8f0; }"
    "QToolButton { border: 0; background: transparent; color: #475569; font-size: 15px; padding: 0; margin: 0; }"
    "QToolButton:hover { background: #e2e8f0; }"
    "QToolButton:pressed { background: #cbd5e1; }"
    "QToolButton#closeButton:hover { background: #dc2626; color: white; }"
    "QToolButton#closeButton:pressed { background: #b91c1c; color: white; }");
#endif

  auto* titleLogo = new QLabel(titleBar_);
  titleLogo->setPixmap(QPixmap(":/app2.png").scaled(30, 30, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  auto* titleText = new QLabel("encryptTools", titleBar_);
  titleText->setStyleSheet("font-size:16px;font-weight:400;color:#0f172a;");
  titleLayout->addWidget(titleLogo);
  titleLayout->addSpacing(4);
  titleLayout->addWidget(titleText);
  titleLayout->addStretch();
#ifndef Q_OS_MACOS
  titleLayout->addWidget(minimizeButton);
  titleLayout->addWidget(maximizeButton);
  titleLayout->addWidget(closeButton);
  titleLayout->setAlignment(minimizeButton, Qt::AlignTop);
  titleLayout->setAlignment(maximizeButton, Qt::AlignTop);
  titleLayout->setAlignment(closeButton, Qt::AlignTop);
#endif
  centralLayout->addWidget(titleBar_);

  connect(minimizeButton, &QToolButton::clicked, this, &QWidget::showMinimized);
  connect(maximizeButton, &QToolButton::clicked, this, [this] {
    isMaximized() ? showNormal() : showMaximized();
  });
  connect(closeButton, &QToolButton::clicked, this, &QWidget::close);

  auto* content = new QWidget(central);
  auto* layout = new QHBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  centralLayout->addWidget(content, 1);

  auto* sidebar = new QWidget(content);
  sidebar->setFixedWidth(180);
  auto* sidebarLayout = new QVBoxLayout(sidebar);
  sidebarLayout->setContentsMargins(10, 10, 10, 10);
  sidebarLayout->setSpacing(0);

  navigation_ = new QListWidget(sidebar);
  navigation_->setFrameShape(QFrame::NoFrame);
  navigation_->setIconSize(QSize(20, 20));
  navigation_->setSpacing(6);
  navigation_->setCursor(Qt::PointingHandCursor);
  navigation_->viewport()->setCursor(Qt::PointingHandCursor);
  navigation_->setStyleSheet(
    "QListWidget { background: #ffffff; border-right: 1px solid #e2e8f0; padding: 6px; outline: 0; }"
    "QListWidget::item { min-height: 34px; padding: 8px 10px; border-radius: 8px; color: #374151; }"
    "QListWidget::item:hover { background: #f1f1f1; color: #111827; }"
    "QListWidget::item:selected { background: #e5e5e5; color: #111827; font-weight: 600; }");
  sidebarLayout->addWidget(navigation_, 1);
  auto addNavigationItem = [this](const QString& text, const QString& iconPath) {
    auto* item = new QListWidgetItem(QIcon(iconPath), text, navigation_);
    item->setSizeHint(QSize(0, 38));
    navigation_->addItem(item);
  };
  addNavigationItem("文件加密", ":/icons/file-lock.svg");
  addNavigationItem("图片加密", ":/icons/photo.svg");
  addNavigationItem("日志查看", ":/icons/file-text.svg");
  addNavigationItem("管理密码文件", ":/icons/key.svg");

  auto* sidebarFooter = new QFrame(sidebar);
  sidebarFooter->setStyleSheet(
    "QFrame { border-top: 1px solid #e2e8f0; background: transparent; }"
    "QToolButton { text-align: left; padding: 8px 10px; border: 0; border-radius: 6px; color: #475569; background: transparent; }"
    "QToolButton:hover { background: #f1f1f1; color: #111827; }");
  auto* footerLayout = new QVBoxLayout(sidebarFooter);
  footerLayout->setContentsMargins(0, 8, 0, 0);
  footerLayout->setSpacing(4);
  auto* helpButton = new QToolButton(sidebarFooter);
  helpButton->setText("使用帮助");
  helpButton->setIcon(QIcon(":/icons/help-circle.svg"));
  helpButton->setIconSize(QSize(18, 18));
  helpButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  helpButton->setCursor(Qt::PointingHandCursor);
  helpButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  helpButton->setMinimumHeight(36);
  auto* aboutButton = new QToolButton(sidebarFooter);
  aboutButton->setText("关于 encryptTools");
  aboutButton->setIcon(QIcon(":/icons/info-circle.svg"));
  aboutButton->setIconSize(QSize(18, 18));
  aboutButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  aboutButton->setCursor(Qt::PointingHandCursor);
  aboutButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  aboutButton->setMinimumHeight(36);
  footerLayout->addWidget(helpButton);
  footerLayout->addWidget(aboutButton);
  sidebarLayout->addWidget(sidebarFooter);
  connect(helpButton, &QToolButton::clicked, this, &MainWindow::showHelp);
  connect(aboutButton, &QToolButton::clicked, this, &MainWindow::showAbout);

  pages_ = new QStackedWidget(content);
  fileWorkspace_ = new FileWorkspace(pages_);
  imageWorkspace_ = new ImageWorkspace(pages_);
  logWorkspace_ = new LogWorkspace(pages_);
  pages_->addWidget(fileWorkspace_);
  pages_->addWidget(imageWorkspace_);
  pages_->addWidget(logWorkspace_);

  layout->addWidget(sidebar);
  layout->addWidget(pages_, 1);
  setCentralWidget(central);
  statusBar()->setStyleSheet("QStatusBar { background: #f8fafc; color: #64748b; border-top: 1px solid #e2e8f0; }");
  statusBar()->showMessage("就绪");
  statusBar()->addPermanentWidget(new QSizeGrip(statusBar()), 0);

  connect(navigation_, &QListWidget::currentRowChanged, this, &MainWindow::onNavigationChanged);
  navigation_->setCurrentRow(0);
  QTimer::singleShot(0, this, &MainWindow::promptRestoreTask);
}

MainWindow::~MainWindow() {
  if (resizeCursorActive_) QApplication::restoreOverrideCursor();
}

void MainWindow::closeEvent(QCloseEvent* event) {
  const bool taskActive = fileWorkspace_->hasActiveTask();
  if (taskActive || fileWorkspace_->hasPreviewFiles()) {
    QMessageBox prompt(this);
    prompt.setIcon(QMessageBox::Question);
    prompt.setWindowTitle("保存任务进度");
    prompt.setText(taskActive
        ? "当前文件任务尚未完成，是否保存进度并退出？"
        : "当前文件预览列表尚未清空，是否保存并退出？");
    QPushButton* saveAndExit = prompt.addButton("保存并退出", QMessageBox::AcceptRole);
    prompt.addButton("取消", QMessageBox::RejectRole);
    QPushButton* discardAndExit = prompt.addButton("不保存并退出", QMessageBox::DestructiveRole);
    prompt.setDefaultButton(saveAndExit);
    prompt.exec();
    const QAbstractButton* clickedButton = prompt.clickedButton();
    if (clickedButton != saveAndExit && clickedButton != discardAndExit) {
      event->ignore();
      return;
    }

    if (taskActive) {
      fileWorkspace_->requestStop();
      QThreadPool::globalInstance()->clear();
      if (!QThreadPool::globalInstance()->waitForDone(5000)) {
        QMessageBox::warning(this, "提示", "任务正在停止，请稍后再试。");
        event->ignore();
        return;
      }
      QCoreApplication::processEvents();
    }
    if (clickedButton == saveAndExit) {
      if (!fileWorkspace_->saveTaskProgress(AppPaths::taskProgressPath())) {
        QMessageBox::warning(this, "提示", "任务进度保存失败，未退出程序。");
        event->ignore();
        return;
      }
    } else {
      QFile::remove(AppPaths::taskProgressPath());
    }
  }

  fileWorkspace_->saveSettings();
  Logger::writeInternal("Application closing");
  fileWorkspace_->requestStop();
  imageWorkspace_->requestStop();
  QThreadPool::globalInstance()->clear();
  QThreadPool::globalInstance()->waitForDone(5000);
  QMainWindow::closeEvent(event);
}

void MainWindow::promptRestoreTask() {
  const QString progressPath = AppPaths::taskProgressPath();
  if (!QFileInfo::exists(progressPath)) return;

  QMessageBox prompt(this);
  prompt.setIcon(QMessageBox::Question);
  prompt.setWindowTitle("发现未完成任务");
  prompt.setText("检测到上次未完成的文件任务，是否加载保存的进度？");
  QPushButton* loadProgress = prompt.addButton("加载进度", QMessageBox::AcceptRole);
  prompt.addButton("不加载", QMessageBox::RejectRole);
  prompt.setDefaultButton(loadProgress);
  prompt.exec();
  if (prompt.clickedButton() == loadProgress) {
    if (!fileWorkspace_->loadTaskProgress(progressPath)) {
      QMessageBox::warning(this, "提示", "任务进度文件损坏或无法读取，已创建新的工作区。");
      QFile::remove(progressPath);
    }
  } else {
    QFile::remove(progressPath);
  }
}

void MainWindow::changeEvent(QEvent* event) {
  if (event->type() == QEvent::WindowStateChange) {
    resizing_ = false;
    dragging_ = false;
    if (resizeCursorActive_) {
      QApplication::restoreOverrideCursor();
      resizeCursorActive_ = false;
    }
#ifndef Q_OS_MACOS
    if (auto* button = findChild<QToolButton*>("maximizeButton")) {
#ifdef Q_OS_WIN
      static_cast<NativeCaptionButton*>(button)->setRestored(isMaximized());
#else
      button->setIcon(style()->standardIcon(isMaximized()
          ? QStyle::SP_TitleBarNormalButton : QStyle::SP_TitleBarMaxButton));
#endif
      button->setAccessibleName(isMaximized() ? "还原" : "最大化");
    }
#endif
  }
  QMainWindow::changeEvent(event);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
  auto* widget = qobject_cast<QWidget*>(watched);
  if (!widget || widget->window() != this || qobject_cast<QAbstractButton*>(watched))
    return QMainWindow::eventFilter(watched, event);
  const bool onTitleBar = watched == titleBar_ || titleBar_->isAncestorOf(widget);

  switch (event->type()) {
    case QEvent::MouseMove: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (resizing_) {
        const QPoint delta = mouse->globalPosition().toPoint() - resizeStartPosition_;
        QRect geometry = resizeStartGeometry_;
        if (resizeEdges_ & Qt::LeftEdge) geometry.setLeft(geometry.left() + delta.x());
        if (resizeEdges_ & Qt::RightEdge) geometry.setRight(geometry.right() + delta.x());
        if (resizeEdges_ & Qt::TopEdge) geometry.setTop(geometry.top() + delta.y());
        if (resizeEdges_ & Qt::BottomEdge) geometry.setBottom(geometry.bottom() + delta.y());
        const QSize minimum = minimumSize();
        if (geometry.width() < minimum.width()) {
          if (resizeEdges_ & Qt::LeftEdge) geometry.setLeft(geometry.right() - minimum.width() + 1);
          else geometry.setRight(geometry.left() + minimum.width() - 1);
        }
        if (geometry.height() < minimum.height()) {
          if (resizeEdges_ & Qt::TopEdge) geometry.setTop(geometry.bottom() - minimum.height() + 1);
          else geometry.setBottom(geometry.top() + minimum.height() - 1);
        }
        setGeometry(geometry);
        return true;
      }
      if (dragging_ && onTitleBar && (mouse->buttons() & Qt::LeftButton)) {
        move(mouse->globalPosition().toPoint() - dragPosition_);
        return true;
      }
      updateResizeCursor(edgesAt(mouse->globalPosition().toPoint()));
      break;
    }
    case QEvent::MouseButtonPress: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() != Qt::LeftButton) break;
      const Qt::Edges edges = edgesAt(mouse->globalPosition().toPoint());
      if (edges) {
        resizing_ = true;
        dragging_ = false;
        resizeStartPosition_ = mouse->globalPosition().toPoint();
        resizeStartGeometry_ = geometry();
        updateResizeCursor(edges);
        return true;
      }
      if (onTitleBar) {
        dragging_ = true;
        dragPosition_ = mouse->globalPosition().toPoint() - frameGeometry().topLeft();
        return true;
      }
      break;
    }
    case QEvent::MouseButtonRelease: {
      if (resizing_) {
        resizing_ = false;
        updateResizeCursor({});
        return true;
      }
      if (dragging_) {
        dragging_ = false;
        return true;
      }
      break;
    }
    case QEvent::MouseButtonDblClick: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (onTitleBar && mouse->button() == Qt::LeftButton) {
        isMaximized() ? showNormal() : showMaximized();
        return true;
      }
      break;
    }
    case QEvent::Leave:
      if (!resizing_ && !dragging_) updateResizeCursor({});
      break;
    default:
      break;
  }
  return QMainWindow::eventFilter(watched, event);
}

Qt::Edges MainWindow::edgesAt(const QPoint& globalPosition) const {
  if (isMaximized() || isFullScreen()) return {};
  const QPoint position = globalPosition - frameGeometry().topLeft();
  const QSize size = frameGeometry().size();
  const int border = 8;
  Qt::Edges edges;
  if (position.x() <= border) edges |= Qt::LeftEdge;
  if (position.x() >= size.width() - border - 1) edges |= Qt::RightEdge;
  if (position.y() <= border) edges |= Qt::TopEdge;
  if (position.y() >= size.height() - border - 1) edges |= Qt::BottomEdge;
  return edges;
}

void MainWindow::updateResizeCursor(Qt::Edges edges) {
  if (edges == resizeEdges_ && resizeCursorActive_ == static_cast<bool>(edges)) return;
  resizeEdges_ = edges;
  if (resizeCursorActive_) {
    QApplication::restoreOverrideCursor();
    resizeCursorActive_ = false;
  }
  if (!edges) return;
  Qt::CursorShape shape = Qt::ArrowCursor;
  if ((edges & Qt::TopEdge) && (edges & Qt::LeftEdge)) shape = Qt::SizeFDiagCursor;
  else if ((edges & Qt::BottomEdge) && (edges & Qt::RightEdge)) shape = Qt::SizeFDiagCursor;
  else if ((edges & Qt::TopEdge) && (edges & Qt::RightEdge)) shape = Qt::SizeBDiagCursor;
  else if ((edges & Qt::BottomEdge) && (edges & Qt::LeftEdge)) shape = Qt::SizeBDiagCursor;
  else if (edges & (Qt::LeftEdge | Qt::RightEdge)) shape = Qt::SizeHorCursor;
  else if (edges & (Qt::TopEdge | Qt::BottomEdge)) shape = Qt::SizeVerCursor;
  QApplication::setOverrideCursor(shape);
  resizeCursorActive_ = true;
}

void MainWindow::onNavigationChanged(int row) {
  switch (row) {
    case 0: pages_->setCurrentWidget(fileWorkspace_); break;
    case 1: pages_->setCurrentWidget(imageWorkspace_); break;
    case 2: pages_->setCurrentWidget(logWorkspace_); break;
    case 3: managePasswords(); navigation_->setCurrentRow(0); break;
    default: break;
  }
}

void MainWindow::managePasswords() {
  PasswordManager dialog(this);
  dialog.exec();
  fileWorkspace_->refreshPasswords();
  imageWorkspace_->refreshPasswords();
}

void MainWindow::showHelp() {
  QDesktopServices::openUrl(QUrl("https://github.com/xiaowen1448/encryptTools"));
}

void MainWindow::showAbout() {
  QMessageBox::about(this, "关于",
    "encryptTools 4.5.3\n\n跨平台安全文件工作台\nQt 6 · OpenSSL · AES-256-GCM\n\n支持 Windows、Ubuntu / Linux 与 macOS。");
}
