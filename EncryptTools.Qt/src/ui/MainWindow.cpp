#include "MainWindow.h"
#include "CollapseButtonIcon.h"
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
#include <QDialog>
#include <QDir>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QCursor>
#include <QIcon>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>

#include <cstdlib>
#include <QListWidgetItem>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPalette>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QThread>
#include <QSplitter>
#include <QScreen>
#include <QSet>
#include <QSizeGrip>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolButton>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
#ifndef Q_OS_WIN
  setWindowFlags(Qt::FramelessWindowHint | Qt::Window);
#endif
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
  QSettings settings;
  restoreGeometry(settings.value("MainWindow/Geometry").toByteArray());
  if (settings.value("MainWindow/Maximized", false).toBool()) showMaximized();
  setStyleSheet(
    "QWidget { color: #1e293b; }"
    "QSplitter::handle:horizontal { background: #e2e8f0; width: 0px; }"
    "QSplitter::handle:hover { background: #cbd5e1; }"
    "QToolTip { color: #f8fafc; background-color: #1e293b; border: 1px solid #334155; "
    "border-radius: 6px; padding: 6px 9px; }"
    "QPushButton { padding: 6px 12px; border: 1px solid #cbd5e1; "
    "border-radius: 6px; background: #ffffff; color: #1e293b; }"
    "QPushButton:hover { background: #f1f5f9; border-color: #94a3b8; }"
    "QPushButton:pressed { background: #e2e8f0; border-color: #64748b; }"
    "QPushButton:disabled { background: #f1f5f9; border-color: #e2e8f0; color: #94a3b8; }"
    "QComboBox { padding: 7px 10px; border: 1px solid #e2e8f0; border-radius: 10px; background: #ffffff; color: #1e293b; }"
    "QComboBox:hover { border-color: #cbd5e1; background: #f8fafc; }"
    "QComboBox:focus { border-color: #2563eb; }"
    "QComboBox:disabled { color: #94a3b8; background: #f8fafc; border-color: #e2e8f0; }"
    "QComboBox::drop-down { border: none; width: 24px; }"
    "QComboBox::down-arrow { image: url(:/icons/chevron-down.svg); width: 16px; height: 16px; margin-right: 5px; }"
    "QComboBox QAbstractItemView { background: #ffffff; color: #1e293b; border: 1px solid #e2e8f0; border-radius: 10px; padding: 6px; outline: 0; selection-background-color: #eaf2ff; selection-color: #1e293b; }"
    "QComboBox QAbstractItemView::item { border-radius: 7px; padding: 7px 9px; min-height: 18px; }"
    "QComboBox QAbstractItemView::item:hover { background: #f1f5f9; }"
    "QComboBox QAbstractItemView::item:selected { background: #eaf2ff; color: #1d4ed8; }"
    "QGroupBox { margin-top: 4px; padding: 4px; border: none; border-radius: 8px; font-weight: 600; }"
    "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 0; padding: 0; color: #334155; }"
    "QCheckBox { spacing: 8px; }"
    "QCheckBox::indicator { width: 20px; height: 20px; }"
    "QCheckBox::indicator:unchecked { image: url(:/icons/checkbox-unchecked.svg); }"
    "QCheckBox::indicator:checked { image: url(:/icons/checkbox-checked.svg); }"
    "QScrollBar:vertical { background: #f1f5f9; width: 12px; margin: 2px; border-radius: 6px; }"
    "QScrollBar:vertical:hover { width: 16px; background: #e2e8f0; }"
    "QScrollBar::handle:vertical { background: #94a3b8; min-height: 36px; border-radius: 6px; }"
    "QScrollBar::handle:vertical:hover { background: #94a3b8; }"
    "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
    "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
    "QScrollBar:horizontal { background: #f1f5f9; height: 12px; margin: 2px; border-radius: 6px; }"
    "QScrollBar:horizontal:hover { height: 16px; background: #e2e8f0; }"
    "QScrollBar::handle:horizontal { background: #94a3b8; min-width: 36px; border-radius: 6px; }"
    "QScrollBar::handle:horizontal:hover { background: #94a3b8; }"
    "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }"
    "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }");

  auto* central = new QWidget(this);
#ifndef Q_OS_WIN
  qApp->installEventFilter(this);
#endif
  auto* centralLayout = new QVBoxLayout(central);
  centralLayout->setContentsMargins(0, 0, 0, 0);
  centralLayout->setSpacing(0);

#ifndef Q_OS_WIN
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

  auto* minimizeButton = new QToolButton(titleBar_);
#ifdef Q_OS_MACOS
  minimizeButton->setText("−");
  minimizeButton->setObjectName("minimizeButton");
  minimizeButton->setFixedSize(14, 14);
#else
  minimizeButton->setObjectName("minimizeButton");
  minimizeButton->setIconSize(QSize(16, 16));
  minimizeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
  minimizeButton->setFixedSize(46, 32);
#endif
  minimizeButton->setFocusPolicy(Qt::NoFocus);
  minimizeButton->setAccessibleName("最小化");
  auto* maximizeButton = new QToolButton(titleBar_);
#ifdef Q_OS_MACOS
  maximizeButton->setText("+");
  maximizeButton->setObjectName("maximizeButton");
  maximizeButton->setFixedSize(14, 14);
#else
  maximizeButton->setIconSize(QSize(16, 16));
  maximizeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
  maximizeButton->setObjectName("maximizeButton");
  maximizeButton->setProperty("maximized", isMaximized());
  maximizeButton->setFixedSize(46, 32);
#endif
  maximizeButton->setFocusPolicy(Qt::NoFocus);
  maximizeButton->setAccessibleName("最大化或还原");
  auto* closeButton = new QToolButton(titleBar_);
#ifdef Q_OS_MACOS
  closeButton->setText("×");
  closeButton->setObjectName("closeButton");
  closeButton->setFixedSize(14, 14);
#else
  closeButton->setIconSize(QSize(16, 16));
  closeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
  closeButton->setObjectName("closeButton");
  closeButton->setFixedSize(46, 32);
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
    "QToolButton { border: 0; background: transparent; padding: 0; margin: 0; }"
    "QToolButton:hover { background: #e2e8f0; }"
    "QToolButton:pressed { background: #cbd5e1; }"
    "QToolButton#minimizeButton { qproperty-icon: url(:/icons/window/minimize.svg); }"
    "QToolButton#maximizeButton[maximized=\"false\"] { qproperty-icon: url(:/icons/window/maximize.svg); }"
    "QToolButton#maximizeButton[maximized=\"true\"] { qproperty-icon: url(:/icons/window/restore.svg); }"
    "QToolButton#closeButton { qproperty-icon: url(:/icons/window/close.svg); }"
    "QToolButton#closeButton:hover { background: #dc2626; qproperty-icon: url(:/icons/window/close-white.svg); }"
    "QToolButton#closeButton:pressed { background: #b91c1c; qproperty-icon: url(:/icons/window/close-white.svg); }");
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
#endif

  mainSplitter_ = new QSplitter(Qt::Horizontal, this);
  mainSplitter_->setObjectName("mainSplitter");
  mainSplitter_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  mainSplitter_->setChildrenCollapsible(true);
  mainSplitter_->setHandleWidth(0);
  centralLayout->addWidget(mainSplitter_, 1);

  auto* sidebar = new QWidget(mainSplitter_);
  sidebar->setObjectName("sidebar");
  sidebar->setMinimumWidth(0);
  sidebar->setStyleSheet(
    "QWidget#sidebar { background: #ffffff; border: none; }");
  QFont sidebarFont = sidebar->font();
  sidebarFont.setPointSize(sidebarFont.pointSize() + 1);
  sidebar->setFont(sidebarFont);
  auto* sidebarLayout = new QVBoxLayout(sidebar);
  sidebarLayout->setContentsMargins(0, 8, 0, 8);
  sidebarLayout->setSpacing(0);

  navigation_ = new QListWidget(sidebar);
  navigation_->setFrameShape(QFrame::NoFrame);
  navigation_->setIconSize(QSize(20, 20));
  navigation_->setSpacing(6);
  navigation_->setCursor(Qt::PointingHandCursor);
  navigation_->viewport()->setCursor(Qt::PointingHandCursor);
  navigation_->setStyleSheet(
    "QListWidget { background: #ffffff; border: none; padding: 6px 0 6px 2px; outline: 0; }"
    "QListWidget::item { min-height: 34px; padding: 8px 10px; border-radius: 6px; color: #475569; background: transparent; }"
    "QListWidget::item:selected { background: transparent; color: #111827; font-weight: 600; }"
    "QListWidget::item:hover { background: #f1f1f1; color: #111827; }");
  sidebarLayout->addWidget(navigation_, 1);
  auto addNavigationItem = [this](const QString& text, const QString& iconPath) {
    auto* item = new QListWidgetItem(QIcon(iconPath), text, navigation_);
    item->setSizeHint(QSize(0, 38));
    navigation_->addItem(item);
  };
  addNavigationItem("文件加密", ":/icons/ico/navigation/file-encryption.ico");
  addNavigationItem("图片加密", ":/icons/ico/navigation/image-encryption.ico");
  addNavigationItem("日志查看", ":/icons/ico/navigation/log-viewer.ico");
  addNavigationItem("管理密码文件", ":/icons/ico/navigation/password-manager.ico");

  auto* sidebarFooter = new QFrame(sidebar);
  sidebarFooter->setStyleSheet(
    "QFrame { border: none; background: transparent; }"
    "QToolButton { text-align: left; padding: 8px 10px; border: 0; border-radius: 6px; color: #475569; background: transparent; }"
    "QToolButton:hover { background: #f1f1f1; color: #111827; }");
  auto* footerLayout = new QVBoxLayout(sidebarFooter);
  footerLayout->setContentsMargins(0, 8, 0, 0);
  footerLayout->setSpacing(4);
  auto* helpButton = new QToolButton(sidebarFooter);
  helpButton->setText("使用帮助");
  helpButton->setIcon(QIcon(":/icons/ico/actions/help.ico"));
  helpButton->setIconSize(QSize(22, 22));
  helpButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  helpButton->setCursor(Qt::PointingHandCursor);
  helpButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  helpButton->setMinimumHeight(36);
  auto* aboutButton = new QToolButton(sidebarFooter);
  aboutButton->setText("关于 encryptTools");
  aboutButton->setIcon(QIcon(":/icons/ico/actions/about.ico"));
  aboutButton->setIconSize(QSize(22, 22));
  aboutButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  aboutButton->setCursor(Qt::PointingHandCursor);
  aboutButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  aboutButton->setMinimumHeight(36);
  auto* shortcutsButton = new QToolButton(sidebarFooter);
  shortcutsButton->setText("系统配置");
  shortcutsButton->setIcon(QIcon(":/icons/ico/actions/settings.ico"));
  shortcutsButton->setIconSize(QSize(22, 22));
  shortcutsButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  shortcutsButton->setCursor(Qt::PointingHandCursor);
  shortcutsButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  shortcutsButton->setMinimumHeight(36);
  footerLayout->addWidget(helpButton);
  footerLayout->addWidget(aboutButton);
  footerLayout->addWidget(shortcutsButton);
  sidebarLayout->addWidget(sidebarFooter);
  connect(helpButton, &QToolButton::clicked, this, &MainWindow::showHelp);
  connect(aboutButton, &QToolButton::clicked, this, &MainWindow::showAbout);
  connect(shortcutsButton, &QToolButton::clicked, this, &MainWindow::showSystemSettings);

  pages_ = new QStackedWidget(mainSplitter_);
  pages_->setObjectName("mainContent");
  pages_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  pages_->setStyleSheet("QWidget#mainContent { background: #ffffff; border: none; }");
  fileWorkspace_ = new FileWorkspace(pages_);
  imageWorkspace_ = new ImageWorkspace(pages_);
  logWorkspace_ = new LogWorkspace(pages_);
  pages_->addWidget(fileWorkspace_);
  pages_->addWidget(imageWorkspace_);
  pages_->addWidget(logWorkspace_);
  loadShortcuts();
  applyShortcuts();

  mainSplitter_->addWidget(sidebar);
  mainSplitter_->addWidget(pages_);
  const QByteArray savedSplitterState = settings.value("MainWindow/MainSplitterV2").toByteArray();
  mainSplitter_->restoreState(savedSplitterState);
  if (mainSplitter_->count() < 2) {
    mainSplitter_->addWidget(sidebar);
    mainSplitter_->addWidget(pages_);
  }
  if (!savedSplitterState.isEmpty()) {
    mainSplitter_->setStretchFactor(0, 0);
    mainSplitter_->setStretchFactor(1, 1);
  } else {
    mainSplitter_->setSizes({180, 520});
  }
  mainSplitter_->setCollapsible(0, true);
  mainSplitter_->setCollapsible(1, false);
  expandedSidebarSizes_ = mainSplitter_->sizes();
  if (expandedSidebarSizes_.isEmpty() || expandedSidebarSizes_.at(0) <= 0)
    expandedSidebarSizes_ = {180, qMax(0, mainSplitter_->width() - 180)};
  navigationCollapseButton_ = new QToolButton(central);
  navigationCollapseButton_->setObjectName("collapseNavigationButton");
  navigationCollapseButton_->setFixedSize(kNavigationCollapseButtonWidth, kNavigationCollapseButtonHeight);
  navigationCollapseButton_->setCursor(Qt::PointingHandCursor);
  navigationCollapseButton_->setIcon(collapseButtonIcon(true, true));
  navigationCollapseButton_->setIconSize(QSize(17, 17));
  navigationCollapseButton_->setToolTip("隐藏菜单");
  navigationCollapseButton_->setStyleSheet(
      "QToolButton { background: #ffffff; border: 1px solid #cbd5e1; border-radius: 4px; }"
      "QToolButton:hover { background: #cbd5e1; }");
  connect(navigationCollapseButton_, &QToolButton::clicked, this,
          &MainWindow::toggleNavigationCollapsed);
  connect(mainSplitter_, &QSplitter::splitterMoved, this,
          &MainWindow::updateNavigationButtonPosition);
  mainSplitter_->installEventFilter(this);
  setCentralWidget(central);
  navigationCollapseButton_->show();
  navigationCollapseButton_->raise();
  if (settings.value("MainWindow/NavigationCollapsed", false).toBool())
    toggleNavigationCollapsed();
  QTimer::singleShot(0, this, &MainWindow::updateNavigationButtonPosition);
  statusBar()->setStyleSheet(
      "QStatusBar { background: #f8fafc; color: #64748b; border: none; }");
  statusBar()->showMessage("就绪");
  statusBar()->addPermanentWidget(new QSizeGrip(statusBar()), 0);

  connect(navigation_, &QListWidget::currentRowChanged, this, &MainWindow::onNavigationChanged);
  navigation_->setCurrentRow(0);
  QTimer::singleShot(0, this, &MainWindow::promptRestoreTask);
}

MainWindow::~MainWindow() {
#ifndef Q_OS_WIN
  if (resizeCursorActive_) QApplication::restoreOverrideCursor();
#endif
}

void MainWindow::toggleNavigationCollapsed() {
  if (mainSplitter_->count() < 2) return;
  QWidget* sidebar = mainSplitter_->widget(0);
  if (navigationCollapsed_) {
    navigationCollapsed_ = false;
    sidebar->setVisible(true);
    if (!expandedSidebarSizes_.isEmpty()) mainSplitter_->setSizes(expandedSidebarSizes_);
  } else {
    const QList<int> currentSizes = mainSplitter_->sizes();
    if (!currentSizes.isEmpty() && currentSizes.at(0) > 0)
      expandedSidebarSizes_ = currentSizes;
    navigationCollapsed_ = true;
    sidebar->setVisible(false);
  }
  navigationCollapseButton_->setIcon(collapseButtonIcon(!navigationCollapsed_, true));
  navigationCollapseButton_->setToolTip(navigationCollapsed_ ? "展开菜单" : "隐藏菜单");
  QTimer::singleShot(0, this, &MainWindow::updateNavigationButtonPosition);
}

void MainWindow::updateNavigationButtonPosition() {
  if (!navigationCollapseButton_ || mainSplitter_->count() < 2) return;
  const QList<int> sizes = mainSplitter_->sizes();
  if (sizes.isEmpty()) return;
  const bool sidebarHidden = sizes.at(0) <= 0;
  if (sidebarHidden != navigationCollapsed_) {
    if (!sidebarHidden) expandedSidebarSizes_ = sizes;
    navigationCollapsed_ = sidebarHidden;
    navigationCollapseButton_->setIcon(collapseButtonIcon(!navigationCollapsed_, true));
    navigationCollapseButton_->setToolTip(navigationCollapsed_ ? "展开菜单" : "隐藏菜单");
  }
  QWidget* parent = navigationCollapseButton_->parentWidget();
  if (!parent) return;
  const QPoint boundary = mainSplitter_->mapTo(parent, QPoint(mainSplitter_->sizes().at(0), 0));
  navigationCollapseButton_->move(
      boundary.x() - (navigationCollapsed_ ? -1 : navigationCollapseButton_->width() / 2),
      boundary.y() + (mainSplitter_->height() - navigationCollapseButton_->height()) / 2);
  navigationCollapseButton_->show();
  navigationCollapseButton_->raise();
}

void MainWindow::closeEvent(QCloseEvent* event) {
  const bool taskActive = fileWorkspace_->hasActiveTask();
  if (taskActive || fileWorkspace_->hasPreviewFiles()) {
    QDialog dialog(this);
    dialog.setWindowTitle("关闭程序");
    dialog.setModal(true);
    auto* dialogLayout = new QVBoxLayout(&dialog);
    dialogLayout->setContentsMargins(20, 16, 20, 16);
    dialogLayout->setSpacing(14);
    auto* message = new QLabel(taskActive
        ? "当前任务尚未完成，是否保存进度后退出？"
        : "当前文件列表尚未清空，是否保存进度后退出？", &dialog);
    message->setWordWrap(true);
    dialogLayout->addWidget(message);
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto* saveButton = new QPushButton("保存进度并退出", &dialog);
    auto* discardButton = new QPushButton("不保存并退出", &dialog);
    auto* cancelButton = new QPushButton("取消", &dialog);
    buttons->addWidget(saveButton);
    buttons->addWidget(discardButton);
    buttons->addWidget(cancelButton);
    dialogLayout->addLayout(buttons);
    int choice = 0;
    connect(saveButton, &QPushButton::clicked, &dialog, [&] {
      choice = 1;
      dialog.accept();
    });
    connect(discardButton, &QPushButton::clicked, &dialog, [&] {
      choice = 2;
      dialog.accept();
    });
    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || choice == 0) {
      event->ignore();
      return;
    }

    if (taskActive) {
      fileWorkspace_->requestStop();
      QThreadPool::globalInstance()->clear();
      if (!QThreadPool::globalInstance()->waitForDone(5000)) {
        QCoreApplication::processEvents();
        if (choice == 1) {
          fileWorkspace_->saveTaskProgress(AppPaths::taskProgressPath());
          fileWorkspace_->postLog("任务未及时停止，已保存进度并强制关闭。");
          Logger::writeInternal("Forced close after stop timeout; task progress saved");
        } else {
          QFile::remove(AppPaths::taskProgressPath());
          fileWorkspace_->postLog("任务未及时停止，未保存进度并强制关闭。");
          Logger::writeInternal("Forced close after stop timeout; task progress discarded");
        }
        std::_Exit(0);
      }
      QCoreApplication::processEvents();
    }
    if (choice == 1) {
      if (!fileWorkspace_->saveTaskProgress(AppPaths::taskProgressPath())) {
        fileWorkspace_->postLog("警告：任务进度保存失败，未退出程序。");
        event->ignore();
        return;
      }
    } else {
      QFile::remove(AppPaths::taskProgressPath());
    }
  }

  QSettings settings;
  settings.setValue("MainWindow/Geometry", saveGeometry());
  settings.setValue("MainWindow/Maximized", isMaximized());
  if (!navigationCollapsed_)
    settings.setValue("MainWindow/MainSplitterV2", mainSplitter_->saveState());
  settings.setValue("MainWindow/NavigationCollapsed", navigationCollapsed_);
  settings.sync();
  fileWorkspace_->saveSettings();
  imageWorkspace_->saveSettings();
  Logger::writeInternal("Application closing");
  fileWorkspace_->requestStop();
  imageWorkspace_->requestStop();
  QThreadPool::globalInstance()->clear();
  QThreadPool::globalInstance()->waitForDone(5000);
  QMainWindow::closeEvent(event);
}

void MainWindow::promptRestoreTask() {
  const QString progressPath = AppPaths::taskProgressPath();
  if (!QFileInfo::exists(progressPath)) {
    const QString legacyPath = QDir(QStandardPaths::writableLocation(
        QStandardPaths::AppLocalDataLocation)).filePath("encryptTools/task-progress.json");
    if (QFileInfo::exists(legacyPath) && QFile::copy(legacyPath, progressPath))
      fileWorkspace_->postLog("已将旧版任务进度迁移到程序安装目录。");
  }
  if (!QFileInfo::exists(progressPath)) return;

  QDialog dialog(this);
  dialog.setWindowTitle("发现上次任务进度");
  dialog.setModal(true);
  auto* dialogLayout = new QVBoxLayout(&dialog);
  dialogLayout->setContentsMargins(20, 16, 20, 16);
  dialogLayout->setSpacing(14);
  auto* message = new QLabel("检测到上次未完成的文件任务，是否加载保存的进度？", &dialog);
  message->setWordWrap(true);
  dialogLayout->addWidget(message);
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(8);
  auto* loadButton = new QPushButton("加载上次进度", &dialog);
  auto* skipButton = new QPushButton("不加载", &dialog);
  buttons->addWidget(loadButton);
  buttons->addWidget(skipButton);
  dialogLayout->addLayout(buttons);
  int choice = 0;
  connect(loadButton, &QPushButton::clicked, &dialog, [&] {
    choice = 1;
    dialog.accept();
  });
  connect(skipButton, &QPushButton::clicked, &dialog, [&] {
    choice = 2;
    dialog.accept();
  });
  dialog.adjustSize();
  const QRect parentGeometry = frameGeometry();
  QRect targetGeometry = dialog.geometry();
  targetGeometry.moveCenter(parentGeometry.center());
  const QRect screenGeometry = screen() ? screen()->availableGeometry() : parentGeometry;
  targetGeometry.moveLeft(qBound(screenGeometry.left(), targetGeometry.left(),
                                 screenGeometry.right() - targetGeometry.width() + 1));
  targetGeometry.moveTop(qBound(screenGeometry.top(), targetGeometry.top(),
                                screenGeometry.bottom() - targetGeometry.height() + 1));
  dialog.move(targetGeometry.topLeft());
  if (dialog.exec() != QDialog::Accepted || choice == 0) choice = 2;
  if (choice == 1) {
    fileWorkspace_->postLog("正在加载上次保存的任务进度。");
    if (!fileWorkspace_->loadTaskProgress(progressPath)) {
      fileWorkspace_->postLog("警告：任务进度文件损坏或无法读取，已创建新的工作区。");
      QFile::remove(progressPath);
    }
  } else {
    fileWorkspace_->postLog("已选择不加载上次任务进度。");
    QFile::remove(progressPath);
  }
}

void MainWindow::changeEvent(QEvent* event) {
  if (event->type() == QEvent::WindowStateChange) {
#ifndef Q_OS_WIN
    resizing_ = false;
    dragging_ = false;
    if (resizeCursorActive_) {
      QApplication::restoreOverrideCursor();
      resizeCursorActive_ = false;
    }
#endif
#ifndef Q_OS_MACOS
    if (auto* button = findChild<QToolButton*>("maximizeButton")) {
      button->setProperty("maximized", isMaximized());
      button->style()->unpolish(button);
      button->style()->polish(button);
      button->update();
      button->setAccessibleName(isMaximized() ? "还原" : "最大化");
    }
#endif
  }
  QMainWindow::changeEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent* event) {
  QMainWindow::resizeEvent(event);
  updateNavigationButtonPosition();
}

#ifndef Q_OS_WIN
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
#endif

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
  PasswordManager dialog(this, [this](const QString& message) {
    fileWorkspace_->postLog(message);
  });
  dialog.exec();
  fileWorkspace_->refreshPasswords();
  imageWorkspace_->refreshPasswords();
}

void MainWindow::showHelp() {
  QDesktopServices::openUrl(QUrl("https://github.com/xiaowen1448/encryptTools"));
}

void MainWindow::showAbout() {
  QDialog dialog(this);
  dialog.setWindowTitle("关于 encryptTools");
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(24, 20, 24, 20);
  layout->setSpacing(12);

  auto* iconLabel = new QLabel(&dialog);
  iconLabel->setAlignment(Qt::AlignHCenter);
  iconLabel->setPixmap(QIcon(":/app2.png").pixmap(64, 64));
  layout->addWidget(iconLabel);

  auto* titleLabel = new QLabel(
      QString("<h2>encryptTools %1</h2>").arg(QApplication::applicationVersion()), &dialog);
  titleLabel->setAlignment(Qt::AlignHCenter);
  layout->addWidget(titleLabel);

  auto* descriptionLabel = new QLabel(
      "跨平台安全文件工作台<br>Qt 6 · OpenSSL · AES-256-GCM<br>"
      "支持 Windows、Ubuntu / Linux 与 macOS。", &dialog);
  descriptionLabel->setAlignment(Qt::AlignHCenter);
  layout->addWidget(descriptionLabel);

  auto* authorLabel = new QLabel(
      "<a href='https://github.com/xiaowen1448/encryptTools'>作者：xiaowen_1448</a>", &dialog);
  authorLabel->setAlignment(Qt::AlignHCenter);
  authorLabel->setOpenExternalLinks(true);
  layout->addWidget(authorLabel);

  auto* projectLabel = new QLabel(
      "<a href='https://github.com/xiaowen1448/encryptTools'>"
      "https://github.com/xiaowen1448/encryptTools</a>", &dialog);
  projectLabel->setAlignment(Qt::AlignHCenter);
  projectLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
  projectLabel->setOpenExternalLinks(true);
  layout->addWidget(projectLabel);

  auto* closeButton = new QPushButton("关闭", &dialog);
  connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  layout->addWidget(closeButton, 0, Qt::AlignHCenter);
  dialog.exec();
}

void MainWindow::loadShortcuts() {
  QSettings settings;
  shortcuts_["Encrypt"] = QKeySequence(settings.value("Shortcuts/Encrypt", "Ctrl+A").toString());
  shortcuts_["Decrypt"] = QKeySequence(settings.value("Shortcuts/Decrypt", "Ctrl+B").toString());
  shortcuts_["Import"] = QKeySequence(settings.value("Shortcuts/Import", "Ctrl+O").toString());
  shortcuts_["Clear"] = QKeySequence(settings.value("Shortcuts/Clear", "Ctrl+Shift+W").toString());
  shortcuts_["ToggleControls"] = QKeySequence(
      settings.value("Shortcuts/ToggleControls", "Ctrl+Shift+C").toString());
  shortcuts_["Pause"] = QKeySequence(settings.value("Shortcuts/Pause", "Ctrl+Shift+P").toString());
  shortcuts_["Start"] = QKeySequence(settings.value("Shortcuts/Start", "Ctrl+Shift+Enter").toString());
}

void MainWindow::applyShortcuts() {
  fileWorkspace_->setShortcuts(shortcuts_.value("Encrypt"), shortcuts_.value("Decrypt"),
      shortcuts_.value("Import"), shortcuts_.value("Clear"), shortcuts_.value("ToggleControls"),
      shortcuts_.value("Pause"), shortcuts_.value("Start"));
  imageWorkspace_->setShortcuts(shortcuts_.value("Encrypt"), shortcuts_.value("Decrypt"),
      shortcuts_.value("Import"), shortcuts_.value("Clear"), shortcuts_.value("ToggleControls"),
      shortcuts_.value("Pause"), shortcuts_.value("Start"));
}

void MainWindow::showSystemSettings() {
  QDialog dialog(this);
  dialog.setWindowTitle("系统配置");
  dialog.setModal(true);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(20, 16, 20, 16);
  layout->setSpacing(12);
  auto* form = new QFormLayout;
  form->setSpacing(10);
  QHash<QString, QKeySequenceEdit*> editors;
  const QList<QPair<QString, QString>> actions{
      {"Encrypt", "加密"}, {"Decrypt", "解密"}, {"Import", "导入文件/图片"},
      {"Clear", "清空工作区"}, {"ToggleControls", "折叠/展开按钮区"},
      {"Pause", "暂停任务"}, {"Start", "启动/继续任务"}};
  for (const auto& action : actions) {
    auto* editor = new QKeySequenceEdit(shortcuts_.value(action.first), &dialog);
    editors.insert(action.first, editor);
    form->addRow(action.second, editor);
  }
  auto* threadSpinBox = new QSpinBox(&dialog);
  threadSpinBox->setRange(1, qMax(1, QThread::idealThreadCount()));
  QSettings settings;
  threadSpinBox->setValue(qBound(1, settings.value("System/WorkerThreads", 1).toInt(),
                                 threadSpinBox->maximum()));
  threadSpinBox->setToolTip("加密和解密任务并行线程数，默认 1");
  form->addRow("工作线程数", threadSpinBox);
  layout->addLayout(form);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
    QSet<QString> used;
    for (const auto& action : actions) {
      const QKeySequence sequence = editors.value(action.first)->keySequence();
      if (sequence.isEmpty()) continue;
      const QString key = sequence.toString(QKeySequence::PortableText);
      if (used.contains(key)) {
        QMessageBox::warning(&dialog, "快捷键冲突", "不同功能不能使用相同的快捷键。");
        return;
      }
      used.insert(key);
    }
    for (const auto& action : actions)
      shortcuts_[action.first] = editors.value(action.first)->keySequence();
    QSettings settings;
    for (auto it = shortcuts_.begin(); it != shortcuts_.end(); ++it)
      settings.setValue("Shortcuts/" + it.key(), it.value().toString(QKeySequence::PortableText));
    settings.setValue("System/WorkerThreads", threadSpinBox->value());
    applyShortcuts();
    dialog.accept();
  });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  dialog.exec();
}
