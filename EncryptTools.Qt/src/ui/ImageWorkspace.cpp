#include "ImageWorkspace.h"
#include "CollapseButtonIcon.h"
#include "WorkspaceComboBoxStyle.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QSettings>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListView>
#include <QModelIndex>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QProgressBar>
#include <QPaintEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSlider>
#include <QSplitter>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEventLoop>
#include <QEnterEvent>
#include <QMimeData>
#include <QRegularExpression>
#include <QUrl>
#include <QThreadPool>
#include <QUuid>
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
    setMouseTracking(true);
    zoomInCursor_ = makeZoomCursor(false);
    zoomOutCursor_ = makeZoomCursor(true);
    zoomLabel_ = new QLabel(this);
    zoomLabel_->setStyleSheet(
        "QLabel { background: rgba(15,23,42,180); color:white; border-radius:4px; "
        "padding:2px 6px; font-size:11px; }");
    zoomLabel_->setAlignment(Qt::AlignCenter);
    zoomLabel_->hide();
    zoomLabelTimer_ = new QTimer(this);
    zoomLabelTimer_->setSingleShot(true);
    connect(zoomLabelTimer_, &QTimer::timeout, this, [this] { zoomLabel_->hide(); });
  }

  void setImage(const QImage& image) {
    image_ = image;
    fitToView_ = !viewportSize_.isValid();
    scale_ = 1.0;
    baseScale_ = 1.0;
    initialScale_ = 0.0;
    if (!image_.isNull() && viewportSize_.isValid()) {
      scale_ = fitScale();
      baseScale_ = scale_;
      initialScale_ = scale_;
    }
    updateWidgetSize();
  }

  void updateImage(const QImage& image) {
    const QSize previousSize = image_.size();
    const qreal previousScale = effectiveScale();
    const qreal previousBaseScale = baseScale_;
    const qreal previousInitialScale = initialScale_;
    image_ = image;
    if (!image_.isNull() && previousSize.isEmpty() && baseScale_ <= 0) {
      scale_ = fitScale();
      baseScale_ = scale_;
      initialScale_ = scale_;
      fitToView_ = false;
    }
    if (!image_.isNull() && !previousSize.isEmpty() && previousSize != image_.size()) {
      scale_ = clampedScale(previousScale * previousSize.width() / image_.width());
      if (previousBaseScale > 0)
        baseScale_ = previousBaseScale * previousSize.width() / image_.width();
      if (previousInitialScale > 0)
        initialScale_ = previousInitialScale * previousSize.width() / image_.width();
      fitToView_ = false;
    }
    updateWidgetSize();
  }

  void resetView(qreal resetScale = -1.0) {
    if (image_.isNull()) return;
    scale_ = resetScale > 0.0 ? resetScale : fitScale();
    baseScale_ = scale_;
    initialScale_ = scale_;
    fitToView_ = false;
    updateWidgetSize();
    centerView();
    showZoomLabel();
  }

  qreal initialScale() const { return initialScale_ > 0 ? initialScale_ : fitScale(); }
  bool hasImage() const { return !image_.isNull(); }
  qreal viewFitScale() const { return fitScale(); }

  void setResetViewHandler(std::function<void()> handler) {
    resetViewHandler_ = std::move(handler);
  }

  void zoomBy(qreal factor, const QPointF& anchor = QPointF(-1.0, -1.0)) {
    if (image_.isNull()) return;
    const qreal oldScale = effectiveScale();
    const QPointF viewportAnchor = anchor.x() < 0.0 || anchor.y() < 0.0
        ? QPointF(width() / 2.0, height() / 2.0) : anchor;
    const QPointF oldTopLeft = imageTopLeft(scaledImageSize(oldScale));
    const QPointF imagePoint = (viewportAnchor - oldTopLeft) / oldScale;
    scale_ = clampedScale(oldScale * factor);
    fitToView_ = false;
    updateWidgetSize();
    if (QScrollArea* area = scrollArea()) {
      const QPointF newTopLeft = imageTopLeft(scaledImageSize(scale_));
      const qreal scrollX = newTopLeft.x() - viewportAnchor.x() + imagePoint.x() * scale_;
      const qreal scrollY = newTopLeft.y() - viewportAnchor.y() + imagePoint.y() * scale_;
      area->horizontalScrollBar()->setValue(qRound(scrollX));
      area->verticalScrollBar()->setValue(qRound(scrollY));
    }
    showZoomLabel();
  }

  void zoomAtCursor(qreal factor) {
    const QPoint cursorPosition = mapFromGlobal(QCursor::pos());
    const QPointF anchor = rect().contains(cursorPosition)
        ? QPointF(cursorPosition)
        : QPointF(rect().center());
    zoomBy(factor, anchor);
  }

  void setDefaultFileName(const QString& fileName) { defaultFileName_ = fileName; }
  void setSavedPath(const QString& path) {
    savedPath_ = path;
  }
  void setSaveAsHandler(std::function<void(const QImage&, const QString&)> handler) {
    saveAsHandler_ = std::move(handler);
  }

  void setViewportSize(const QSize& size) {
    if (size.width() <= 0 || size.height() <= 0) return;
    if (viewportSize_ == size) return;
    viewportSize_ = size;
    if (fitToView_ && !image_.isNull()) {
      scale_ = fitScale();
      baseScale_ = scale_;
      initialScale_ = scale_;
      fitToView_ = false;
    }
    updateWidgetSize();
    if (zoomLabel_->isVisible()) showZoomLabel();
  }

protected:
  void resizeEvent(QResizeEvent*) override {
    if (zoomLabel_->parentWidget() == this)
      zoomLabel_->move(width() - zoomLabel_->width() - 8, 8);
  }

  void enterEvent(QEnterEvent*) override {
    setFocus(Qt::MouseFocusReason);
    if (imageRect().contains(mapFromGlobal(QCursor::pos()))) updateZoomCursor();
    else setCursor(Qt::ArrowCursor);
  }

  void leaveEvent(QEvent*) override {
    setCursor(Qt::ArrowCursor);
  }

  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Alt) {
      altPressed_ = true;
      updateZoomCursor();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Space) {
      spacePressed_ = true;
      updateZoomCursor();
      event->accept();
      return;
    }
    QLabel::keyPressEvent(event);
  }

  void keyReleaseEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Alt) {
      altPressed_ = false;
      updateZoomCursor();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Space) {
      spacePressed_ = false;
      updateZoomCursor();
      event->accept();
      return;
    }
    QLabel::keyReleaseEvent(event);
  }

  void mouseDoubleClickEvent(QMouseEvent* event) override {
    QLabel::mouseDoubleClickEvent(event);
  }

  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && !image_.isNull() && !spacePressed_ &&
        imageRect().contains(event->position().toPoint())) {
      const bool zoomOut = altPressed_ || (QApplication::queryKeyboardModifiers() & Qt::AltModifier);
      zoomBy(zoomOut ? 1.0 / 1.25 : 1.25, event->position());
      event->accept();
      return;
    }
    if (event->button() == Qt::LeftButton && spacePressed_ && !image_.isNull() &&
        imageRect().contains(event->position().toPoint())) {
      dragging_ = true;
      lastDragPosition_ = event->globalPosition().toPoint();
      setCursor(Qt::ClosedHandCursor);
      event->accept();
      return;
    }
    QLabel::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (!dragging_) {
      if (imageRect().contains(event->position().toPoint())) updateZoomCursor();
      else setCursor(Qt::ArrowCursor);
    }
    if (dragging_) {
      const QPoint current = event->globalPosition().toPoint();
      const QPoint delta = current - lastDragPosition_;
      lastDragPosition_ = current;
      if (QScrollArea* area = scrollArea()) {
        area->horizontalScrollBar()->setValue(area->horizontalScrollBar()->value() - delta.x());
        area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() - delta.y());
      }
      update();
      event->accept();
      return;
    }
    QLabel::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (dragging_ && event->button() == Qt::LeftButton) {
      dragging_ = false;
      updateZoomCursor();
      event->accept();
      return;
    }
    QLabel::mouseReleaseEvent(event);
  }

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
    const bool zoomModifier = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier);
    if (zoomModifier) {
      zoomBy(event->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12, event->position());
      event->accept();
      return;
    }
    QLabel::wheelEvent(event);
  }

  void contextMenuEvent(QContextMenuEvent* event) override {
    if (image_.isNull()) return;
    QMenu menu(this);
    QAction* resetViewAction = menu.addAction("恢复原始比例");
    connect(resetViewAction, &QAction::triggered, this, [this] {
      if (resetViewHandler_) resetViewHandler_();
      else resetView();
    });
    QAction* saveAs = menu.addAction("另存为");
    connect(saveAs, &QAction::triggered, this, [this, event] {
      if (saveAsHandler_)
        saveAsHandler_(image_, QFileInfo(defaultFileName_).completeBaseName() + ".png");
    });
    if (!savedPath_.isEmpty()) {
      QAction* openDirectory = menu.addAction("打开目录");
      connect(openDirectory, &QAction::triggered, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(savedPath_).absolutePath()));
      });
    }
    menu.exec(event->globalPos());
  }

private:
  static QCursor makeZoomCursor(bool zoomOut) {
    QPixmap pixmap = QIcon(zoomOut ? ":/icons/ico/controls/zoom-out.ico" : ":/icons/ico/controls/zoom-in.ico")
                         .pixmap(32, 32);
    if (pixmap.isNull()) {
      pixmap = QPixmap(32, 32);
      pixmap.fill(Qt::transparent);
      QPainter painter(&pixmap);
      painter.setRenderHint(QPainter::Antialiasing);
      painter.setPen(QPen(QColor("#1d4ed8"), 3));
      painter.setBrush(QColor(255, 255, 255, 220));
      painter.drawEllipse(QRect(4, 4, 18, 18));
      painter.setPen(QPen(QColor("#1d4ed8"), 4));
      painter.drawLine(QPoint(20, 20), QPoint(29, 29));
      painter.setPen(QPen(QColor("#1d4ed8"), 3));
      painter.drawLine(QPoint(10, 13), QPoint(22, 13));
      if (!zoomOut) painter.drawLine(QPoint(16, 7), QPoint(16, 19));
    }
    return QCursor(pixmap.scaled(24, 24, Qt::KeepAspectRatio, Qt::SmoothTransformation), 12, 12);
  }

  void updateZoomCursor() {
    if (dragging_ || image_.isNull()) return;
    if (spacePressed_) setCursor(Qt::OpenHandCursor);
    else if (altPressed_) setCursor(zoomOutCursor_);
    else setCursor(zoomInCursor_);
  }

  QScrollArea* scrollArea() const {
    for (QWidget* widget = parentWidget(); widget; widget = widget->parentWidget()) {
      if (auto* area = qobject_cast<QScrollArea*>(widget)) return area;
    }
    return nullptr;
  }

  qreal fitScale() const {
    QSize viewport = viewportSize_;
    if (QScrollArea* area = scrollArea()) {
      const QSize current = area->viewport()->size();
      if (current.width() > 0 && current.height() > 0) viewport = current;
    }
    if (viewport.width() <= 0 || viewport.height() <= 0) viewport = size();
    const qreal scale = qMin(static_cast<qreal>(viewport.width()) / image_.width(),
                             static_cast<qreal>(viewport.height()) / image_.height());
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
    return centered;
  }

  QRect imageRect() const {
    if (image_.isNull()) return {};
    const QSize scaledSize = scaledImageSize(effectiveScale());
    return QRect(imageTopLeft(scaledSize).toPoint(), scaledSize);
  }

  void centerView() {
    if (QScrollArea* area = scrollArea()) {
      area->horizontalScrollBar()->setValue(area->horizontalScrollBar()->maximum() / 2);
      area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum() / 2);
    }
  }

  void showZoomLabel() {
    if (image_.isNull() || baseScale_ <= 0) return;
    const int percent = qRound(scale_ / baseScale_ * 100);
    zoomLabel_->setText(QString("%1%").arg(percent));
    zoomLabel_->adjustSize();
    if (QScrollArea* area = scrollArea()) {
      QWidget* viewport = area->viewport();
      if (zoomLabel_->parentWidget() != viewport) zoomLabel_->setParent(viewport);
      zoomLabel_->move(viewport->width() - zoomLabel_->width() - 8, 8);
    } else {
      zoomLabel_->move(width() - zoomLabel_->width() - 8, 8);
    }
    zoomLabel_->show();
    zoomLabel_->raise();
    zoomLabelTimer_->start(1500);
  }

  void updateWidgetSize() {
    QSize target = viewportSize_.isValid() ? viewportSize_ : size();
    if (!image_.isNull()) target = target.expandedTo(scaledImageSize(effectiveScale()));
    if (size() != target) resize(target);
    update();
  }

  qreal clampedScale(qreal scale) const {
    const qreal base = initialScale_ > 0 ? initialScale_ : fitScale();
    return qBound(qMax(0.01, base * 0.25), scale, qMax(base * 8.0, 1.0));
  }

  QImage image_;
  QString defaultFileName_;
  QString savedPath_;
  QCursor zoomInCursor_;
  QCursor zoomOutCursor_;
  QLabel* zoomLabel_ = nullptr;
  QTimer* zoomLabelTimer_ = nullptr;
  bool altPressed_ = false;
  bool dragging_ = false;
  bool spacePressed_ = false;
  QPoint lastDragPosition_;
  std::function<void(const QImage&, const QString&)> saveAsHandler_;
  std::function<void()> resetViewHandler_;
  qreal scale_ = 1.0;
  qreal baseScale_ = 0.0;
  qreal initialScale_ = 0.0;
  bool fitToView_ = true;
  QSize viewportSize_;
};

class ImageScrollArea : public QScrollArea {
public:
  explicit ImageScrollArea(QWidget* parent = nullptr) : QScrollArea(parent) {
    setWidgetResizable(false);
    setFrameShape(QFrame::NoFrame);
  }

  void setImageView(ZoomableImageView* view) { view_ = view; }

protected:
  void resizeEvent(QResizeEvent* event) override {
    QScrollArea::resizeEvent(event);
    if (view_) view_->setViewportSize(viewport()->size());
  }

private:
  ZoomableImageView* view_ = nullptr;
};

namespace {
constexpr int IconThumbnailRole = Qt::UserRole + 1;
constexpr int IconPreviewWidth = 75;
constexpr int IconPreviewPopupWidth = 300;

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
    const QRect content = rect();
    if (!thumbnail.isNull()) {
      painter.drawPixmap(content, thumbnail);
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
    const int width = qMin(IconPreviewPopupWidth, qMax(1, bounds.width() - 8));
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

bool copyFileFast(const QString& source, const QString& destination) {
  QFile input(source);
  if (!input.open(QIODevice::ReadOnly)) return false;
  QSaveFile output(destination);
  if (!output.open(QIODevice::WriteOnly)) return false;
  QByteArray buffer(1024 * 1024, '\0');
  while (!input.atEnd()) {
    const qint64 count = input.read(buffer.data(), buffer.size());
    if (count <= 0) return false;
    if (output.write(buffer.constData(), count) != count) return false;
  }
  return output.commit();
}

}

ImageWorkspace::ImageWorkspace(QWidget* parent) : QWidget(parent) {
  setAcceptDrops(true);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto* controlsPanel = new QFrame(this);
  controlsPanel_ = controlsPanel;
  controlsPanel->setObjectName("controlPanel");
  controlsPanel->setStyleSheet(
      "QFrame#controlPanel { background: #f8fafc; border: none; "
      "border-bottom: 1px solid #e2e8f0; }");
  auto* controlsLayout = new QVBoxLayout(controlsPanel);
  controlsLayout->setContentsMargins(8, 8, 8, 2);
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
  importIconsButton_ = new QPushButton("导入图标", options);
  importIconsButton_->setToolTip("支持选择图标文件或递归读取图标目录（含 ICO）");
  auto* importButton = new QPushButton("导入图片", options);
  importButton->setToolTip("选择一张或多张图片导入工作区");
  fileRow->addWidget(importButton);
  auto* passwordLabel = new QLabel("密码文件", options);
  passwordLabel->setMinimumWidth(48);
  passwordLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  fileRow->addWidget(passwordLabel);
  passwordCombo_ = new QComboBox(options);
  WorkspaceComboBoxStyle::apply(passwordCombo_);
  passwordCombo_->setFixedWidth(150);
  fileRow->addWidget(passwordCombo_, 1);
  fileRow->addStretch();
  optionsLayout->addLayout(fileRow);
  connect(importButton, &QPushButton::clicked, this, &ImageWorkspace::importFiles);
  connect(importIconsButton_, &QPushButton::clicked, this, [this] {
    QMenu menu(this);
    QAction* filesAction = menu.addAction("选择图标文件…");
    QAction* directoryAction = menu.addAction("选择图标目录…");
    QAction* chosen = menu.exec(importIconsButton_->mapToGlobal(
        QPoint(0, importIconsButton_->height() + 2)));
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
  WorkspaceComboBoxStyle::apply(modeCombo_);
  modeCombo_->setFixedWidth(150);
  modeCombo_->addItem("图标覆盖", static_cast<int>(ImageEffects::Mode::IconOverlay));
  modeCombo_->addItem("不可逆马赛克", static_cast<int>(ImageEffects::Mode::Mosaic));
  modeCombo_->addItem("密钥置乱", static_cast<int>(ImageEffects::Mode::Permutation));
  modeCombo_->addItem("像素 XOR", static_cast<int>(ImageEffects::Mode::XorStream));
  modeCombo_->addItem("分块置乱", static_cast<int>(ImageEffects::Mode::BlockShuffle));
  modeCombo_->addItem("Arnold 猫变换", static_cast<int>(ImageEffects::Mode::ArnoldCat));
  modeCombo_->setCurrentIndex(0);
  effectRow->addWidget(modeCombo_);
  auto* blockLabel = new QLabel("块大小", options);
  blockLabel->setMinimumWidth(42);
  blockLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  effectRow->addWidget(blockLabel);
  blockCombo_ = new QComboBox(options);
  WorkspaceComboBoxStyle::apply(blockCombo_);
  blockCombo_->setFixedWidth(150);
  for (int size = 8; size <= 256; size += 4)
    blockCombo_->addItem(QString("%1×%1").arg(size));
  blockCombo_->setCurrentText("16×16");
  effectRow->addWidget(blockCombo_);
  effectRow->addStretch();
  optionsLayout->addLayout(effectRow);

  auto* overlayRow = new QHBoxLayout;
  overlayRow->setSpacing(8);
  randomizeCheck_ = new QCheckBox("图标乱序化", options);
  randomizeCheck_->setChecked(true);
  useAllIconsCheck_ = new QCheckBox("使用全部图标", options);
  useAllIconsCheck_->setChecked(true);
  overlayRow->addWidget(importIconsButton_);
  overlayRow->addWidget(randomizeCheck_);
  overlayRow->addWidget(useAllIconsCheck_);
  overlayRow->addSpacing(6);
  opacityLabel_ = new QLabel("透明度", options);
  opacityLabel_->setMinimumWidth(42);
  opacityLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  overlayRow->addWidget(opacityLabel_);
  opacitySlider_ = new QSlider(Qt::Horizontal, options);
  opacitySlider_->setRange(0, 100);
  opacitySlider_->setValue(80);
  opacitySlider_->setFixedWidth(70);
  opacitySlider_->setToolTip("拖动调整图标覆盖透明度");
  overlayRow->addWidget(opacitySlider_);
  opacityValueLabel_ = new QLabel("80%", options);
  opacityValueLabel_->setMinimumWidth(36);
  opacityValueLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  overlayRow->addWidget(opacityValueLabel_);
  connect(opacitySlider_, &QSlider::valueChanged, this, [this](int value) {
    opacityValueLabel_->setText(QString("%1%").arg(value));
  });
  iconPreviewCombo_ = new IconPreviewComboBox(options);
  iconPreviewCombo_->setObjectName("iconPreviewComboBox");
  iconPreviewCombo_->setFixedSize(IconPreviewWidth, importIconsButton_->sizeHint().height());
  iconPreviewCombo_->setToolTip("图标预览");
  iconPreviewCombo_->setPlaceholderText("请选择");
  iconPreviewCombo_->setEnabled(false);
  connect(useAllIconsCheck_, &QCheckBox::toggled, this, [this](bool) {
    updateIconSelectionState();
  });
  connect(modeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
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
  iconView->setFrameShape(QFrame::NoFrame);
  iconView->setStyleSheet(
      "QListView { background: #f8fafc; border: 1px solid #cbd5e1; border-radius: 8px; padding: 6px; outline: 0; }"
      "QListView::item { border-radius: 6px; }"
      "QListView::item:selected { background: #dbeafe; }");
  iconPreviewCombo_->setView(iconView);
  WorkspaceComboBoxStyle::apply(iconPreviewCombo_);
  iconPreviewCombo_->setStyleSheet(
      "QComboBox#iconPreviewComboBox { border: none; padding: 0px; background: #f8fafc; }");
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
  pasteButton->setToolTip("粘贴图片、目录或路径，也可按 Ctrl+V");
  auto* clearButton = new QPushButton("清空工作区", this);
  cancelButton_ = new QPushButton(this);
  cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
  cancelButton_->setIconSize(QSize(cancelButton_->fontMetrics().height(),
                                   cancelButton_->fontMetrics().height()));
  cancelButton_->setToolTip("暂停");
  cancelButton_->setFixedWidth(32);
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
      cancelButton_->setEnabled(false);
      taskStateLabel_->setText("正在暂停");
      appendLog("正在暂停保存…");
      return;
    }
    if (resumeAvailable_) {
      resumeAvailable_ = false;
      runTask(lastEncrypt_, true);
      if (!taskRunning_) resumeAvailable_ = true;
    } else {
      cancelRequested_.store(true);
      cancelButton_->setEnabled(false);
      taskStateLabel_->setText("正在暂停");
      totalProgressLabel_->setText("正在暂停，保留当前进度…");
      appendLog("正在暂停当前任务…");
    }
  });

  tabs_ = new QTabWidget(this);
  tabs_->setTabsClosable(true);
  tabs_->setMovable(true);
  tabs_->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tabs_, &QTabWidget::tabCloseRequested, this, &ImageWorkspace::closeImageTab);
  connect(tabs_->tabBar(), &QTabBar::tabMoved, this, [this](int from, int to) {
    if (from >= 0 && from < images_.size() && to >= 0 && to < images_.size() && from != to)
      images_.move(from, to);
  });
  connect(tabs_->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
    const int index = tabs_->tabBar()->tabAt(position);
    if (index < 0) return;
    QMenu menu(this);
    QAction* close = menu.addAction("关闭");
    QAction* closeOthers = menu.addAction("关闭其他");
    QAction* closeAll = menu.addAction("关闭全部");
    const bool canClose = !taskRunning_ && !savingOutputs_;
    close->setEnabled(canClose);
    closeOthers->setEnabled(canClose);
    closeAll->setEnabled(canClose);
    QAction* chosen = menu.exec(tabs_->tabBar()->mapToGlobal(position));
    if (chosen == close) closeImageTab(index);
    else if (chosen == closeOthers) closeOtherImageTabs(index);
    else if (chosen == closeAll) closeAllImageTabs();
  });
  tabs_->setMinimumSize(360, 240);
  tabs_->setStyleSheet(
      "QTabWidget { border: none; }"
      "QTabWidget::pane { border: none; }");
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
  encryptShortcut_ = new QShortcut(this);
  decryptShortcut_ = new QShortcut(this);
  importShortcut_ = new QShortcut(this);
  clearShortcut_ = new QShortcut(this);
  toggleControlsShortcut_ = new QShortcut(this);
  pauseShortcut_ = new QShortcut(this);
  startShortcut_ = new QShortcut(this);
  connect(encryptShortcut_, &QShortcut::activated, this, &ImageWorkspace::encryptImages);
  connect(decryptShortcut_, &QShortcut::activated, this, &ImageWorkspace::decryptImages);
  connect(importShortcut_, &QShortcut::activated, this, &ImageWorkspace::importFiles);
  connect(clearShortcut_, &QShortcut::activated, this, &ImageWorkspace::clearImages);
  connect(toggleControlsShortcut_, &QShortcut::activated, this, [this] {
    setControlsCollapsed(!controlsCollapsed_);
  });
  connect(pauseShortcut_, &QShortcut::activated, this, &ImageWorkspace::pauseTask);
  connect(startShortcut_, &QShortcut::activated, this, &ImageWorkspace::startTask);
  auto* contentFrame = new QFrame(this);
  contentFrame->setObjectName("contentFrame");
  contentFrame->setStyleSheet(
      "QFrame#contentFrame { background: #ffffff; border: none; }");
  auto* contentFrameLayout = new QVBoxLayout(contentFrame);
  contentFrameLayout->setContentsMargins(0, 0, 0, 0);
  contentFrameLayout->setSpacing(0);
  contentSplitter_ = new QSplitter(Qt::Vertical, contentFrame);
  contentSplitter_->setObjectName("imageContentSplitter");
  contentSplitter_->setChildrenCollapsible(false);
  contentSplitter_->setHandleWidth(0);
  contentSplitter_->setStyleSheet(
      "QSplitter::handle { background: #e2e8f0; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  contentSplitter_->addWidget(tabs_);
  contentSplitter_->setStretchFactor(0, 1);
  contentSplitter_->setSizes({420});
  contentFrameLayout->addWidget(contentSplitter_);
  auto* workspaceFrame = new QFrame(this);
  workspaceFrame->setObjectName("workspaceFrame");
  workspaceFrame->setStyleSheet(
      "QFrame#workspaceFrame { background: #ffffff; border: 1px solid #e2e8f0; }");
  auto* workspaceFrameLayout = new QVBoxLayout(workspaceFrame);
  workspaceFrameLayout->setContentsMargins(0, 0, 0, 0);
  workspaceFrameLayout->setSpacing(0);
  workspaceSplitter_ = new QSplitter(Qt::Vertical, workspaceFrame);
  workspaceSplitter_->setObjectName("imageWorkspaceSplitter");
  workspaceSplitter_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  workspaceSplitter_->setChildrenCollapsible(false);
  workspaceSplitter_->setHandleWidth(0);
  workspaceSplitter_->setStyleSheet(
      "QSplitter::handle { background: #ffffff; width: 0px; height: 0px; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  workspaceSplitter_->addWidget(controlsPanel);
  workspaceSplitter_->addWidget(contentFrame);
  workspaceSplitter_->setCollapsible(0, true);
  workspaceSplitter_->setCollapsible(1, false);
  collapseButton_ = new QToolButton(this);
  collapseButton_->setObjectName("collapseControlsButton");
  collapseButton_->setFixedSize(kWorkspaceCollapseButtonWidth, kWorkspaceCollapseButtonHeight);
  collapseButton_->setCursor(Qt::PointingHandCursor);
  collapseButton_->setIcon(collapseButtonIcon(true, false));
  collapseButton_->setIconSize(QSize(17, 17));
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
  workspaceFrameLayout->addWidget(workspaceSplitter_);
  layout->addWidget(workspaceFrame, 1);

  progressPanel_ = new QFrame(this);
  progressPanel_->setObjectName("imageProgressPanel");
  progressPanel_->setStyleSheet(
      "QFrame#imageProgressPanel { background: #f8fafc; border: 1px solid #e2e8f0; border-top: none; "
      "border-radius: 0px; }"
      "QLabel { color: #334155; font-size: 12px; }");
  auto* progressLayout = new QHBoxLayout(progressPanel_);
  progressLayout->setContentsMargins(10, 6, 10, 6);
  progressLayout->setSpacing(8);
  taskStateLabel_ = new QLabel(progressPanel_);
  taskStateLabel_->setMinimumWidth(72);
  taskStateLabel_->setStyleSheet("color:#2563eb;font-weight:600;");
  taskStateLabel_->setTextFormat(Qt::RichText);
  totalProgress_ = new QProgressBar(progressPanel_);
  totalProgress_->setRange(0, 100);
  totalProgress_->setValue(0);
  totalProgress_->setTextVisible(true);
  totalProgress_->setFixedHeight(qMax(8, totalProgress_->fontMetrics().height() * 2 / 3));
  totalProgress_->setFixedWidth(107);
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
  contentSplitter_->restoreState(settings.value("ImageWorkspace/ContentSplitterV3").toByteArray());
  setControlsCollapsed(settings.value("ImageWorkspace/ControlsCollapsed", false).toBool());
  connect(this, &ImageWorkspace::logMessage, this, &ImageWorkspace::appendLog);
  connect(this, &ImageWorkspace::taskPositionChanged, this, [this](int nextIndex) {
    nextImageIndex_ = nextIndex;
    if (!savingOutputs_) updateProgress(nextIndex, progressTotal_, "已处理");
  });
  connect(this, &ImageWorkspace::imageProgressChanged, this, [this](int index, int percent) {
    if (savingOutputs_ || progressTotal_ <= 0) return;
    pausedImagePercent_ = percent;
    const int current = qBound(1, index + 1, progressTotal_);
    const int overall = qBound(0, (index * 100 + percent) / progressTotal_, 100);
    totalProgress_->setValue(overall);
    totalProgressLabel_->setText(QString("图片 %1/%2 · 当前 %3% · 总进度 %4%")
                                    .arg(current).arg(progressTotal_).arg(percent).arg(overall));
  });
  connect(this, &ImageWorkspace::imagePreviewChanged, this, [this](int index, const QImage& preview) {
    if (index < 0 || index >= images_.size() || savingOutputs_) return;
    if (images_[index].right) images_[index].right->updateImage(preview);
  });
  connect(this, &ImageWorkspace::saveProgressChanged, this,
          [this](int completed, int total, const QString& currentPath) {
    updateProgress(completed, total, QFileInfo(currentPath).fileName());
  });
  connect(this, &ImageWorkspace::taskFinished, this, [this] {
    setBusy(false);
    if (clearRequested_) {
      clearRequested_ = false;
      clearImages();
      return;
    }
    resumeAvailable_ = cancelRequested_.load() && nextImageIndex_ < images_.size();
    cancelButton_->setVisible(resumeAvailable_);
    cancelButton_->setEnabled(resumeAvailable_);
    cancelButton_->setIcon(QIcon(":/icons/ico/controls/continue.ico"));
    cancelButton_->setToolTip("继续任务");
    if (cancelRequested_.load()) {
      taskStateLabel_->setText("已暂停");
      finishProgress(QString("已暂停 · %1/%2").arg(nextImageIndex_).arg(progressTotal_));
    } else {
      taskStateLabel_->setTextFormat(Qt::RichText);
      const int checkSize = taskStateLabel_->fontMetrics().height();
      taskStateLabel_->setText(QString("%1 <img src=':/icons/ico/status/check-ok.ico' width='%2' height='%2'>")
          .arg(lastEncrypt_ ? "加密完成" : "解密完成").arg(checkSize));
      totalProgress_->setValue(100);
      finishProgress(QString("处理完成 · %1/%2").arg(progressTotal_).arg(progressTotal_));
    }
  });
  connect(this, &ImageWorkspace::saveFinished, this, [this](int completed, int total) {
    savingOutputs_ = false;
    setBusy(false);
    if (clearRequested_) {
      clearRequested_ = false;
      clearImages();
      return;
    }
    cancelButton_->hide();
    if (cancelRequested_.load()) {
      taskStateLabel_->setText("保存已暂停");
      finishProgress(QString("保存已暂停 · %1/%2").arg(completed).arg(total));
    } else if (completed == total) {
      taskStateLabel_->setText("保存完成");
      totalProgress_->setValue(100);
      finishProgress(QString("保存完成 · %1/%2").arg(completed).arg(total));
    } else {
      taskStateLabel_->setText("保存完成·有失败");
      finishProgress(QString("保存完成 · %1/%2 · 失败 %3")
                         .arg(completed).arg(total).arg(total - completed));
    }
  });
  refreshPasswords();
  refreshIcons();
  loadSettings();
}

ImageWorkspace::~ImageWorkspace() {
  for (const ImageTab& tab : images_) {
    if (!tab.rightTempPath.isEmpty()) QFile::remove(tab.rightTempPath);
  }
  saveSettings();
  QSettings settings;
  settings.setValue("ImageWorkspace/WorkspaceSplitterV3", workspaceSplitter_->saveState());
  settings.setValue("ImageWorkspace/ContentSplitterV3", contentSplitter_->saveState());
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

void ImageWorkspace::loadSettings() {
  QSettings settings;
  const int mode = settings.value("ImageWorkspace/Mode", static_cast<int>(ImageEffects::Mode::IconOverlay)).toInt();
  const int modeIndex = modeCombo_->findData(mode);
  if (modeIndex >= 0) modeCombo_->setCurrentIndex(modeIndex);
  const QString blockSize = settings.value("ImageWorkspace/BlockSize", "16×16").toString();
  if (blockCombo_->findText(blockSize) >= 0) blockCombo_->setCurrentText(blockSize);
  opacitySlider_->setValue(qBound(0, settings.value("ImageWorkspace/Opacity", 80).toInt(), 100));
  randomizeCheck_->setChecked(settings.value("ImageWorkspace/RandomizeIcons", true).toBool());
  useAllIconsCheck_->setChecked(settings.value("ImageWorkspace/UseAllIcons", true).toBool());
  const QString passwordPath = settings.value("ImageWorkspace/PasswordFile").toString();
  if (!passwordPath.isEmpty()) {
    const int passwordIndex = passwordCombo_->findData(passwordPath);
    if (passwordIndex >= 0) passwordCombo_->setCurrentIndex(passwordIndex);
  }
  const QString iconPath = settings.value("ImageWorkspace/SelectedIcon").toString();
  if (!iconPath.isEmpty()) {
    const int iconIndex = iconPreviewCombo_->findData(iconPath);
    if (iconIndex >= 0) iconPreviewCombo_->setCurrentIndex(iconIndex);
  }
  updateIconSelectionState();
}

void ImageWorkspace::saveSettings() {
  QSettings settings;
  settings.setValue("ImageWorkspace/Mode", modeCombo_->currentData().toInt());
  settings.setValue("ImageWorkspace/BlockSize", blockCombo_->currentText());
  settings.setValue("ImageWorkspace/Opacity", opacitySlider_->value());
  settings.setValue("ImageWorkspace/RandomizeIcons", randomizeCheck_->isChecked());
  settings.setValue("ImageWorkspace/UseAllIcons", useAllIconsCheck_->isChecked());
  settings.setValue("ImageWorkspace/PasswordFile", passwordCombo_->currentData().toString());
  settings.setValue("ImageWorkspace/SelectedIcon", iconPreviewCombo_->currentData().toString());
  settings.sync();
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

void ImageWorkspace::importFiles() {
  if (taskRunning_ || savingOutputs_) return;
  const QStringList files = QFileDialog::getOpenFileNames(
      this, "导入图片", {}, "图片 (*.png *.jpg *.jpeg *.jfif *.jpe *.bmp *.gif *.ico)");
  if (!files.isEmpty()) applyPaths(files);
}

void ImageWorkspace::setShortcuts(const QKeySequence& encrypt, const QKeySequence& decrypt,
                                  const QKeySequence& import, const QKeySequence& clear,
                                  const QKeySequence& toggleControls, const QKeySequence& pause,
                                  const QKeySequence& start) {
  encryptShortcut_->setKey(encrypt);
  decryptShortcut_->setKey(decrypt);
  importShortcut_->setKey(import);
  clearShortcut_->setKey(clear);
  toggleControlsShortcut_->setKey(toggleControls);
  pauseShortcut_->setKey(pause);
  startShortcut_->setKey(start);
}

void ImageWorkspace::pauseTask() {
  if (taskRunning_ || savingOutputs_) cancelButton_->click();
}

void ImageWorkspace::startTask() {
  if (resumeAvailable_) {
    resumeAvailable_ = false;
    runTask(lastEncrypt_, true);
  } else {
    encryptImages();
  }
}

void ImageWorkspace::applyPaths(const QStringList& paths) {
  const int before = images_.size();
  const int totalPaths = paths.size();
  int pathIndex = 0;
  auto refreshLogView = [] {
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
  };
  for (const QString& rawPath : paths) {
    ++pathIndex;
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
      appendLog(QString("开始扫描文件夹（%1/%2）：%3")
          .arg(pathIndex).arg(totalPaths).arg(info.absoluteFilePath()));
      refreshLogView();
      QDirIterator it(info.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
      int scannedFiles = 0;
      int importedImages = 0;
      while (it.hasNext()) {
        const QString filePath = it.next();
        ++scannedFiles;
        if (isImage(filePath)) {
          appendLog(QString("正在加载图片：%1").arg(filePath));
          refreshLogView();
          const int imagesBefore = images_.size();
          addImage(filePath);
          importedImages += images_.size() - imagesBefore;
        }
        if (scannedFiles % 25 == 0) {
          appendLog(QString("文件夹扫描进度：已处理 %1 个文件，已导入 %2 张图片")
              .arg(scannedFiles).arg(importedImages));
          refreshLogView();
        }
      }
      appendLog(QString("文件夹扫描完成：共处理 %1 个文件，导入 %2 张图片")
          .arg(scannedFiles).arg(importedImages));
    } else {
      appendLog(QString("正在导入文件（%1/%2）：%3")
          .arg(pathIndex).arg(totalPaths).arg(info.absoluteFilePath()));
      refreshLogView();
      if (isImage(info.absoluteFilePath())) {
        addImage(info.absoluteFilePath());
      } else {
        appendLog("跳过非图片文件：" + info.absoluteFilePath());
      }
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
  const bool overlaySelected = modeCombo_->currentData().toInt() ==
      static_cast<int>(ImageEffects::Mode::IconOverlay);
  const bool enabled = !taskRunning_ && overlaySelected;
  importIconsButton_->setVisible(overlaySelected);
  randomizeCheck_->setVisible(overlaySelected);
  useAllIconsCheck_->setVisible(overlaySelected);
  opacityLabel_->setVisible(overlaySelected);
  opacitySlider_->setVisible(overlaySelected);
  opacityValueLabel_->setVisible(overlaySelected);
  iconPreviewCombo_->setVisible(overlaySelected);
  importIconsButton_->setEnabled(enabled);
  randomizeCheck_->setEnabled(enabled);
  useAllIconsCheck_->setEnabled(enabled);
  opacityLabel_->setEnabled(enabled);
  opacitySlider_->setEnabled(enabled);
  opacityValueLabel_->setEnabled(enabled);
  iconPreviewCombo_->setEnabled(enabled && !useAllIconsCheck_->isChecked() &&
      !iconPaths_.isEmpty());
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
  tab.leftSavedPath = path;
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
  split->setHandleWidth(1);
  split->setStyleSheet(
      "QSplitter::handle { background: #e2e8f0; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  auto* leftScroll = new ImageScrollArea(page);
  auto* rightScroll = new ImageScrollArea(page);
  tab.left = new ZoomableImageView(page);
  tab.right = new ZoomableImageView(page);
  tab.left->setAlignment(Qt::AlignCenter);
  tab.right->setAlignment(Qt::AlignCenter);
  tab.left->setImage(source);
  leftScroll->setImageView(tab.left);
  rightScroll->setImageView(tab.right);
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
  if (!images_[index].encrypted.isNull()) images_[index].rightSavedPath = path;
  refreshPreview(index);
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
  collapseButton_->setIcon(collapseButtonIcon(!collapsed, false));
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
    cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
    cancelButton_->setToolTip("暂停");
  }
  passwordCombo_->setEnabled(!busy);
  modeCombo_->setEnabled(!busy);
  tabs_->setMovable(!busy);
  tabs_->setTabsClosable(!busy);
  updateIconSelectionState();
}

void ImageWorkspace::beginProgress(const QString& title, int total) {
  progressTotal_ = total;
  taskStateLabel_->setTextFormat(Qt::PlainText);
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
  progressPanel_->show();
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
  const int mode = modeCombo_->currentData().toInt();
  const bool overlay = mode == static_cast<int>(ImageEffects::Mode::IconOverlay);
  const bool randomize = randomizeCheck_->isChecked();
  const int opacity = opacitySlider_->value();
  const int blockSize = blockCombo_->currentText().split(QChar(0x00D7)).first().toInt();
  const bool pixelation = !overlay;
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
  const int progressOffset = resume ? qBound(0, pausedImagePercent_, 100) : 0;
  if (!resume) {
    lastEncrypt_ = encrypt;
    nextImageIndex_ = 0;
    pausedImagePercent_ = 0;
  }
  resumeAvailable_ = false;
  cancelRequested_.store(false);
  setBusy(true);
  beginProgress(encrypt ? "正在加密" : "正在解密", inputs.size());
  if (resume && (startIndex > 0 || progressOffset > 0)) {
    const int overall = qBound(0, (startIndex * 100 + progressOffset) / inputs.size(), 100);
    totalProgress_->setValue(overall);
    totalProgressLabel_->setText(QString("图片 %1/%2 · 总进度 %3%")
        .arg(startIndex).arg(inputs.size()).arg(overall));
  }
  appendLog(resume ? QString("继续任务：从第 %1/%2 张图片开始").arg(startIndex + 1).arg(inputs.size())
                   : encrypt ? "开始加密…" : "开始解密…");
  struct Result {
    int index = -1;
    ImageEffects::Options options;
    QImage encrypted;
    QImage decrypted;
    QString tempPath;
  };
  auto publishResult = [this](const Result& result) {
    QMetaObject::invokeMethod(this, [this, result] {
      if (result.index < 0 || result.index >= images_.size()) return;
      images_[result.index].options = result.options;
      if (!result.encrypted.isNull())
        images_[result.index].encrypted = result.encrypted;
      images_[result.index].decrypted = result.decrypted;
      if (!images_[result.index].rightTempPath.isEmpty())
        QFile::remove(images_[result.index].rightTempPath);
      images_[result.index].rightTempPath = result.tempPath;
      images_[result.index].rightSavedPath.clear();
      refreshPreview(result.index);
      tabs_->setCurrentIndex(result.index);
    }, Qt::QueuedConnection);
  };
  QThreadPool::globalInstance()->start([this, publishResult, encrypt, inputs, startIndex, progressOffset,
                                        mode, blockSize, pixelation,
                                        overlay, randomize, opacity, icons, password] {
    int completed = 0;
    for (int index = startIndex; index < inputs.size(); ++index) {
      const ImageTab& tab = inputs.at(index);
      if (cancelRequested_.load()) { emit logMessage("任务已暂停。"); break; }
      try {
        Result result;
        result.index = index;
        result.options = tab.options;
        auto reportImageProgress = [this, index, progressOffset](int percent) {
          if (cancelRequested_.load()) throw std::runtime_error("任务已暂停");
          const int adjusted = progressOffset + percent * (100 - progressOffset) / 100;
          emit imageProgressChanged(index, adjusted);
        };
        auto reportImagePreview = [this, index](const QImage& preview) {
          emit imagePreviewChanged(index, preview);
        };
        if (encrypt) {
          result.options.mode = static_cast<ImageEffects::Mode>(mode);
          result.options.blockSize = blockSize;
          result.options.pixelationEnabled = pixelation;
          result.options.iconOverlayEnabled = overlay;
          result.options.iconRandomize = randomize;
          result.options.overlayOpacityPercent = opacity;
          result.options.iconOverlayBlockSizeHint = blockSize;
          result.options.salt = CryptoUtils::randomBytes(16);
          result.encrypted = ImageEffects::applyPixelEffect(tab.source, result.options, password, true,
              [&reportImageProgress](int percent) {
            reportImageProgress(percent * 40 / 100);
          }, reportImagePreview);
          if (overlay) {
            ImageEffects::applyIconOverlay(result.encrypted, result.options, icons, password, tab.source,
                [&reportImageProgress](int percent) {
              reportImageProgress(40 + percent * 50 / 100);
            }, reportImagePreview);
          } else {
            reportImageProgress(90);
          }
        } else {
          if (tab.encrypted.isNull()) {
            emit logMessage("跳过(未识别到加密标记或 .encmeta.json 元数据): " + tab.path);
            emit taskPositionChanged(index + 1);
            continue;
          }
          result.decrypted = ImageEffects::decryptPipeline(
              tab.encrypted, tab.options, password, reportImageProgress, reportImagePreview);
        }
        reportImageProgress(100);
        const QImage& previewImage = !result.encrypted.isNull() ? result.encrypted : result.decrypted;
        if (!previewImage.isNull()) {
          QDir().mkpath(AppPaths::tempDirectory());
          result.tempPath = QDir(AppPaths::tempDirectory()).filePath(
              QUuid::createUuid().toString(QUuid::WithoutBraces) + ".png");
          const bool saved = result.encrypted.isNull()
              ? ImageEffects::savePng(previewImage, result.tempPath)
              : ImageEffects::savePng(previewImage, result.tempPath, result.options);
          if (!saved) {
            QFile::remove(result.tempPath);
            result.tempPath.clear();
            emit logMessage("警告：无法保存临时预览文件，输出时将重新编码。");
          }
        }
        publishResult(result);
        ++completed;
        emit taskPositionChanged(index + 1);
      } catch (const std::exception& error) {
        if (cancelRequested_.load()) {
          emit logMessage("任务已暂停。");
          break;
        }
        emit logMessage(QString("失败: %1 (%2)").arg(tab.path, error.what()));
        emit taskPositionChanged(index + 1);
      }
    }
    emit logMessage(QString("处理完成：%1/%2").arg(completed).arg(inputs.size()));
    emit taskFinished();
  });
}

void ImageWorkspace::resetImageViews(int index) {
  if (index < 0 || index >= images_.size()) return;
  ZoomableImageView* left = images_[index].left;
  ZoomableImageView* right = images_[index].right;
  if (left && right && left->hasImage() && right->hasImage()) {
    const qreal sharedScale = qMin(left->viewFitScale(), right->viewFitScale());
    left->resetView(sharedScale);
    right->resetView(sharedScale);
    return;
  }
  if (left) left->resetView();
  if (right) right->resetView();
}

void ImageWorkspace::refreshPreview(int index) {
  if (index < 0 || index >= images_.size()) return;
  ImageTab& tab = images_[index];
  if (tab.left) tab.left->updateImage(tab.source.isNull() ? tab.encrypted : tab.source);
  if (tab.right) tab.right->updateImage(!tab.decrypted.isNull() ? tab.decrypted : tab.encrypted);
  if (tab.left) tab.left->setSavedPath(tab.leftSavedPath);
  if (tab.right) tab.right->setSavedPath(tab.rightSavedPath);
  auto resetBoth = [this] { resetImageViews(tabs_->currentIndex()); };
  if (tab.left) tab.left->setResetViewHandler(resetBoth);
  if (tab.right) tab.right->setResetViewHandler(resetBoth);
  const bool leftEncrypted = !tab.encrypted.isNull() && tab.source.isNull();
  const bool rightEncrypted = !tab.encrypted.isNull() && tab.decrypted.isNull();
  tab.left->setSaveAsHandler(
      [this, index, options = tab.options, encrypted = leftEncrypted](
          const QImage& image, const QString& suggestedName) {
    saveImageAs(image, suggestedName, encrypted ? &options : nullptr, index, false);
  });
  tab.right->setSaveAsHandler(
      [this, index, options = tab.options, encrypted = rightEncrypted](
          const QImage& image, const QString& suggestedName) {
    saveImageAs(image, suggestedName, encrypted ? &options : nullptr, index, true);
  });
}

void ImageWorkspace::saveOutputs() {
  if (taskRunning_ || savingOutputs_ || images_.isEmpty()) return;
  struct SaveJob {
    int tabIndex = -1;
    QString output;
    QString tempPath;
    QImage image;
    ImageEffects::Options options;
    bool encrypted = false;
  };
  QList<SaveJob> jobs;
  for (int index = 0; index < images_.size(); ++index) {
    const ImageTab& tab = images_.at(index);
    const QImage& image = tab.decrypted.isNull() ? tab.encrypted : tab.decrypted;
    if (image.isNull()) continue;
    QFileInfo info(tab.path);
    QString output = info.absolutePath() + "/output/" + info.completeBaseName() +
                     (tab.decrypted.isNull() ? "_encrypted.png" : "_decrypted.png");
    QDir().mkpath(info.absolutePath() + "/output");
    jobs.append({index, output, tab.rightTempPath, image, tab.options, tab.decrypted.isNull()});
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
      bool saved = false;
      if (!job.tempPath.isEmpty() && QFile::exists(job.tempPath))
        saved = copyFileFast(job.tempPath, job.output);
      else
        saved = job.encrypted
            ? ImageEffects::savePng(job.image, job.output, job.options)
            : ImageEffects::savePng(job.image, job.output);
      if (saved) {
        ++completed;
        QMetaObject::invokeMethod(this, [this, index = job.tabIndex, path = job.output] {
          if (index < 0 || index >= images_.size()) return;
          images_[index].rightSavedPath = path;
          refreshPreview(index);
        }, Qt::QueuedConnection);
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
                                 const ImageEffects::Options* options, int tabIndex,
                                 bool rightSide) {
  const QString output = QFileDialog::getSaveFileName(this, "另存为", suggestedName,
      "PNG 图片 (*.png)");
  if (output.isEmpty()) return;
  bool saved = false;
  if (tabIndex >= 0 && tabIndex < images_.size()) {
    if (rightSide && !images_[tabIndex].rightTempPath.isEmpty())
      saved = copyFileFast(images_[tabIndex].rightTempPath, output);
    else if (!rightSide && !images_[tabIndex].leftSavedPath.isEmpty())
      saved = copyFileFast(images_[tabIndex].leftSavedPath, output);
  }
  if (!saved)
    saved = options ? ImageEffects::savePng(image, output, *options)
                    : ImageEffects::savePng(image, output);
  if (!saved) {
    appendLog("保存失败: " + output);
    return;
  }
  appendLog("已保存: " + output);
  if (tabIndex >= 0 && tabIndex < images_.size()) {
    if (rightSide) images_[tabIndex].rightSavedPath = output;
    else images_[tabIndex].leftSavedPath = output;
    refreshPreview(tabIndex);
  }
}

void ImageWorkspace::clearImages() {
  if (taskRunning_ || savingOutputs_) {
    clearRequested_ = true;
    cancelRequested_.store(true);
    appendLog("正在暂停任务，完成后清空工作区。");
    return;
  }
  closeAllImageTabs();
  progressPanel_->hide();
  totalProgress_->setValue(0);
  totalProgressLabel_->clear();
  taskStateLabel_->clear();
  progressTotal_ = 0;
  nextImageIndex_ = 0;
  resumeAvailable_ = false;
  clearRequested_ = false;
}

void ImageWorkspace::closeImageTab(int index) {
  if (taskRunning_ || savingOutputs_) return;
  if (index < 0 || index >= images_.size()) return;
  QWidget* page = tabs_->widget(index);
  if (!images_[index].rightTempPath.isEmpty()) QFile::remove(images_[index].rightTempPath);
  tabs_->removeTab(index);
  images_.removeAt(index);
  if (page) page->deleteLater();
  nextImageIndex_ = qBound(0, nextImageIndex_, images_.size());
}

void ImageWorkspace::closeOtherImageTabs(int index) {
  if (taskRunning_ || savingOutputs_) return;
  if (index < 0 || index >= images_.size()) return;
  for (int current = images_.size() - 1; current >= 0; --current) {
    if (current != index) closeImageTab(current);
  }
}

void ImageWorkspace::closeAllImageTabs() {
  if (taskRunning_ || savingOutputs_) return;
  for (int index = images_.size() - 1; index >= 0; --index)
    closeImageTab(index);
}
