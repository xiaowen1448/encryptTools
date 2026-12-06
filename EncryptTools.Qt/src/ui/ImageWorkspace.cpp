#include "ImageWorkspace.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QClipboard>
#include <QCursor>
#include <QSettings>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QModelIndex>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QProgressBar>
#include <QPaintEvent>
#include <QScrollArea>
#include <QShortcut>
#include <QSplitter>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QRegularExpression>
#include <QUrl>
#include <QThreadPool>
#include <QToolButton>
#include <QWheelEvent>

#include <functional>
#include <stdexcept>

#include "core/AppPaths.h"
#include "core/CryptoUtils.h"
#include "core/Logger.h"
#include "core/PasswordService.h"

class ZoomableImageView : public QLabel {
public:
  explicit ZoomableImageView(QWidget* parent = nullptr) : QLabel(parent) {
    setMinimumSize(160, 120);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAlignment(Qt::AlignCenter);
    setStyleSheet("background:#f8fafc;");
    setFocusPolicy(Qt::StrongFocus);
  }

  void setImage(const QImage& image) {
    image_ = image;
    fitToView_ = true;
    scale_ = 1.0;
    offset_ = QPointF();
    update();
  }

  void zoomBy(qreal factor, const QPointF& anchor = QPointF(-1.0, -1.0)) {
    if (image_.isNull()) return;
    const QPointF zoomAnchor = anchor.x() < 0.0 || anchor.y() < 0.0
        ? QPointF(rect().center())
        : anchor;
    const qreal oldScale = effectiveScale();
    const QSize oldScaledSize = scaledImageSize(oldScale);
    const QPointF oldTopLeft = imageTopLeft(oldScaledSize);
    const QPointF imagePoint((zoomAnchor.x() - oldTopLeft.x()) / oldScale,
                             (zoomAnchor.y() - oldTopLeft.y()) / oldScale);

    scale_ = qBound(0.05, oldScale * factor, 8.0);
    fitToView_ = false;

    const QSize newScaledSize = scaledImageSize(scale_);
    const QPointF newCentered((width() - newScaledSize.width()) / 2.0,
                              (height() - newScaledSize.height()) / 2.0);
    offset_ = zoomAnchor - newCentered - imagePoint * scale_;

    if (newScaledSize.width() <= width() && newScaledSize.height() <= height()) {
      offset_ = QPointF();
    } else {
      offset_.setX(qBound(static_cast<qreal>(width() - newScaledSize.width()),
                          offset_.x(), 0.0));
      offset_.setY(qBound(static_cast<qreal>(height() - newScaledSize.height()),
                          offset_.y(), 0.0));
    }
    update();
  }

  void zoomAtCursor(qreal factor) {
    const QPoint cursorPosition = mapFromGlobal(QCursor::pos());
    const QPointF anchor = rect().contains(cursorPosition)
        ? QPointF(cursorPosition)
        : QPointF(rect().center());
    zoomBy(factor, anchor);
  }

  void setDefaultFileName(const QString& fileName) { defaultFileName_ = fileName; }
  void setSaveAsHandler(std::function<void(const QImage&, const QString&)> handler) {
    saveAsHandler_ = std::move(handler);
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#f8fafc"));
    if (image_.isNull()) return;
    const qreal scale = effectiveScale();
    const QSize scaledSize = scaledImageSize(scale);
    painter.drawPixmap(imageTopLeft(scaledSize), QPixmap::fromImage(image_).scaled(
        scaledSize, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  }

  void wheelEvent(QWheelEvent* event) override {
    if (event->modifiers() & Qt::ControlModifier) {
      zoomBy(event->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12, event->position());
      event->accept();
      return;
    }
    QLabel::wheelEvent(event);
  }

  void contextMenuEvent(QContextMenuEvent* event) override {
    if (image_.isNull()) return;
    QMenu menu(this);
    QAction* saveAs = menu.addAction("另存为");
    connect(saveAs, &QAction::triggered, this, [this, event] {
      if (saveAsHandler_)
        saveAsHandler_(image_, QFileInfo(defaultFileName_).completeBaseName() + ".png");
    });
    menu.exec(event->globalPos());
  }

private:
  qreal fitScale() const {
    const qreal scale = qMin(static_cast<qreal>(width()) / image_.width(),
                             static_cast<qreal>(height()) / image_.height());
    return qMax(0.01, scale);
  }

  qreal effectiveScale() const {
    return fitToView_ ? fitScale() : scale_;
  }

  QSize scaledImageSize(qreal scale) const {
    return QSize(qMax(1, qRound(image_.width() * scale)),
                 qMax(1, qRound(image_.height() * scale)));
  }

  QPointF imageTopLeft(const QSize& scaledSize) const {
    const QPointF centered((width() - scaledSize.width()) / 2.0,
                           (height() - scaledSize.height()) / 2.0);
    return fitToView_ ? centered : centered + offset_;
  }

  QImage image_;
  QString defaultFileName_;
  std::function<void(const QImage&, const QString&)> saveAsHandler_;
  qreal scale_ = 1.0;
  QPointF offset_;
  bool fitToView_ = true;
};

namespace {
constexpr int IconThumbnailRole = Qt::UserRole + 1;

class PopupResizeFilter : public QObject {
public:
  PopupResizeFilter(QWidget* popup, QWidget* mainWindow, QObject* parent)
    : QObject(parent), popup_(popup), mainWindow_(mainWindow) {}

protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || widget->window() != popup_) return false;
    switch (event->type()) {
      case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (resizing_) {
          const int delta = mouse->globalPosition().toPoint().y() - startPosition_.y();
          const int maxHeight = qMax(80, qMin(mainWindow_->height(),
              mainWindow_->frameGeometry().bottom() - popup_->y()));
          const int height = qBound(80, startHeight_ + delta, maxHeight);
          popup_->resize(popup_->width(), height);
          return true;
        }
        const QPoint position = widget->mapTo(popup_, mouse->position().toPoint());
        if (position.y() >= popup_->height() - 6) QApplication::setOverrideCursor(Qt::SizeVerCursor);
        else if (QApplication::overrideCursor()) QApplication::restoreOverrideCursor();
        break;
      }
      case QEvent::MouseButtonPress: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton) break;
        const QPoint position = widget->mapTo(popup_, mouse->position().toPoint());
        if (position.y() < popup_->height() - 6) break;
        resizing_ = true;
        startPosition_ = mouse->globalPosition().toPoint();
        startHeight_ = popup_->height();
        QApplication::setOverrideCursor(Qt::SizeVerCursor);
        return true;
      }
      case QEvent::MouseButtonRelease:
        if (resizing_) {
          resizing_ = false;
          if (QApplication::overrideCursor()) QApplication::restoreOverrideCursor();
          return true;
        }
        break;
      case QEvent::Leave:
      case QEvent::Hide:
        if (!resizing_ && QApplication::overrideCursor()) QApplication::restoreOverrideCursor();
        break;
      default:
        break;
    }
    return false;
  }

private:
  QWidget* popup_ = nullptr;
  QWidget* mainWindow_ = nullptr;
  bool resizing_ = false;
  int startHeight_ = 0;
  QPoint startPosition_;
};

class IconPreviewListView : public QListView {
public:
  explicit IconPreviewListView(QWidget* parent) : QListView(parent) {}

protected:
  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      const QModelIndex index = indexAt(event->position().toPoint());
      if (index.isValid()) {
        setCurrentIndex(index);
        emit clicked(index);
        event->accept();
        return;
      }
    }
    QListView::mouseReleaseEvent(event);
  }
};

class IconPreviewComboBox : public QComboBox {
public:
  explicit IconPreviewComboBox(QWidget* parent = nullptr) : QComboBox(parent) {}

  void hidePopup() override {
    if (popup_) popup_->hide();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QStyleOptionComboBox option;
    initStyleOption(&option);
    option.subControls &= ~QStyle::SC_ComboBoxArrow;
    QStylePainter painter(this);
    style()->drawComplexControl(QStyle::CC_ComboBox, &option, &painter, this);

    const QModelIndex index = model()->index(currentIndex(), 0);
    const QPixmap thumbnail = index.data(IconThumbnailRole).value<QPixmap>();
    const QRect content = contentsRect().adjusted(4, 4, -4, -4);
    if (!thumbnail.isNull()) {
      const int side = qMax(16, qMin(content.width(), content.height()));
      const QRect target(content.center().x() - side / 2, content.center().y() - side / 2, side, side);
      painter.drawPixmap(target, thumbnail);
    } else {
      painter.setPen(palette().color(QPalette::Text));
      painter.drawText(content, Qt::AlignCenter, "请选择");
    }
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      showPopup();
      event->accept();
      return;
    }
    QComboBox::mouseReleaseEvent(event);
  }

  void showPopup() override {
    if (popup_ && popup_->isVisible()) {
      hidePopup();
      return;
    }
    if (!popup_) {
      popup_ = new QWidget(this, Qt::Popup);
      popup_->setObjectName("iconPreviewPopup");
      popup_->setStyleSheet(
          "QWidget#iconPreviewPopup { background: #ffffff; border: 1px solid #e2e8f0; "
          "border-radius: 10px; }"
          "QListView { background: #ffffff; border: none; outline: 0; }");
      auto* popupLayout = new QVBoxLayout(popup_);
      popupLayout->setContentsMargins(6, 6, 6, 10);
      popupLayout->setSpacing(0);
      view()->setParent(popup_);
      popupLayout->addWidget(view());
      popupResizeFilter_ = new PopupResizeFilter(popup_, window(), this);
      qApp->installEventFilter(popupResizeFilter_);
    }

    const QRect bounds = window()->frameGeometry();
    const int width = qBound(280, bounds.width() / 2, 480);
    const int defaultHeight = qMax(160, bounds.height() / 2);
    const QPoint below = mapToGlobal(QPoint(0, height()));
    const QPoint above = mapToGlobal(QPoint(0, 0));
    int x = qBound(bounds.left() + 4, below.x(),
        qMax(bounds.left() + 4, bounds.right() - width - 4));
    int y = below.y();
    if (y + defaultHeight > bounds.bottom()) y = above.y() - defaultHeight;
    y = qBound(bounds.top() + 4, y,
        qMax(bounds.top() + 4, bounds.bottom() - defaultHeight - 4));
    popup_->setGeometry(QRect(QPoint(x, y), QSize(width, defaultHeight)));
    popup_->show();
    view()->setFocus();
  }

private:
  QWidget* popup_ = nullptr;
  PopupResizeFilter* popupResizeFilter_ = nullptr;
};

class IconPreviewDelegate : public QStyledItemDelegate {
public:
  explicit IconPreviewDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
    return QSize(48, 48);
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QStyleOptionViewItem textOption = option;
    initStyleOption(&textOption, index);
    const QPixmap thumbnail = index.data(IconThumbnailRole).value<QPixmap>();
    if (thumbnail.isNull()) {
      QStyledItemDelegate::paint(painter, textOption, index);
      return;
    }
    textOption.icon = QIcon();
    textOption.features &= ~QStyleOptionViewItem::HasDecoration;
    textOption.text.clear();
    QStyledItemDelegate::paint(painter, textOption, index);

    const int side = qMax(16, qMin(option.rect.width(), option.rect.height()) - 8);
    const QRect thumbnailRect(option.rect.center().x() - side / 2, option.rect.center().y() - side / 2, side, side);
    painter->drawPixmap(thumbnailRect, thumbnail);
  }
};

bool isImage(const QString& path) {
  const QString suffix = QFileInfo(path).suffix().toLower();
  return QStringList{"png", "jpg", "jpeg", "jfif", "jpe", "bmp", "gif", "ico"}.contains(suffix);
}

QPixmap preview(const QImage& image) {
  if (image.isNull()) return {};
  QImage scaled = image.scaled(480, 360, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  return QPixmap::fromImage(scaled);
}
}

ImageWorkspace::ImageWorkspace(QWidget* parent) : QWidget(parent) {
  setAcceptDrops(true);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 8, 10, 8);
  layout->setSpacing(10);
  auto* controlsPanel = new QFrame(this);
  controlsPanel_ = controlsPanel;
  controlsPanel->setObjectName("controlPanel");
  controlsPanel->setStyleSheet(
      "QFrame#controlPanel { background: #f8fafc; border: 1px solid #e2e8f0; "
      "border-radius: 8px; }");
  auto* controlsLayout = new QVBoxLayout(controlsPanel);
  controlsLayout->setContentsMargins(8, 8, 8, 8);
  controlsLayout->setSpacing(2);

  auto* options = new QGroupBox(this);
  auto* optionsLayout = new QVBoxLayout(options);
  optionsLayout->setContentsMargins(8, 4, 8, 4);
  optionsLayout->setSpacing(6);
  auto* optionsTitle = new QLabel("图片处理选项", options);
  optionsTitle->setFixedHeight(24);
  optionsTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  optionsTitle->setStyleSheet("font-weight:600;color:#0f172a;padding:0;margin:0;");
  optionsLayout->addWidget(optionsTitle);

  auto* fileRow = new QHBoxLayout;
  fileRow->setSpacing(6);
  auto* importIconsButton = new QPushButton("导入图标", options);
  importIconsButton->setToolTip("支持选择图标文件或递归读取图标目录（含 ICO）");
  auto* passwordLabel = new QLabel("密码文件", options);
  passwordLabel->setMinimumWidth(48);
  passwordLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  fileRow->addWidget(passwordLabel);
  passwordCombo_ = new QComboBox(options);
  passwordCombo_->setFixedWidth(150);
  fileRow->addWidget(passwordCombo_, 1);
  pixelationCheck_ = new QCheckBox("像素化", options);
  fileRow->addWidget(pixelationCheck_);
  fileRow->addStretch();
  optionsLayout->addLayout(fileRow);
  connect(importIconsButton, &QPushButton::clicked, this, [this, importIconsButton] {
    QMenu menu(this);
    QAction* filesAction = menu.addAction("选择图标文件…");
    QAction* directoryAction = menu.addAction("选择图标目录…");
    QAction* chosen = menu.exec(importIconsButton->mapToGlobal(
        QPoint(0, importIconsButton->height() + 2)));
    if (chosen == filesAction) importIcons(false);
    else if (chosen == directoryAction) importIcons(true);
  });

  auto* effectRow = new QHBoxLayout;
  effectRow->setSpacing(6);
  auto* modeLabel = new QLabel("模式", options);
  modeLabel->setMinimumWidth(30);
  modeLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  effectRow->addWidget(modeLabel);
  modeCombo_ = new QComboBox(options);
  modeCombo_->setFixedWidth(150);
  modeCombo_->addItems({"不可逆马赛克", "密钥置乱", "像素 XOR", "分块置乱", "Arnold 猫变换"});
  modeCombo_->setCurrentIndex(1);
  effectRow->addWidget(modeCombo_);
  auto* blockLabel = new QLabel("块大小", options);
  blockLabel->setMinimumWidth(42);
  blockLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  effectRow->addWidget(blockLabel);
  blockCombo_ = new QComboBox(options);
  blockCombo_->setFixedWidth(150);
  for (int size : {4, 8, 16, 24, 32, 48, 64}) blockCombo_->addItem(QString("%1×%1").arg(size));
  blockCombo_->setCurrentText("16×16");
  effectRow->addWidget(blockCombo_);
  effectRow->addStretch();
  optionsLayout->addLayout(effectRow);

  auto* overlayRow = new QHBoxLayout;
  overlayRow->setSpacing(8);
  overlayCheck_ = new QCheckBox("图标覆盖", options);
  overlayCheck_->setChecked(true);
  randomizeCheck_ = new QCheckBox("图标乱序化", options);
  useAllIconsCheck_ = new QCheckBox("使用全部图标", options);
  useAllIconsCheck_->setChecked(true);
  overlayRow->addWidget(overlayCheck_);
  overlayRow->addWidget(importIconsButton);
  overlayRow->addWidget(randomizeCheck_);
  overlayRow->addWidget(useAllIconsCheck_);
  overlayRow->addSpacing(6);
  auto* opacityLabel = new QLabel("透明度", options);
  opacityLabel->setMinimumWidth(42);
  opacityLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  overlayRow->addWidget(opacityLabel);
  opacityEdit_ = new QLineEdit("80", options);
  opacityEdit_->setMaximumWidth(50);
  overlayRow->addWidget(opacityEdit_);
  auto* iconBlockLabel = new QLabel("图标块", options);
  iconBlockLabel->setMinimumWidth(42);
  iconBlockLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  overlayRow->addWidget(iconBlockLabel);
  iconBlockCombo_ = new QComboBox(options);
  iconBlockCombo_->setFixedWidth(150);
  for (int size : {8, 16, 24, 32, 48, 64, 96, 128}) iconBlockCombo_->addItem(QString("%1×%1").arg(size));
  iconBlockCombo_->setCurrentText("32×32");
  overlayRow->addWidget(iconBlockCombo_);
  iconPreviewCombo_ = new IconPreviewComboBox(options);
  iconPreviewCombo_->setFixedSize(importIconsButton->sizeHint());
  iconPreviewCombo_->setToolTip("图标预览");
  iconPreviewCombo_->setPlaceholderText("请选择");
  iconPreviewCombo_->setEnabled(false);
  connect(useAllIconsCheck_, &QCheckBox::toggled, this, [this](bool) {
    updateIconSelectionState();
  });
  connect(overlayCheck_, &QCheckBox::toggled, this, [this](bool) {
    updateIconSelectionState();
  });
  auto* iconView = new IconPreviewListView(iconPreviewCombo_);
  iconView->setViewMode(QListView::IconMode);
  iconView->setIconSize(QSize(36, 36));
  iconView->setGridSize(QSize(56, 56));
  iconView->setSpacing(4);
  iconView->setFlow(QListView::LeftToRight);
  iconView->setResizeMode(QListView::Adjust);
  iconView->setMovement(QListView::Static);
  iconView->setWrapping(true);
  iconView->setUniformItemSizes(true);
  iconView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  iconView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  iconView->setMinimumWidth(0);
  iconView->setMinimumHeight(0);
  iconView->setStyleSheet(
    "QListView { background: #f8fafc; border: 1px solid #cbd5e1; border-radius: 8px; padding: 6px; outline: 0; }"
    "QListView::item { border-radius: 6px; }"
    "QListView::item:selected { background: #dbeafe; }");
  iconPreviewCombo_->setView(iconView);
  iconPreviewCombo_->setItemDelegate(new IconPreviewDelegate(iconPreviewCombo_));
  connect(iconPreviewCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
          this, [this](int) { iconPreviewCombo_->update(); });
  connect(iconView, &QListView::clicked, this, [this](const QModelIndex& index) {
    if (index.isValid()) {
      iconPreviewCombo_->setCurrentIndex(index.row());
      iconPreviewCombo_->hidePopup();
    }
  });
  overlayRow->insertWidget(2, iconPreviewCombo_, 1);
  overlayRow->addStretch();
  optionsLayout->addLayout(overlayRow);
  controlsLayout->addWidget(options);

  auto* actions = new QHBoxLayout;
  actions->setSpacing(6);
  encryptButton_ = new QPushButton("开始加密", this);
  decryptButton_ = new QPushButton("开始解密", this);
  saveButton_ = new QPushButton("保存输出", this);
  auto* pasteButton = new QPushButton("粘贴文件和路径", this);
  auto* clearButton = new QPushButton("清空图片", this);
  cancelButton_ = new QPushButton("停止", this);
  cancelButton_->hide();
  actions->addWidget(encryptButton_);
  actions->addWidget(decryptButton_);
  actions->addWidget(saveButton_);
  actions->addWidget(pasteButton);
  actions->addWidget(clearButton);
  actions->addWidget(cancelButton_);
  actions->addStretch();
  optionsLayout->addLayout(actions);
  connect(encryptButton_, &QPushButton::clicked, this, &ImageWorkspace::encryptImages);
  connect(decryptButton_, &QPushButton::clicked, this, &ImageWorkspace::decryptImages);
  connect(saveButton_, &QPushButton::clicked, this, &ImageWorkspace::saveOutputs);
  connect(pasteButton, &QPushButton::clicked, this, &ImageWorkspace::pastePaths);
  connect(clearButton, &QPushButton::clicked, this, &ImageWorkspace::clearImages);
  connect(cancelButton_, &QPushButton::clicked, this, [this] {
    if (savingOutputs_) {
      cancelRequested_.store(true);
      appendLog("正在停止保存…");
      return;
    }
    if (resumeAvailable_) {
      resumeAvailable_ = false;
      runTask(lastEncrypt_, true);
      if (!taskRunning_) resumeAvailable_ = true;
    } else {
      cancelRequested_.store(true);
      appendLog("正在停止…");
    }
  });

  tabs_ = new QTabWidget(this);
  tabs_->setMinimumSize(360, 240);
  auto addZoomShortcut = [this](const QKeySequence& sequence, qreal factor) {
    auto* shortcut = new QShortcut(sequence, this, nullptr, nullptr, Qt::WindowShortcut);
    connect(shortcut, &QShortcut::activated, this, [this, factor] {
      zoomCurrentAtCursor(factor);
    });
  };
  addZoomShortcut(QKeySequence("Ctrl++"), 1.25);
  addZoomShortcut(QKeySequence("Ctrl+="), 1.25);
  addZoomShortcut(QKeySequence("Ctrl+-"), 0.8);
  auto* pasteShortcut = new QShortcut(QKeySequence("Ctrl+V"), this, nullptr, nullptr,
                                      Qt::WindowShortcut);
  connect(pasteShortcut, &QShortcut::activated, this, &ImageWorkspace::pastePaths);
  log_ = new QTextEdit(this);
  log_->setReadOnly(true);
  log_->setMinimumSize(240, 80);
  log_->setStyleSheet("background:white;color:#111827;border:1px solid #e2e8f0;");

  contentSplitter_ = new QSplitter(Qt::Vertical, this);
  contentSplitter_->setObjectName("imageContentSplitter");
  contentSplitter_->setChildrenCollapsible(false);
  contentSplitter_->setHandleWidth(0);
  contentSplitter_->setStyleSheet(
      "QSplitter::handle { background: #e2e8f0; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  contentSplitter_->addWidget(tabs_);
  contentSplitter_->addWidget(log_);
  contentSplitter_->setStretchFactor(0, 3);
  contentSplitter_->setStretchFactor(1, 1);
  contentSplitter_->setSizes({420, 120});
  workspaceSplitter_ = new QSplitter(Qt::Vertical, this);
  workspaceSplitter_->setObjectName("imageWorkspaceSplitter");
  workspaceSplitter_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  workspaceSplitter_->setChildrenCollapsible(false);
  workspaceSplitter_->setHandleWidth(1);
  workspaceSplitter_->setCollapsible(0, true);
  workspaceSplitter_->setCollapsible(1, false);
  workspaceSplitter_->setStyleSheet(
      "QSplitter::handle { background: #e2e8f0; width: 1px; height: 1px; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  workspaceSplitter_->addWidget(controlsPanel);
  workspaceSplitter_->addWidget(contentSplitter_);
  collapseButton_ = new QToolButton(this);
  collapseButton_->setObjectName("collapseControlsButton");
  collapseButton_->setFixedSize(22, 18);
  collapseButton_->setCursor(Qt::PointingHandCursor);
  collapseButton_->setArrowType(Qt::UpArrow);
  collapseButton_->setToolTip("折叠或展开按钮区域");
  collapseButton_->setStyleSheet(
      "QToolButton { background: #ffffff; border: 1px solid #cbd5e1; border-radius: 4px; }"
      "QToolButton:hover { background: #cbd5e1; }");
  auto updateCollapseButtonPosition = [this] {
    const QPoint contentPosition = contentSplitter_->mapTo(this, QPoint(0, 0));
    const int buttonY = controlsCollapsed_ ? contentPosition.y() + 2
                                           : contentPosition.y() - collapseButton_->height();
    collapseButton_->move(contentPosition.x() +
                          (contentSplitter_->width() - collapseButton_->width()) / 2,
                          buttonY);
    collapseButton_->raise();
  };
  workspaceSplitter_->installEventFilter(this);
  contentSplitter_->installEventFilter(this);
  connect(workspaceSplitter_, &QSplitter::splitterMoved, this,
          [updateCollapseButtonPosition] { updateCollapseButtonPosition(); });
  QTimer::singleShot(0, this, updateCollapseButtonPosition);
  connect(collapseButton_, &QToolButton::clicked, this, [this] {
    setControlsCollapsed(!controlsCollapsed_);
  });
  workspaceSplitter_->setStretchFactor(0, 0);
  workspaceSplitter_->setStretchFactor(1, 1);
  workspaceSplitter_->setSizes({qMax(160, controlsPanel->sizeHint().height()), 400});
  layout->addWidget(workspaceSplitter_, 1);

  progressPanel_ = new QFrame(this);
  progressPanel_->setObjectName("imageProgressPanel");
  progressPanel_->setStyleSheet(
      "QFrame#imageProgressPanel { background: #f8fafc; border: 1px solid #e2e8f0; "
      "border-radius: 6px; }"
      "QLabel { color: #334155; font-size: 12px; }");
  auto* progressLayout = new QHBoxLayout(progressPanel_);
  progressLayout->setContentsMargins(10, 6, 10, 6);
  progressLayout->setSpacing(8);
  taskStateLabel_ = new QLabel(progressPanel_);
  taskStateLabel_->setMinimumWidth(72);
  taskStateLabel_->setStyleSheet("color:#2563eb;font-weight:600;");
  totalProgress_ = new QProgressBar(progressPanel_);
  totalProgress_->setRange(0, 100);
  totalProgress_->setValue(0);
  totalProgress_->setTextVisible(true);
  totalProgress_->setFixedHeight(22);
  totalProgress_->setMinimumWidth(160);
  totalProgress_->setStyleSheet(
      "QProgressBar { border: none; background: #e2e8f0; border-radius: 4px; "
      "color: #334155; font-size: 11px; text-align: center; }"
      "QProgressBar::chunk { background: #059669; border-radius: 4px; }");
  totalProgressLabel_ = new QLabel(progressPanel_);
  totalProgressLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  totalProgressLabel_->setStyleSheet("color:#64748b;");
  progressLayout->addWidget(taskStateLabel_);
  progressLayout->addWidget(totalProgress_);
  progressLayout->addWidget(totalProgressLabel_, 1);
  progressPanel_->hide();
  layout->addWidget(progressPanel_);
  for (QWidget* widget : findChildren<QWidget*>()) {
    if (widget != workspaceSplitter_ && widget != contentSplitter_)
      widget->installEventFilter(this);
  }

  QSettings settings;
  workspaceSplitter_->restoreState(settings.value("ImageWorkspace/WorkspaceSplitterV3").toByteArray());
  contentSplitter_->restoreState(settings.value("ImageWorkspace/ContentSplitterV2").toByteArray());
  setControlsCollapsed(settings.value("ImageWorkspace/ControlsCollapsed", false).toBool());
  connect(this, &ImageWorkspace::logMessage, this, &ImageWorkspace::appendLog);
  connect(this, &ImageWorkspace::taskPositionChanged, this, [this](int nextIndex) {
    nextImageIndex_ = nextIndex;
    if (!savingOutputs_) updateProgress(nextIndex, progressTotal_, "已处理");
  });
  connect(this, &ImageWorkspace::imageProgressChanged, this, [this](int index, int percent) {
    if (savingOutputs_ || progressTotal_ <= 0) return;
    const int current = qBound(1, index + 1, progressTotal_);
    const int overall = qBound(0, (index * 100 + percent) / progressTotal_, 100);
    totalProgress_->setValue(overall);
    totalProgressLabel_->setText(QString("图片 %1/%2 · 当前 %3% · 总进度 %4%")
                                    .arg(current).arg(progressTotal_).arg(percent).arg(overall));
  });
  connect(this, &ImageWorkspace::saveProgressChanged, this,
          [this](int completed, int total, const QString& currentPath) {
    updateProgress(completed, total, QFileInfo(currentPath).fileName());
  });
  connect(this, &ImageWorkspace::taskFinished, this, [this] {
    setBusy(false);
    resumeAvailable_ = cancelRequested_.load() && nextImageIndex_ < images_.size();
    cancelButton_->setVisible(resumeAvailable_);
    cancelButton_->setEnabled(resumeAvailable_);
    cancelButton_->setText("继续任务");
    if (cancelRequested_.load()) {
      finishProgress(QString("已停止 · %1/%2").arg(nextImageIndex_).arg(progressTotal_));
    } else {
      totalProgress_->setValue(100);
      finishProgress(QString("处理完成 · %1/%2").arg(progressTotal_).arg(progressTotal_));
    }
  });
  connect(this, &ImageWorkspace::saveFinished, this, [this](int completed, int total) {
    savingOutputs_ = false;
    setBusy(false);
    cancelButton_->hide();
    if (cancelRequested_.load()) {
      finishProgress(QString("保存已停止 · %1/%2").arg(completed).arg(total));
    } else if (completed == total) {
      totalProgress_->setValue(100);
      finishProgress(QString("保存完成 · %1/%2").arg(completed).arg(total));
    } else {
      finishProgress(QString("保存完成 · %1/%2 · 失败 %3")
                         .arg(completed).arg(total).arg(total - completed));
    }
  });
  refreshPasswords();
  refreshIcons();
}

ImageWorkspace::~ImageWorkspace() {
  QSettings settings;
  settings.setValue("ImageWorkspace/WorkspaceSplitterV3", workspaceSplitter_->saveState());
  settings.setValue("ImageWorkspace/ContentSplitterV2", contentSplitter_->saveState());
  settings.setValue("ImageWorkspace/ControlsCollapsed", controlsCollapsed_);
  settings.sync();
}

bool ImageWorkspace::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
    auto* dragEvent = static_cast<QDropEvent*>(event);
    if (dragEvent->mimeData()->hasUrls()) {
      dragEvent->acceptProposedAction();
      setStyleSheet("background:#eaf2ff;");
      return true;
    }
  }
  if (event->type() == QEvent::DragLeave) {
    setStyleSheet({});
  }
  if (event->type() == QEvent::Drop) {
    auto* dropEvent = static_cast<QDropEvent*>(event);
    if (dropEvent->mimeData()->hasUrls()) {
      QStringList paths;
      for (const QUrl& url : dropEvent->mimeData()->urls())
        if (url.isLocalFile()) paths.append(url.toLocalFile());
      applyPaths(paths);
      dropEvent->acceptProposedAction();
      setStyleSheet({});
      return true;
    }
  }
  if ((watched == workspaceSplitter_ || watched == contentSplitter_) &&
      (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
    const QPoint contentPosition = contentSplitter_->mapTo(this, QPoint(0, 0));
    const int buttonY = controlsCollapsed_ ? contentPosition.y() + 2
                                           : contentPosition.y() - collapseButton_->height();
    collapseButton_->move(contentPosition.x() +
                          (contentSplitter_->width() - collapseButton_->width()) / 2,
                          buttonY);
    collapseButton_->raise();
  }
  return QWidget::eventFilter(watched, event);
}

void ImageWorkspace::refreshPasswords() {
  passwordCombo_->clear();
  for (const QString& path : PasswordService::listFiles())
    passwordCombo_->addItem(QFileInfo(path).fileName(), path);
}

void ImageWorkspace::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasUrls()) {
    event->acceptProposedAction();
    setStyleSheet("background:#eaf2ff;");
  }
}

void ImageWorkspace::dragMoveEvent(QDragMoveEvent* event) {
  if (event->mimeData()->hasUrls()) {
    event->acceptProposedAction();
    setStyleSheet("background:#eaf2ff;");
  } else {
    event->ignore();
  }
}

void ImageWorkspace::dragLeaveEvent(QDragLeaveEvent* event) {
  setStyleSheet({});
  event->accept();
}

void ImageWorkspace::dropEvent(QDropEvent* event) {
  setStyleSheet({});
  QStringList paths;
  for (const QUrl& url : event->mimeData()->urls())
    if (url.isLocalFile()) paths.append(url.toLocalFile());
  applyPaths(paths);
  event->acceptProposedAction();
}

void ImageWorkspace::pastePaths() {
  const QMimeData* mimeData = QApplication::clipboard()->mimeData();
  if (!mimeData) return;
  QStringList paths;
  for (const QUrl& url : mimeData->urls())
    if (url.isLocalFile()) paths.append(url.toLocalFile());
  const QStringList textPaths = QApplication::clipboard()->text().split(
      QRegularExpression("[\\r\\n]+"), Qt::SkipEmptyParts);
  for (QString path : textPaths) {
    path = path.trimmed();
    if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
      path = path.mid(1, path.size() - 2);
    if (path.startsWith("file://", Qt::CaseInsensitive)) {
      const QUrl url(path);
      if (url.isLocalFile()) path = url.toLocalFile();
    }
    if (!path.isEmpty()) paths.append(path);
  }
  paths.removeDuplicates();
  if (paths.isEmpty()) {
    appendLog("剪贴板中没有可识别的文件或路径。");
    return;
  }
  applyPaths(paths);
}

void ImageWorkspace::applyPaths(const QStringList& paths) {
  const int before = images_.size();
  for (const QString& rawPath : paths) {
    QString path = rawPath.trimmed();
    if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
      path = path.mid(1, path.size() - 2);
    if (path.startsWith("file://", Qt::CaseInsensitive)) {
      const QUrl url(path);
      if (url.isLocalFile()) path = url.toLocalFile();
    }
    if (path.isEmpty()) continue;
    const QFileInfo info(path);
    if (!info.exists()) {
      appendLog("路径不存在: " + path);
      continue;
    }
    if (info.isDir()) {
      QDirIterator it(info.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
      while (it.hasNext()) addImage(it.next());
    } else {
      addImage(info.absoluteFilePath());
    }
  }
  const int loaded = images_.size() - before;
  if (loaded > 0)
    appendLog(QString("已加载 %1 张图片。").arg(loaded));
  else
    appendLog("未找到可加载的图片文件。");
}

void ImageWorkspace::importIcons(bool fromDirectory) {
  QStringList selected;
  if (fromDirectory) {
    const QString directory = QFileDialog::getExistingDirectory(this, "选择图标目录");
    if (directory.isEmpty()) return;
    const QStringList filters{"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.gif", "*.ico"};
    QDirIterator it(directory, filters, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      const QString path = it.next();
      if (isImage(path)) selected.append(path);
    }
    selected.removeDuplicates();
    selected.sort(Qt::CaseInsensitive);
    if (selected.isEmpty()) {
      appendLog("警告：目录中未找到支持的图标文件。");
      return;
    }
    appendLog(QString("从目录扫描到 %1 个图标文件。").arg(selected.size()));
  } else {
    selected = QFileDialog::getOpenFileNames(
        this, "导入图标", {}, "图片 (*.png *.jpg *.jpeg *.bmp *.gif *.ico)");
  }
  if (selected.isEmpty()) return;
  iconPaths_.clear();
  const QDir iconDirectory(AppPaths::iconDirectory());
  if (!QDir().mkpath(iconDirectory.absolutePath())) {
    appendLog("警告：无法创建图标目录: " + iconDirectory.absolutePath());
    return;
  }
  QStringList failures;
  for (const QString& source : selected) {
    const QFileInfo info(source);
    QString destination = iconDirectory.filePath(info.fileName());
    const QString sourcePath = QDir::cleanPath(info.absoluteFilePath());
    const QString destinationPath = QDir::cleanPath(destination);
    if (sourcePath.compare(destinationPath, Qt::CaseInsensitive) == 0) {
      iconPaths_.append(destination);
      continue;
    }
    if (QFileInfo::exists(destination)) {
      const QString baseName = info.completeBaseName();
      const QString suffix = info.suffix().isEmpty() ? QString() : "." + info.suffix();
      int index = 1;
      do {
        destination = iconDirectory.filePath(QString("%1_%2%3").arg(baseName).arg(index++).arg(suffix));
      } while (QFileInfo::exists(destination));
    }
    QFile sourceFile(source);
    if (!sourceFile.copy(destination)) {
      const QString message = QString("%1\n  目标: %2\n  原因: %3")
                                  .arg(source, destination, sourceFile.errorString());
      failures.append(message);
      appendLog("图标导入失败: " + message);
      continue;
    }
    iconPaths_.append(destination);
  }
  const int importedCount = iconPaths_.size();
  refreshIcons();
  if (importedCount > 0) {
    appendLog(QString("已导入 %1 个图标，可通过下拉框选择预览。").arg(importedCount));
  }
  if (!failures.isEmpty()) {
    appendLog(QString("警告：图标导入未完成，成功 %1 个，失败 %2 个。\n%3")
        .arg(importedCount).arg(failures.size()).arg(failures.join("\n")));
  }
}

void ImageWorkspace::refreshIcons() {
  iconPaths_.clear();
  iconPreviewCombo_->clear();
  QDir().mkpath(AppPaths::iconDirectory());
  const QStringList filters{"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.gif", "*.ico"};
  QDirIterator it(AppPaths::iconDirectory(), filters, QDir::Files);
  while (it.hasNext()) {
    const QFileInfo info(it.next());
    const QString path = info.absoluteFilePath();
    const QImage image = ImageEffects::loadImage(path);
    if (image.isNull()) continue;
    iconPaths_.append(path);
    iconPreviewCombo_->addItem(QString(), path);
    iconPreviewCombo_->setItemData(iconPreviewCombo_->count() - 1, info.fileName(), Qt::ToolTipRole);
    iconPreviewCombo_->setItemData(iconPreviewCombo_->count() - 1,
        QPixmap::fromImage(image.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation)),
        IconThumbnailRole);
  }
  updateIconSelectionState();
  iconPreviewCombo_->setCurrentIndex(-1);
}

void ImageWorkspace::updateIconSelectionState() {
  iconPreviewCombo_->setEnabled(!taskRunning_ && overlayCheck_->isChecked() &&
      !useAllIconsCheck_->isChecked() && !iconPaths_.isEmpty());
}

void ImageWorkspace::addImage(const QString& path) {
  if (!isImage(path)) return;
  for (const ImageTab& tab : images_)
    if (tab.path.compare(path, Qt::CaseInsensitive) == 0) return;
  QImage source = ImageEffects::loadImage(path);
  if (source.isNull()) {
    appendLog("加载失败: " + path);
    return;
  }
  ImageTab tab;
  tab.path = path;
  tab.source = source;
  try {
    if (auto embeddedOptions = ImageEffects::readEmbeddedOptions(path)) {
      tab.options = *embeddedOptions;
      tab.encrypted = source;
      tab.source = {};
    } else {
      QFile metaFile(path + ".encmeta.json");
      if (metaFile.exists()) {
        if (!metaFile.open(QIODevice::ReadOnly)) {
          appendLog("读取加密元数据失败: " + metaFile.errorString() + " (" + metaFile.fileName() + ")");
          tab.source = source;
        } else {
          const QByteArray metaData = metaFile.readAll();
          QJsonParseError parseError;
          const QJsonDocument document = QJsonDocument::fromJson(metaData, &parseError);
          if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            appendLog("加密元数据格式错误: " + metaFile.fileName() +
                      (parseError.errorString().isEmpty() ? QString() : " (" + parseError.errorString() + ")"));
            tab.source = source;
          } else {
            tab.options = ImageEffects::Options::fromJson(document.object());
            tab.encrypted = source;
            tab.source = {};
          }
        }
      }
    }
  } catch (const std::exception& error) {
    appendLog(QString("识别加密图片失败: %1 (%2)").arg(path, error.what()));
    tab.source = source;
    tab.encrypted = {};
  }

  auto* page = new QWidget;
  auto* split = new QSplitter(Qt::Horizontal, page);
  split->setObjectName("imagePreviewSplitter");
  split->setChildrenCollapsible(false);
  split->setHandleWidth(6);
  split->setStyleSheet(
      "QSplitter::handle { background: #e2e8f0; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  auto* leftScroll = new QScrollArea(page);
  auto* rightScroll = new QScrollArea(page);
  leftScroll->setWidgetResizable(true);
  rightScroll->setWidgetResizable(true);
  tab.left = new ZoomableImageView(page);
  tab.right = new ZoomableImageView(page);
  tab.left->setAlignment(Qt::AlignCenter);
  tab.right->setAlignment(Qt::AlignCenter);
  tab.left->setImage(source);
  leftScroll->setWidget(tab.left);
  rightScroll->setWidget(tab.right);
  tab.left->setDefaultFileName(QFileInfo(path).completeBaseName() + "_source");
  tab.right->setDefaultFileName(QFileInfo(path).completeBaseName() + "_output");
  if (!tab.encrypted.isNull())
    tab.right->setDefaultFileName(QFileInfo(path).completeBaseName() + "_decrypted");
  split->addWidget(leftScroll);
  split->addWidget(rightScroll);
  split->setStretchFactor(0, 1);
  split->setStretchFactor(1, 1);
  split->setSizes({360, 360});
  auto* pageLayout = new QVBoxLayout(page);
  pageLayout->setContentsMargins(0, 0, 0, 0);
  pageLayout->addWidget(split);
  page->installEventFilter(this);
  for (QWidget* widget : page->findChildren<QWidget*>()) widget->installEventFilter(this);
  const int index = tabs_->addTab(page, QFileInfo(path).fileName());
  images_.append(tab);
  tab.left->setSaveAsHandler(
          [this, options = tab.options, encrypted = !tab.encrypted.isNull()](
              const QImage& image, const QString& suggestedName) {
    saveImageAs(image, suggestedName, encrypted ? &options : nullptr);
  });
  tab.right->setSaveAsHandler(
          [this, options = tab.options, encrypted = !tab.encrypted.isNull()](
              const QImage& image, const QString& suggestedName) {
    saveImageAs(image, suggestedName, encrypted ? &options : nullptr);
  });
  tabs_->setCurrentIndex(index);
  appendLog(tab.encrypted.isNull() ? "已加载: " + path
                                  : "已加载加密图片及元数据，可直接选择密码文件解密: " + path);
}

void ImageWorkspace::zoomCurrentAtCursor(qreal factor) {
  const int index = tabs_->currentIndex();
  if (index < 0 || index >= images_.size()) return;
  const ImageTab& tab = images_.at(index);
  const QPoint cursorPosition = QCursor::pos();
  if (tab.left->rect().contains(tab.left->mapFromGlobal(cursorPosition))) {
    tab.left->zoomAtCursor(factor);
  } else if (tab.right->rect().contains(tab.right->mapFromGlobal(cursorPosition))) {
    tab.right->zoomAtCursor(factor);
  }
}

QString ImageWorkspace::selectedPassword() const {
  QString path = passwordCombo_->currentData().toString();
  if (path.isEmpty()) throw std::runtime_error("请选择密码文件。");
  return PasswordService::load(path);
}

void ImageWorkspace::appendLog(const QString& message) {
  log_->append(message);
  Logger::write(message);
  Logger::writeInternal("[UI] " + message);
}

void ImageWorkspace::setControlsCollapsed(bool collapsed) {
  if (controlsCollapsed_ == collapsed) return;
  if (collapsed) {
    expandedSplitterSizes_ = workspaceSplitter_->sizes();
  }
  controlsCollapsed_ = collapsed;
  controlsPanel_->setVisible(!collapsed);
  collapseButton_->setArrowType(collapsed ? Qt::DownArrow : Qt::UpArrow);
  if (!collapsed && !expandedSplitterSizes_.isEmpty()) {
    workspaceSplitter_->setSizes(expandedSplitterSizes_);
  }
  QTimer::singleShot(0, this, [this] {
    const QPoint contentPosition = contentSplitter_->mapTo(this, QPoint(0, 0));
    const int buttonY = controlsCollapsed_ ? contentPosition.y() + 2
                                           : contentPosition.y() - collapseButton_->height();
    collapseButton_->move(contentPosition.x() +
                          (contentSplitter_->width() - collapseButton_->width()) / 2,
                          buttonY);
    collapseButton_->raise();
  });
}

void ImageWorkspace::setBusy(bool busy) {
  taskRunning_ = busy;
  encryptButton_->setEnabled(!busy);
  decryptButton_->setEnabled(!busy);
  saveButton_->setEnabled(!busy);
  cancelButton_->setVisible(busy);
  cancelButton_->setEnabled(busy);
  if (busy) {
    cancelButton_->setText("停止");
  }
  passwordCombo_->setEnabled(!busy);
  modeCombo_->setEnabled(!busy);
  updateIconSelectionState();
}

void ImageWorkspace::beginProgress(const QString& title, int total) {
  progressTotal_ = total;
  taskStateLabel_->setText(title);
  totalProgress_->setValue(0);
  totalProgressLabel_->setText(QString("0/%1").arg(total));
  progressPanel_->show();
}

void ImageWorkspace::updateProgress(int completed, int total, const QString& detail) {
  if (total <= 0) return;
  const int displayCompleted = qBound(0, completed, total);
  const int percent = displayCompleted * 100 / total;
  totalProgress_->setValue(percent);
  totalProgressLabel_->setText(QString("%1 · %2/%3（%4%）")
                                  .arg(detail, displayCompleted).arg(total).arg(percent));
}

void ImageWorkspace::finishProgress(const QString& message) {
  totalProgressLabel_->setText(message);
  QTimer::singleShot(1500, this, [this] {
    if (!taskRunning_ && !savingOutputs_) progressPanel_->hide();
  });
}

void ImageWorkspace::encryptImages() { runTask(true); }
void ImageWorkspace::decryptImages() { runTask(false); }

void ImageWorkspace::requestStop() {
  cancelRequested_.store(true);
}

void ImageWorkspace::runTask(bool encrypt, bool resume) {
  if (taskRunning_ || savingOutputs_) return;
  if (images_.isEmpty()) {
    appendLog("警告：请先选择图片。");
    return;
  }
  QString password;
  try { password = selectedPassword(); }
  catch (const std::exception& error) { appendLog(QString("警告：%1").arg(error.what())); return; }
  const bool overlay = overlayCheck_->isChecked();
  const bool randomize = randomizeCheck_->isChecked();
  const int opacity = opacityEdit_->text().toInt();
  const int iconBlock = iconBlockCombo_->currentText().split(QChar(0x00D7)).first().toInt();
  const int mode = modeCombo_->currentIndex();
  const int blockSize = blockCombo_->currentText().split(QChar(0x00D7)).first().toInt();
  const bool pixelation = pixelationCheck_->isChecked();
  QStringList icons;
  if (encrypt && overlay) {
    if (useAllIconsCheck_->isChecked()) {
      icons = iconPaths_;
    } else {
      const QString selectedIcon = iconPreviewCombo_->currentData().toString();
      if (!selectedIcon.isEmpty()) icons.append(selectedIcon);
    }
    if (icons.isEmpty()) {
      appendLog(useAllIconsCheck_->isChecked()
          ? "警告：请先导入需要使用的图标。"
          : "警告：请在图标预览中选择一个遮挡图标。");
      return;
    }
  }
  const QList<ImageTab> inputs = images_;
  const int startIndex = resume ? qBound(0, nextImageIndex_, inputs.size()) : 0;
  if (!resume) {
    lastEncrypt_ = encrypt;
    nextImageIndex_ = 0;
  }
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  beginProgress(encrypt ? "正在加密" : "正在解密", inputs.size());
  appendLog(resume ? QString("继续任务：从第 %1/%2 张图片开始").arg(startIndex + 1).arg(inputs.size())
                   : encrypt ? "开始加密…" : "开始解密…");
  struct Result {
    int index = -1;
    ImageEffects::Options options;
    QImage encrypted;
    QImage decrypted;
  };
  QThreadPool::globalInstance()->start([this, encrypt, inputs, startIndex, mode, blockSize, pixelation,
                                        overlay, randomize, opacity, iconBlock, icons, password] {
    int completed = 0;
    QList<Result> results;
    for (int index = startIndex; index < inputs.size(); ++index) {
      const ImageTab& tab = inputs.at(index);
      if (cancelRequested_.load()) { emit logMessage("任务已停止。"); break; }
      try {
        Result result;
        result.index = index;
        result.options = tab.options;
        auto reportImageProgress = [this, index](int percent) {
          emit imageProgressChanged(index, percent);
        };
        if (encrypt) {
          result.options.mode = static_cast<ImageEffects::Mode>(mode);
          result.options.blockSize = blockSize;
          result.options.pixelationEnabled = pixelation;
          result.options.iconOverlayEnabled = overlay;
          result.options.iconRandomize = randomize;
          result.options.overlayOpacityPercent = opacity;
          result.options.iconOverlayBlockSizeHint = iconBlock;
          result.options.salt = CryptoUtils::randomBytes(16);
          result.encrypted = ImageEffects::applyPixelEffect(tab.source, result.options, password, true,
              [&reportImageProgress](int percent) {
            reportImageProgress(percent * 40 / 100);
          });
          if (overlay) {
            ImageEffects::applyIconOverlay(result.encrypted, result.options, icons, password, tab.source,
                [&reportImageProgress](int percent) {
              reportImageProgress(40 + percent * 60 / 100);
            });
          } else {
            reportImageProgress(100);
          }
        } else {
          if (tab.encrypted.isNull()) {
            emit logMessage("跳过(未识别到加密标记或 .encmeta.json 元数据): " + tab.path);
            emit taskPositionChanged(index + 1);
            continue;
          }
          result.decrypted = ImageEffects::decryptPipeline(
              tab.encrypted, tab.options, password, reportImageProgress);
        }
        results.append(result);
        ++completed;
        emit taskPositionChanged(index + 1);
      } catch (const std::exception& error) {
        emit logMessage(QString("失败: %1 (%2)").arg(tab.path, error.what()));
        emit taskPositionChanged(index + 1);
      }
    }
    QMetaObject::invokeMethod(this, [this, results] {
      for (const Result& result : results) {
        if (result.index < 0 || result.index >= images_.size()) continue;
        images_[result.index].options = result.options;
        if (!result.encrypted.isNull())
          images_[result.index].encrypted = result.encrypted;
        images_[result.index].decrypted = result.decrypted;
        refreshPreview(images_[result.index]);
      }
    }, Qt::QueuedConnection);
    emit logMessage(QString("处理完成：%1/%2").arg(completed).arg(inputs.size()));
    emit taskFinished();
  });
}

void ImageWorkspace::refreshPreview(ImageTab& tab) {
  if (tab.left) tab.left->setImage(tab.source.isNull() ? tab.encrypted : tab.source);
  if (tab.right) tab.right->setImage(!tab.decrypted.isNull() ? tab.decrypted : tab.encrypted);
  const bool leftEncrypted = !tab.encrypted.isNull() && tab.source.isNull();
  const bool rightEncrypted = !tab.encrypted.isNull() && tab.decrypted.isNull();
  tab.left->setSaveAsHandler(
      [this, options = tab.options, encrypted = leftEncrypted](
          const QImage& image, const QString& suggestedName) {
    saveImageAs(image, suggestedName, encrypted ? &options : nullptr);
  });
  tab.right->setSaveAsHandler(
      [this, options = tab.options, encrypted = rightEncrypted](
          const QImage& image, const QString& suggestedName) {
    saveImageAs(image, suggestedName, encrypted ? &options : nullptr);
  });
}

void ImageWorkspace::saveOutputs() {
  if (taskRunning_ || savingOutputs_ || images_.isEmpty()) return;
  struct SaveJob {
    QString output;
    QImage image;
    ImageEffects::Options options;
    bool encrypted = false;
  };
  QList<SaveJob> jobs;
  for (const ImageTab& tab : images_) {
    const QImage& image = tab.decrypted.isNull() ? tab.encrypted : tab.decrypted;
    if (image.isNull()) continue;
    QFileInfo info(tab.path);
    QString output = info.absolutePath() + "/output/" + info.completeBaseName() +
                     (tab.decrypted.isNull() ? "_encrypted.png" : "_decrypted.png");
    QDir().mkpath(info.absolutePath() + "/output");
    jobs.append({output, image, tab.options, tab.decrypted.isNull()});
  }
  if (jobs.isEmpty()) {
    appendLog("警告：没有可保存的图片输出。");
    return;
  }
  savingOutputs_ = true;
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  beginProgress("正在保存输出", jobs.size());
  appendLog(QString("开始保存输出：共 %1 张图片。").arg(jobs.size()));
  QThreadPool::globalInstance()->start([this, jobs] {
    int completed = 0;
    for (int index = 0; index < jobs.size(); ++index) {
      if (cancelRequested_.load()) break;
      const SaveJob& job = jobs.at(index);
      const bool saved = job.encrypted
          ? ImageEffects::savePng(job.image, job.output, job.options)
          : ImageEffects::savePng(job.image, job.output);
      if (saved) {
        ++completed;
        emit logMessage("已保存: " + job.output);
      } else {
        emit logMessage("保存失败: " + job.output);
      }
      emit saveProgressChanged(index + 1, jobs.size(), job.output);
    }
    emit saveFinished(completed, jobs.size());
  });
}

void ImageWorkspace::saveImageAs(const QImage& image, const QString& suggestedName,
                                 const ImageEffects::Options* options) {
  const QString output = QFileDialog::getSaveFileName(this, "另存为", suggestedName,
      "PNG 图片 (*.png)");
  if (output.isEmpty()) return;
  const bool saved = options ? ImageEffects::savePng(image, output, *options)
                             : ImageEffects::savePng(image, output);
  if (!saved) {
    appendLog("保存失败: " + output);
    return;
  }
  appendLog("已保存: " + output);
}

void ImageWorkspace::clearImages() {
  tabs_->clear();
  images_.clear();
}
