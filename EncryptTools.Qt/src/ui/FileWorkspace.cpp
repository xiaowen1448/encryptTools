#include "FileWorkspaceCommon.h"

namespace {

class PasswordFileComboBox : public QComboBox {
public:
  explicit PasswordFileComboBox(QWidget* parent = nullptr) : QComboBox(parent) {
    addItem("选择密码文件（可多选）");
  }

  void setPopupHandler(std::function<void()> handler) {
    popupHandler_ = std::move(handler);
  }

protected:
  void showPopup() override {
    if (popupHandler_) popupHandler_();
  }

private:
  std::function<void()> popupHandler_;
};


class EncryptionStatusDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    if (!index.data(MixedEncryptionRole).toBool()) {
      QStyledItemDelegate::paint(painter, option, index);
      return;
    }
    painter->save();
    painter->fillRect(option.rect, option.backgroundBrush);
    if (option.state & QStyle::State_Selected)
      painter->fillRect(option.rect, option.palette.highlight());

    const auto* view = qobject_cast<const QAbstractItemView*>(option.widget);
    const int iconSize = view ? view->iconSize().width()
                              : option.fontMetrics.height() + 4;
    const QPixmap mixed = FileWorkspaceUtils::mixedEncryptionPixmap(iconSize);
    const int mixedWidth = mixed.deviceIndependentSize().width();
    const int left = option.rect.left() + 4;
    const int top = option.rect.top() + (option.rect.height() - iconSize) / 2;
    painter->save();
    painter->drawPixmap(left, top, mixed);
    const QRect textRect(left + mixedWidth + 6, option.rect.top(),
                         qMax(0, option.rect.right() - left - mixedWidth - 6),
                         option.rect.height());
    const QPalette::ColorRole role = option.state & QStyle::State_Selected
        ? QPalette::HighlightedText : QPalette::Text;
    painter->setPen(option.palette.color(role));
    painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
        option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, textRect.width()));
    painter->restore();
    painter->restore();
  }
};


class ProgressBarDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    QStyledItemDelegate::paint(painter, option, index);
    const int value = qBound(0, index.data(Qt::UserRole).toInt(), 100);
    const int barHeight = qMax(8, option.fontMetrics.height() * 2 / 3);
    const int barTop = option.rect.center().y() - barHeight / 2;
    const QRect barRect(option.rect.left() + 4, barTop,
                        qMax(0, option.rect.width() - 8), barHeight);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor("#e2e8f0"));
    painter->drawRoundedRect(barRect, 4, 4);
    if (value > 0 && !barRect.isEmpty()) {
      const int chunkWidth = qMax(8, qRound(barRect.width() * value / 100.0));
      painter->setBrush(QColor("#059669"));
      painter->drawRoundedRect(QRect(barRect.topLeft(), QSize(chunkWidth, barRect.height())), 4, 4);
    }
    painter->setPen(QColor("#334155"));
    painter->drawText(barRect, Qt::AlignCenter, QString("%1%").arg(value));
    painter->restore();
  }
};

}


FileWorkspace::FileWorkspace(QWidget* parent) : QWidget(parent) {
  setAcceptDrops(true);
  auto* mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);
  auto* controlsPanel = new QFrame(this);
  controlsPanel_ = controlsPanel;
  controlsPanel->setObjectName("controlPanel");
  controlsPanel->setStyleSheet(
      "QFrame#controlPanel { background: #f8fafc; border: none; }");
  auto* controlsLayout = new QVBoxLayout(controlsPanel);
  controlsLayout->setContentsMargins(8, 8, 8, 2);
  controlsLayout->setSpacing(2);

  optionsBox_ = new QGroupBox(this);
  auto* optionsBox = optionsBox_;
  auto* optionsLayout = new QVBoxLayout(optionsBox);
  optionsLayout->setContentsMargins(8, 4, 8, 4);
  optionsLayout->setSpacing(6);
  auto* optionsTitle = new QLabel("加密选项", optionsBox);
  optionsTitle->setFixedHeight(24);
  optionsTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  optionsTitle->setStyleSheet("font-weight:600;color:#0f172a;padding:0;margin:0;");
  optionsLayout->addWidget(optionsTitle);

  auto* primaryRow = new QHBoxLayout;
  primaryRow->setSpacing(6);
  auto* passwordLabel = new QLabel("密码文件", optionsBox);
  passwordLabel->setMinimumWidth(52);
  passwordLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  primaryRow->addWidget(passwordLabel);
  auto* passwordCombo = new PasswordFileComboBox(optionsBox);
  passwordCombo_ = passwordCombo;
  passwordCombo->setFixedWidth(150);
  passwordCombo->setToolTip("选择密码文件（可多选）");
  primaryRow->addWidget(passwordCombo, 1);
  passwordCombo->setPopupHandler([this] {
    refreshPasswords();
    const QStringList files = PasswordService::listFiles();
    QDialog dialog(this);
    dialog.setWindowFlags(Qt::Popup);
    dialog.setStyleSheet(
        "QDialog { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 10px; }"
        "QListWidget { background: #ffffff; border: none; outline: 0; }"
        "QListWidget::item { border-radius: 7px; padding: 7px 9px; min-height: 18px; }"
        "QListWidget::item:hover { background: #f1f5f9; }"
        "QListWidget::item:selected { background: #eaf2ff; color: #1d4ed8; }");
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* list = new QListWidget(&dialog);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setFrameShape(QFrame::NoFrame);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(0);
    list->setUniformItemSizes(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setStyleSheet(
        "QListWidget::item { border-radius: 7px; padding: 7px 9px; min-height: 18px; }"
        "QListWidget::item:hover { background: #f1f5f9; }");
    layout->addWidget(list);
    if (files.isEmpty()) {
      auto* empty = new QListWidgetItem("未找到密码文件，请先导入", list);
      empty->setFlags(Qt::NoItemFlags);
    }
    int widestName = 0;
    for (const QString& path : files) {
      const QString name = QFileInfo(path).fileName();
      widestName = qMax(widestName, fontMetrics().horizontalAdvance(name));
      auto* item = new QListWidgetItem(name, list);
      item->setData(Qt::UserRole, path);
      item->setToolTip(path);
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      item->setCheckState(selectedPasswordPaths_.contains(path) ? Qt::Checked : Qt::Unchecked);
    }
    connect(list, &QListWidget::itemChanged, this, [this, list](QListWidgetItem* item) {
      const QString path = item->data(Qt::UserRole).toString();
      if (item->checkState() == Qt::Checked) {
        if (!selectedPasswordPaths_.contains(path)) selectedPasswordPaths_.append(path);
      } else {
        selectedPasswordPaths_.removeAll(path);
      }
      updatePasswordSelectionText();
    });
    connect(list, &QListWidget::itemClicked, this, [list](QListWidgetItem* item) {
      if (!(item->flags() & Qt::ItemIsUserCheckable)) return;
      QStyleOptionViewItem option;
      option.initFrom(list);
      option.rect = list->visualItemRect(item);
      option.features |= QStyleOptionViewItem::HasCheckIndicator;
      const QRect checkRect = list->style()->subElementRect(
          QStyle::SE_ItemViewItemCheckIndicator, &option, list);
      if (checkRect.contains(list->viewport()->mapFromGlobal(QCursor::pos()))) return;
      item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    const int maxWidth = qRound(passwordCombo_->width() * 1.2);
    const int width = selectedPasswordPaths_.isEmpty()
        ? passwordCombo_->width()
        : qBound(160, widestName + 70, maxWidth);
    const int rowHeight = list->sizeHintForRow(0) > 0
        ? list->sizeHintForRow(0)
        : fontMetrics().height() + 6;
    const int contentHeight = qMax(1, list->count()) * rowHeight;
    const int listHeight = qMin(contentHeight, 360);
    list->setVerticalScrollBarPolicy(contentHeight > 360
        ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
    list->setFixedHeight(listHeight);
    dialog.setFixedSize(width, listHeight + 12);
    dialog.move(passwordCombo_->mapToGlobal(
        QPoint(0, passwordCombo_->height() + 2)));
    dialog.exec();
  });
  auto* algorithmLabel = new QLabel("算法", optionsBox);
  algorithmLabel->setMinimumWidth(40);
  algorithmLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  primaryRow->addWidget(algorithmLabel);
  algorithmCombo_ = new QComboBox(optionsBox);
  algorithmCombo_->setFixedWidth(150);
  algorithmCombo_->addItem("AES-256-GCM");
  algorithmCombo_->addItem("AES-256-CBC + HMAC");
  primaryRow->addWidget(algorithmCombo_);
  auto* suffixLabel = new QLabel("后缀", optionsBox);
  suffixLabel->setMinimumWidth(36);
  suffixLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  primaryRow->addWidget(suffixLabel);
  suffixCombo_ = new QComboBox(optionsBox);
  suffixCombo_->setToolTip("加密输出后缀，例如选择 .enc2 后：原文.txt → 原文.txt.enc2");
  suffixCombo_->setEditable(true);
  suffixCombo_->setFixedWidth(150);
  for (const char* suffix : {".enc1", ".enc2", ".enc", ".aes", ".bin", ".dat", ".secure"})
    suffixCombo_->addItem(suffix);
  suffixCombo_->setCurrentText(".enc2");
  primaryRow->addWidget(suffixCombo_);
  primaryRow->addStretch();
  optionsLayout->addLayout(primaryRow);
  connect(algorithmCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
    const QString current = suffixCombo_->currentText();
    if (current == ".enc2" || current == ".enc1") suffixCombo_->setCurrentText(index == 0 ? ".enc2" : ".enc1");
  });

  overwriteCheck_ = new QCheckBox("覆盖原文件", optionsBox);
  overwriteCheck_->setToolTip("加密：生成原文件名加所选后缀的新文件，并删除原文件；解密：替换原文件。");
  overwriteCheck_->setChecked(true);
  overwriteCheck_->hide();
  recursiveCheck_ = new QCheckBox("递归子目录", optionsBox);
  recursiveCheck_->setChecked(true);
  recursiveCheck_->hide();
  randomNameCheck_ = new QCheckBox("随机文件名", optionsBox);

  auto* importButton = new QPushButton("导入文件", optionsBox);
  importButton->setToolTip("选择一个或多个文件导入工作区");
  auto* pasteButton = new QPushButton("粘贴路径和文件", optionsBox);
  pasteButton->setToolTip("粘贴文件、目录或路径，也可按 Ctrl+V");
  auto* clearButton = new QPushButton("清空列表", optionsBox);
  auto* refreshWorkspaceButton = new QPushButton("刷新工作区", optionsBox);
  updateHeaderButton_ = new QPushButton("更新头信息", optionsBox);
  updateHeaderButton_->setToolTip("更新密码文件匹配的旧版加密文件头信息");
  auto* importButtons = new QHBoxLayout;
  importButtons->setSpacing(6);
  importButtons->addWidget(randomNameCheck_);
  importButtons->addWidget(overwriteCheck_);
  importButtons->addWidget(recursiveCheck_);
  importButtons->addWidget(importButton);
  importButtons->addWidget(pasteButton);
  importButtons->addWidget(clearButton);
  importButtons->addWidget(refreshWorkspaceButton);
  importButtons->addWidget(updateHeaderButton_);
  importButtons->addStretch();
  optionsLayout->addLayout(importButtons);
  connect(importButton, &QPushButton::clicked, this, &FileWorkspace::importFiles);
  connect(pasteButton, &QPushButton::clicked, this, &FileWorkspace::pastePaths);
  connect(clearButton, &QPushButton::clicked, this, &FileWorkspace::clearList);
  connect(refreshWorkspaceButton, &QPushButton::clicked, this, &FileWorkspace::refreshWorkspace);
  connect(updateHeaderButton_, &QPushButton::clicked, this, &FileWorkspace::updateHeaderInfos);
  connect(recursiveCheck_, &QCheckBox::toggled, this, [this](bool) {
    if (!busy_ && !scanning_) applyPaths({});
  });
  auto* pasteShortcut = new QShortcut(QKeySequence("Ctrl+V"), this, nullptr, nullptr,
                                      Qt::WindowShortcut);
  connect(pasteShortcut, &QShortcut::activated, this, &FileWorkspace::pastePaths);
  encryptShortcut_ = new QShortcut(this);
  decryptShortcut_ = new QShortcut(this);
  importShortcut_ = new QShortcut(this);
  clearShortcut_ = new QShortcut(this);
  toggleControlsShortcut_ = new QShortcut(this);
  pauseShortcut_ = new QShortcut(this);
  startShortcut_ = new QShortcut(this);
  connect(encryptShortcut_, &QShortcut::activated, this, &FileWorkspace::startEncrypt);
  connect(decryptShortcut_, &QShortcut::activated, this, &FileWorkspace::startDecrypt);
  connect(importShortcut_, &QShortcut::activated, this, &FileWorkspace::importFiles);
  connect(clearShortcut_, &QShortcut::activated, this, &FileWorkspace::clearList);
  connect(toggleControlsShortcut_, &QShortcut::activated, this, [this] {
    setControlsCollapsed(!controlsCollapsed_);
  });
  connect(pauseShortcut_, &QShortcut::activated, this, &FileWorkspace::pauseTask);
  connect(startShortcut_, &QShortcut::activated, this, &FileWorkspace::startTask);
  controlsLayout->addWidget(optionsBox);

  auto* actionLayout = new QHBoxLayout;
  encryptButton_ = new QPushButton("开始加密", this);
  decryptButton_ = new QPushButton("开始解密", this);
  cancelButton_ = new QPushButton(this);
  cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
  cancelButton_->setIconSize(QSize(cancelButton_->fontMetrics().height(),
                                   cancelButton_->fontMetrics().height()));
  cancelButton_->setToolTip("暂停");
  cancelButton_->setFixedWidth(32);
  cancelButton_->setEnabled(false);
  cancelButton_->hide();
  completionLabel_ = new QLabel(this);
  completionLabel_->setText("已完成");
  completionLabel_->setTextFormat(Qt::RichText);
  completionLabel_->setStyleSheet("color:#16a34a;font-weight:600;padding:6px 4px;");
  completionLabel_->hide();
  fileCountLabel_ = new QLabel(this);
  fileCountLabel_->setStyleSheet(
    "color:#334155;font-size:12px;font-weight:600;padding:6px 10px;"
    "background:#f1f5f9;border-radius:6px;");
  fileCountLabel_->setText("已加密 0/0 · 未加密 0");
  fileCountLabel_->setMinimumWidth(120);
  fileCountLabel_->hide();
  actionLayout->setSpacing(6);
  actionLayout->addWidget(encryptButton_);
  actionLayout->addWidget(decryptButton_);
  actionLayout->addWidget(cancelButton_);
  actionLayout->addStretch();
  progressPanel_ = new QFrame(this);
  progressPanel_->setObjectName("fileProgressPanel");
  progressPanel_->setStyleSheet(
      "QFrame#fileProgressPanel { background: #f8fafc; border: 1px solid #e2e8f0; border-top: none; "
      "border-radius: 6px; }"
      "QLabel { color: #334155; font-size: 12px; }");
  auto* progressLayout = new QHBoxLayout(progressPanel_);
  progressLayout->setContentsMargins(10, 6, 10, 6);
  progressLayout->setSpacing(8);
  taskStateLabel_ = new QLabel(progressPanel_);
  taskStateLabel_->setMinimumWidth(72);
  taskStateLabel_->setStyleSheet("color:#2563eb;font-size:12px;font-weight:600;padding:2px 0;");
  taskStateLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  taskStateLabel_->hide();
  loadedFileCountLabel_ = new QLabel(progressPanel_);
  loadedFileCountLabel_->setStyleSheet("color:#334155;font-size:12px;font-weight:600;");
  loadedFileCountLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  loadedFileCountLabel_->hide();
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
  totalProgressLabel_ = new QLabel("文件 0/0 · 预计剩余 --:--", progressPanel_);
  totalProgressLabel_->setWordWrap(false);
  totalProgressLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  totalProgressLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  totalProgressLabel_->setToolTip(
      "综合进度取文件进度和数据进度的较低值；剩余时间同时参考字节吞吐和文件吞吐。");
  totalProgressLabel_->setStyleSheet("color:#64748b;font-size:12px;");
  totalProgress_->hide();
  totalProgressLabel_->hide();
  progressLayout->addWidget(taskStateLabel_);
  progressLayout->addWidget(loadedFileCountLabel_);
  progressLayout->addWidget(completionLabel_);
  progressLayout->addWidget(totalProgress_);
  progressLayout->addWidget(totalProgressLabel_, 1);
  progressPanel_->hide();
  actionLayout->setContentsMargins(12, 0, 0, 0);
  controlsLayout->addLayout(actionLayout);
  connect(encryptButton_, &QPushButton::clicked, this, &FileWorkspace::startEncrypt);
  connect(decryptButton_, &QPushButton::clicked, this, &FileWorkspace::startDecrypt);
  connect(cancelButton_, &QPushButton::clicked, this, &FileWorkspace::cancel);

  auto* tablePage = new QWidget(this);
  auto* tablePageLayout = new QVBoxLayout(tablePage);
  tablePageLayout->setContentsMargins(0, 0, 0, 0);
  tablePageLayout->setSpacing(0);
  table_ = new QTableWidget(0, 7, tablePage);
  table_->setIconSize(QSize(22, 22));
  table_->setItemDelegateForColumn(5, new ProgressBarDelegate(table_));
  table_->setItemDelegateForColumn(4, new EncryptionStatusDelegate(table_));
  table_->setHorizontalHeaderLabels({"名称", "路径", "大小", "类型", "状态", "进度", "密码文件"});
  table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  auto* horizontalHeader = table_->horizontalHeader();
  horizontalHeader->setContentsMargins(0, 0, 0, 0);
  horizontalHeader->setTextElideMode(Qt::ElideNone);
  horizontalHeader->setFixedHeight(34);
  horizontalHeader->setStretchLastSection(false);
  horizontalHeader->setMinimumSectionSize(56);
  horizontalHeader->setSectionResizeMode(0, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(1, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(2, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(3, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(4, QHeaderView::Interactive);
  horizontalHeader->setSectionResizeMode(5, QHeaderView::Interactive);
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setContextMenuPolicy(Qt::CustomContextMenu);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setFocusPolicy(Qt::NoFocus);
  table_->setWordWrap(false);
  table_->setAlternatingRowColors(true);
  table_->setTextElideMode(Qt::ElideRight);
  table_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  connect(horizontalHeader, &QHeaderView::sectionResized, this,
          [this](int, int, int) { updateColumnWeights(); });
  connect(horizontalHeader, &QHeaderView::sectionClicked, this,
          &FileWorkspace::sortByColumn);
  table_->setStyleSheet(
    "QTableWidget { outline: 0; border: none; }"
    "QTableWidget { alternate-background-color: #fafafa; }"
    "QHeaderView { background: #f8fafc; border: none; }"
    "QTableWidget::item:focus { border: none; outline: 0; }"
    "QTableWidget::item:selected { background: #e5e5e5; color: #111827; }"
    "QHeaderView::section { background: #f8fafc; border: 0; border-top: 1px solid #e2e8f0; border-right: 1px solid #cbd5e1; border-bottom: 1px solid #e2e8f0; padding: 8px; font-size: 13px; font-weight: 600; }"
    "QHeaderView::section:last { border-right: 0; }");
  table_->setMinimumSize(300, 180);
  table_->setColumnWidth(0, 160);
  table_->setColumnWidth(1, 220);
  table_->setColumnWidth(2, 90);
  table_->setColumnWidth(3, 70);
  table_->setColumnWidth(4, 90);
  table_->setColumnWidth(5, 120);
  table_->setColumnWidth(6, 150);
  table_->installEventFilter(this);
  table_->viewport()->installEventFilter(this);
  horizontalHeader->viewport()->installEventFilter(this);
  connect(table_, &QTableWidget::doubleClicked, this, &FileWorkspace::onFileDoubleClicked);
  connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
    const QModelIndex index = table_->indexAt(position);
    if (!index.isValid()) return;
    table_->setCurrentIndex(index);
    QMenu menu(this);
    QAction* copyCellAction = menu.addAction("复制显示内容");
    QAction* copyRowAction = menu.addAction("复制整行");
    QAction* openFolderAction = menu.addAction("打开文件目录");
    QAction* selectedAction = menu.exec(table_->viewport()->mapToGlobal(position));
    if (selectedAction == copyCellAction)
      copyCellText(index.row(), index.column());
    else if (selectedAction == copyRowAction)
      copyRowText(index.row());
    else if (selectedAction == openFolderAction) {
      const int displayIndex = currentPage_ * pageSize_ + index.row();
      if (displayIndex >= 0 && displayIndex < displayRows_.size()) {
        const DisplayRow& row = displayRows_.at(displayIndex);
        const QString directory = row.isDirectory ? row.path
            : (row.fileIndices.isEmpty() ? QString()
               : QFileInfo(rowPaths_.at(row.fileIndices.first())).absolutePath());
        if (!directory.isEmpty()) {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory)))
          appendLog(QString("警告：无法打开文件目录：%1").arg(directory));
        }
      }
    }
  });
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
  tablePageLayout->addWidget(table_, 1);

  pagerWidget_ = new QWidget(tablePage);
  auto* pager = new QHBoxLayout(pagerWidget_);
  pager->setContentsMargins(0, 0, 0, 0);
  pager->setSpacing(8);
  previousPageButton_ = new QPushButton("上一页", tablePage);
  nextPageButton_ = new QPushButton("下一页", tablePage);
  pageSizeCombo_ = new QComboBox(tablePage);
  pageSizeCombo_->addItem("100 条/页", 100);
  pageSizeCombo_->addItem("500 条/页", 500);
  pageSizeCombo_->addItem("1000 条/页", 1000);
  pageSizeCombo_->addItem("3000 条/页", 3000);
  pageSizeCombo_->addItem("5000 条/页", 5000);
  pageSizeCombo_->setCurrentIndex(0);
  pageLabel_ = new QLabel("第 1 / 1 页", tablePage);
  pageLabel_->setStyleSheet("color:#64748b;");
  pager->addWidget(previousPageButton_);
  pager->addWidget(nextPageButton_);
  pager->addWidget(pageSizeCombo_);
  pager->addWidget(pageLabel_);
  pager->addStretch();
  tablePageLayout->addWidget(pagerWidget_);
  pagerWidget_->hide();
  connect(previousPageButton_, &QPushButton::clicked, this, &FileWorkspace::previousPage);
  connect(nextPageButton_, &QPushButton::clicked, this, &FileWorkspace::nextPage);
  connect(pageSizeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
          this, &FileWorkspace::changePageSize);

  auto* contentFrame = new QFrame(this);
  contentFrame->setObjectName("contentFrame");
  contentFrame->setStyleSheet(
      "QFrame#contentFrame { background: #ffffff; border: none; }");
  auto* contentFrameLayout = new QVBoxLayout(contentFrame);
  contentFrameLayout->setContentsMargins(0, 0, 0, 0);
  contentFrameLayout->setSpacing(0);
  contentSplitter_ = new QSplitter(Qt::Vertical, contentFrame);
  contentSplitter_->setObjectName("fileContentSplitter");
  contentSplitter_->setChildrenCollapsible(false);
  contentSplitter_->setHandleWidth(0);
  contentSplitter_->setStyleSheet(
      "QSplitter::handle { background: #e2e8f0; }"
      "QSplitter::handle:hover { background: #cbd5e1; }");
  contentSplitter_->addWidget(tablePage);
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
  workspaceSplitter_->setObjectName("workspaceSplitter");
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
  window()->installEventFilter(this);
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
  mainLayout->addWidget(workspaceFrame, 1);
  mainLayout->addWidget(progressPanel_);

  connect(this, &FileWorkspace::logMessage, this, &FileWorkspace::appendLog);
  connect(this, &FileWorkspace::fileProgressChanged, this, &FileWorkspace::updateFileProgress);
  connect(this, &FileWorkspace::fileStatusChanged, this, &FileWorkspace::updateFileStatus);
  connect(this, &FileWorkspace::fileSkipBatchChanged, this,
          [this](const QList<int>& indices, const QString& status) {
    taskDirty_ = true;
    QSet<int> affectedRows;
    for (int index : indices) {
      fileStates_[index] = qMakePair(100, status);
      updateFolderProgressRow(index, true);
    }
    for (int index : indices) {
      const int displayIndex = displayRowForFile(index);
      const int pageStart = currentPage_ * pageSize_;
      if (displayIndex >= pageStart && displayIndex < pageStart + table_->rowCount())
        affectedRows.insert(displayIndex - pageStart);
    }
    for (int row : affectedRows) {
      if (QTableWidgetItem* item = table_->item(row, 5)) {
        item->setData(Qt::UserRole, displayProgress(currentPage_ * pageSize_ + row));
        table_->update(table_->model()->index(row, 5));
      }
    }
    refreshFolderProgressPopup();
    updateFileCounts();
  });
  connect(this, &FileWorkspace::filePathChanged, this, &FileWorkspace::updateFilePath);
  connect(this, &FileWorkspace::fileActiveOutputChanged, this,
          &FileWorkspace::updateFileActiveOutput);
  connect(this, &FileWorkspace::overallProgressChanged, this, &FileWorkspace::updateOverallProgress);
  connect(this, &FileWorkspace::taskPositionChanged, this, [this](int processedFiles) {
    taskCompleted_ = processedFiles;
    if (busy_ && saveTaskProgress(AppPaths::taskProgressPath())) taskDirty_ = false;
  });
  connect(this, &FileWorkspace::scanProgressChanged, this, &FileWorkspace::onScanProgress);
  connect(this, &FileWorkspace::scanFinished, this, &FileWorkspace::onScanFinished);
  connect(this, &FileWorkspace::taskFinished, this, [this] {
    if (taskKind_ == TaskKind::HeaderUpdate) {
      setBusy(false);
      updateFileCounts();
      fileCountLabel_->hide();
      const bool paused = cancelRequested_.load() && taskCompleted_ < taskFiles_.size();
      if (paused) {
        resumeAvailable_ = true;
        saveTaskProgress(AppPaths::taskProgressPath());
        cancelButton_->setIcon(QIcon(":/icons/ico/controls/continue.ico"));
        cancelButton_->setToolTip("继续");
        cancelButton_->setEnabled(true);
        cancelButton_->show();
        progressPanel_->show();
        taskStateLabel_->setText("已暂停");
        taskStateLabel_->show();
        completionLabel_->hide();
        return;
      }
      bool hasFailure = false;
      for (const auto& state : fileStates_) {
        if (state.second == "更新失败") {
          hasFailure = true;
          break;
        }
      }
      resumeAvailable_ = false;
      cancelButton_->hide();
      progressPanel_->show();
      completionLabel_->show();
      completionLabel_->setText(hasFailure ? "头信息更新失败" : "头信息更新完成");
      completionLabel_->setStyleSheet(hasFailure
          ? "color:#dc2626;font-weight:600;padding:6px 4px;"
          : "color:#16a34a;font-weight:600;padding:6px 4px;");
      QFile::remove(AppPaths::taskProgressPath());
      refreshWorkspaceAfterTask();
      taskKind_ = TaskKind::FileCrypto;
      return;
    }
    setBusy(false);
    taskStateLabel_->hide();
    updateFileCounts();
    fileCountLabel_->hide();
    bool hasFailure = false;
    for (const auto& state : fileStates_) {
      if (state.second == "失败" || state.second == "解密失败") {
        hasFailure = true;
        break;
      }
    }
    completionLabel_->setVisible(!cancelRequested_.load());
    if (!cancelRequested_.load() && hasFailure) {
      completionLabel_->setText(lastEncrypt_ ? "加密失败" : "解密失败");
      completionLabel_->setStyleSheet("color:#dc2626;font-weight:600;padding:6px 4px;");
    } else if (!cancelRequested_.load()) {
      const int checkSize = completionLabel_->fontMetrics().height();
      completionLabel_->setText(QString("%1 <img src=':/icons/ico/status/check-ok.ico' width='%2' height='%2'>")
          .arg(lastEncrypt_ ? "加密完成" : "解密完成").arg(checkSize));
      completionLabel_->setStyleSheet("color:#16a34a;font-weight:600;padding:6px 4px;");
    }
    if (!cancelRequested_.load()) QFile::remove(AppPaths::taskProgressPath());
    if (cancelRequested_.load() && !taskFiles_.isEmpty() && taskCompleted_ < taskFiles_.size()) {
      resumeAvailable_ = true;
      saveTaskProgress(AppPaths::taskProgressPath());
      cancelButton_->setIcon(QIcon(":/icons/ico/controls/continue.ico"));
      cancelButton_->setToolTip("继续");
      cancelButton_->setEnabled(true);
      cancelButton_->show();
      progressPanel_->show();
    } else {
      resumeAvailable_ = false;
      cancelButton_->setIcon(QIcon(":/icons/ico/controls/pause.ico"));
      cancelButton_->setToolTip("暂停");
      cancelButton_->setEnabled(false);
      cancelButton_->hide();
      progressPanel_->setVisible(taskKind_ == TaskKind::FileCrypto);
    }
    if (resumeAvailable_) {
      taskStateLabel_->setText("已暂停");
      taskStateLabel_->show();
    } else {
      taskStateLabel_->hide();
    }
    if (!cancelRequested_.load() && !hasFailure) refreshWorkspaceAfterTask();
  });
  taskAutosaveTimer_ = new QTimer(this);
  taskAutosaveTimer_->setInterval(2000);
  connect(taskAutosaveTimer_, &QTimer::timeout, this, [this] {
    if (busy_ && taskDirty_) {
      if (saveTaskProgress(AppPaths::taskProgressPath())) taskDirty_ = false;
    }
  });
  refreshPasswords();
  loadSettings();
  updatePager();
  QTimer::singleShot(0, this, [this] { fitColumnsToViewport(); });
}

void FileWorkspace::refreshPasswords() {
  passwordIndex_ = PasswordService::fingerprintIndex();
  const QStringList availableFiles = PasswordService::listFiles();
  for (int index = selectedPasswordPaths_.size() - 1; index >= 0; --index) {
    const QString selected = QDir::cleanPath(selectedPasswordPaths_.at(index));
    bool available = false;
    for (const QString& candidate : availableFiles) {
      if (selected.compare(QDir::cleanPath(candidate), Qt::CaseInsensitive) == 0) {
        available = true;
        break;
      }
    }
    if (!available) selectedPasswordPaths_.removeAt(index);
  }
  updatePasswordSelectionText();
}

void FileWorkspace::updatePasswordSelectionText() {
  for (int index = selectedPasswordPaths_.size() - 1; index >= 0; --index) {
    if (!QFileInfo::exists(selectedPasswordPaths_.at(index)))
      selectedPasswordPaths_.removeAt(index);
  }
  if (selectedPasswordPaths_.isEmpty()) {
    if (passwordCombo_->count() == 0) passwordCombo_->addItem("选择密码文件（可多选）");
    passwordCombo_->setItemText(0, "选择密码文件（可多选）");
    passwordCombo_->setCurrentIndex(0);
    passwordCombo_->setToolTip("选择密码文件（可多选）");
    return;
  }
  QStringList names;
  for (const QString& path : selectedPasswordPaths_) names.append(QFileInfo(path).fileName());
  const QString displayText = names.size() > 1
      ? QString("%1 等%2项").arg(names.constFirst()).arg(names.size())
      : names.constFirst();
  const int textWidth = qMax(0, passwordCombo_->width() - 44);
  const QString elidedText = passwordCombo_->fontMetrics().elidedText(
      displayText, Qt::ElideRight, textWidth);
  if (passwordCombo_->count() == 0) passwordCombo_->addItem(displayText);
  passwordCombo_->setItemText(0, elidedText);
  passwordCombo_->setCurrentIndex(0);
  passwordCombo_->setToolTip(names.join("\n"));
}

void FileWorkspace::loadSettings() {
  QSettings settings;
  workspaceSplitter_->restoreState(settings.value("FileEncryption/WorkspaceSplitterV2").toByteArray());
  contentSplitter_->restoreState(settings.value("FileEncryption/ContentSplitterV3").toByteArray());
  setControlsCollapsed(settings.value("FileEncryption/ControlsCollapsed", false).toBool());
  algorithmCombo_->setCurrentIndex(qBound(0, settings.value("FileEncryption/Algorithm", 0).toInt(), 1));
  QString suffix = settings.value("FileEncryption/Suffix", ".enc2").toString();
  if (suffix.isEmpty()) suffix = ".enc2";
  if (suffixCombo_->findText(suffix) < 0) suffixCombo_->addItem(suffix);
  suffixCombo_->setCurrentText(suffix);
  {
    const QSignalBlocker overwriteBlocker(overwriteCheck_);
    const QSignalBlocker recursiveBlocker(recursiveCheck_);
    overwriteCheck_->setChecked(true);
    recursiveCheck_->setChecked(true);
  }
  randomNameCheck_->setChecked(settings.value("FileEncryption/RandomName", false).toBool());
  const int savedPageSize = settings.value("FileEncryption/PageSize", 100).toInt();
  const int pageIndex = pageSizeCombo_->findData(savedPageSize);
  if (pageIndex >= 0) pageSizeCombo_->setCurrentIndex(pageIndex);
  selectedPasswordPaths_ = settings.value("FileEncryption/PasswordFiles").toStringList();
  if (selectedPasswordPaths_.isEmpty()) {
    const QString legacyPath = settings.value("FileEncryption/PasswordFile").toString();
    if (!legacyPath.isEmpty()) selectedPasswordPaths_.append(legacyPath);
  }
  refreshPasswords();
  Logger::writeInternal(QString("Loaded file encryption settings: algorithm=%1 suffix=%2 overwrite=%3 recursive=%4 random=%5 pageSize=%6 password=%7")
      .arg(algorithmCombo_->currentIndex()).arg(suffixCombo_->currentText())
      .arg(overwriteCheck_->isChecked()).arg(recursiveCheck_->isChecked())
      .arg(randomNameCheck_->isChecked()).arg(pageSize_).arg(selectedPasswordPaths_.join(";")));
}

void FileWorkspace::saveSettings() {
  QSettings settings;
  settings.setValue("FileEncryption/WorkspaceSplitterV2", workspaceSplitter_->saveState());
  settings.setValue("FileEncryption/ContentSplitterV3", contentSplitter_->saveState());
  settings.setValue("FileEncryption/ControlsCollapsed", controlsCollapsed_);
  settings.setValue("FileEncryption/Algorithm", algorithmCombo_->currentIndex());
  settings.setValue("FileEncryption/Suffix", suffixCombo_->currentText().trimmed());
  settings.setValue("FileEncryption/Overwrite", true);
  settings.setValue("FileEncryption/Recursive", true);
  settings.setValue("FileEncryption/RandomName", randomNameCheck_->isChecked());
  settings.setValue("FileEncryption/PageSize", pageSize_);
  settings.setValue("FileEncryption/PasswordFiles", selectedPasswordPaths_);
  settings.sync();
  Logger::writeInternal(QString("Saved file encryption settings: algorithm=%1 suffix=%2 overwrite=%3 recursive=%4 random=%5 pageSize=%6 password=%7")
      .arg(algorithmCombo_->currentIndex()).arg(suffixCombo_->currentText())
      .arg(overwriteCheck_->isChecked()).arg(recursiveCheck_->isChecked())
      .arg(randomNameCheck_->isChecked()).arg(pageSize_).arg(selectedPasswordPaths_.join(";")));
}

bool FileWorkspace::hasActiveTask() const {
  return busy_;
}

bool FileWorkspace::hasPreviewFiles() const {
  return !rowPaths_.isEmpty();
}

void FileWorkspace::applyPaths(const QStringList& paths) {
  if (busy_ || scanning_) return;
  for (const QString& path : paths) {
    QFileInfo info(path);
    if (!info.exists()) continue;
    const QString absolute = info.absoluteFilePath();
    if (!paths_.contains(absolute, Qt::CaseInsensitive)) paths_.append(absolute);
  }
  if (paths_.isEmpty()) return;
  scanning_ = true;
  scanCanceled_.store(false);
  optionsBox_->setEnabled(false);
  encryptButton_->setEnabled(false);
  decryptButton_->setEnabled(false);
  updateHeaderButton_->setEnabled(false);
  scanDialog_ = new QDialog(this);
  scanDialog_->setWindowTitle("加载文件");
  scanDialog_->setWindowModality(Qt::ApplicationModal);
  scanDialog_->setWindowOpacity(0.95);
  scanDialog_->resize(560, 180);
  auto* scanLayout = new QVBoxLayout(scanDialog_);
  scanLayout->setContentsMargins(20, 16, 20, 16);
  scanLayout->setSpacing(10);
  scanLabel_ = new QLabel(scanDialog_);
  scanLabel_->setAlignment(Qt::AlignCenter);
  scanLabel_->setWordWrap(true);
  scanLabel_->setTextFormat(Qt::RichText);
  scanLabel_->setMinimumWidth(500);
  scanLabel_->setText(
      "<div style='font-size:15px;font-weight:700;color:#0f172a;'>"
      "正在扫描文件并检测加密类型…</div>");
  scanBar_ = new QProgressBar(scanDialog_);
  scanBar_->setFixedHeight(qMax(8, scanBar_->fontMetrics().height() * 2 / 3));
  scanBar_->setRange(0, 0);
  scanBar_->setAlignment(Qt::AlignCenter);
  scanBar_->setMinimumWidth(300);
  scanLayout->addWidget(scanLabel_);
  scanLayout->addWidget(scanBar_);
  scanDialog_->show();
  const QStringList roots = paths_;
  const bool recursive = recursiveCheck_->isChecked();
  QThreadPool::globalInstance()->start([this, roots, recursive] {
    const QStringList files = discover(roots, recursive, [this] { return scanCanceled_.load(); });
    QStringList encryptedFiles;
    for (int index = 0; index < files.size(); ++index) {
      if (scanCanceled_.load()) {
        emit scanFinished({}, {});
        return;
      }
      if (EncryptTools::CryptoService::isWxEncryptedFile(files.at(index)))
        encryptedFiles.append(files.at(index));
      if (index % 25 == 0 || index + 1 == files.size())
        emit scanProgressChanged(index + 1, files.size(), files.at(index));
    }
    emit scanFinished(files, encryptedFiles);
  });
}

void FileWorkspace::refreshWorkspace() {
  if (busy_ || scanning_) return;
  refreshPasswords();
  if (paths_.isEmpty()) {
    refreshPasswordFileValidation();
    rebuildTable();
    appendLog("工作区为空，已刷新密码文件匹配信息。");
    return;
  }
  taskFiles_.clear();
  taskFileSizes_.clear();
  taskCompleted_ = 0;
  taskElapsedMs_ = 0;
  resumeAvailable_ = false;
  appendLog("正在重新扫描工作区并校验密码文件…");
  applyPaths({});
}

void FileWorkspace::onScanProgress(int scanned, int total, const QString& currentPath) {
  if (scanDialog_.isNull()) return;
  scanBar_->setRange(0, total);
  scanBar_->setValue(scanned);
  scanLabel_->setText(QString(
      "<div style='font-size:15px;font-weight:700;color:#0f172a;'>"
      "正在扫描文件并检测加密类型…</div>"
      "<div style='margin-top:6px;'>%1<br/>%2/%3</div>")
      .arg(currentPath.toHtmlEscaped()).arg(scanned).arg(total));
}

void FileWorkspace::onScanFinished(const QStringList& files, const QStringList& encryptedFiles) {
  scanning_ = false;
  if (!scanCanceled_.load()) {
    rowPaths_ = files;
    rebuildDisplayRows();
    encryptedFiles_.clear();
    decryptedFiles_.clear();
    updatedHeaderFiles_.clear();
    legacyHeaderFiles_.clear();
    fileStates_.clear();
    for (const QString& path : encryptedFiles) encryptedFiles_.insert(path);
    const QString suffix = suffixCombo_->currentText().trimmed();
    for (const QString& path : files) {
      if (!encryptedFiles_.contains(path) && hasEncryptionSuffix(path, suffix))
        decryptedFiles_.insert(path);
    }
    refreshPasswordFileValidation();
    currentPage_ = 0;
    rebuildTable();
    showLoadedFileCounts_ = true;
    updateFileCounts();
    progressPanel_->setVisible(!files.isEmpty());
    totalProgress_->hide();
    totalProgressLabel_->hide();
    taskStateLabel_->hide();
    completionLabel_->hide();
    appendLog(QString("工作区加载完成：总文件 %1，已加密 %2，未加密 %3。")
        .arg(files.size()).arg(encryptedFiles_.size()).arg(files.size() - encryptedFiles_.size()));
    fileCountLabel_->hide();
    if (!files.isEmpty()) recoverInterruptedTask(paths_);
  }
  QDialog* dialog = scanDialog_;
  scanDialog_ = nullptr;
  if (dialog) {
    dialog->close();
    dialog->deleteLater();
  }
  optionsBox_->setEnabled(true);
  encryptButton_->setEnabled(true);
  decryptButton_->setEnabled(true);
  updateHeaderButton_->setEnabled(true);
}

void FileWorkspace::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasUrls()) {
    event->acceptProposedAction();
    setStyleSheet("background:#eaf2ff;");
  }
}

void FileWorkspace::dropEvent(QDropEvent* event) {
  setStyleSheet({});
  QStringList paths;
  for (const QUrl& url : event->mimeData()->urls()) {
    if (url.isLocalFile()) paths.append(url.toLocalFile());
  }
  applyPaths(paths);
  event->acceptProposedAction();
}

void FileWorkspace::pastePaths() {
  const QMimeData* mimeData = QApplication::clipboard()->mimeData();
  if (!mimeData) return;
  QStringList paths;
  for (const QUrl& url : mimeData->urls()) {
    if (url.isLocalFile()) paths.append(url.toLocalFile());
  }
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
  if (!paths.isEmpty()) applyPaths(paths);
}

void FileWorkspace::importFiles() {
  if (busy_ || scanning_) return;
  const QStringList files = QFileDialog::getOpenFileNames(
      this, "导入文件", {}, "所有文件 (*.*)");
  if (!files.isEmpty()) applyPaths(files);
}

void FileWorkspace::setShortcuts(const QKeySequence& encrypt, const QKeySequence& decrypt,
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

void FileWorkspace::setControlsCollapsed(bool collapsed) {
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

void FileWorkspace::appendLog(const QString& message) {
  Logger::write(message);
  Logger::writeInternal("[UI] " + message);
}

void FileWorkspace::postLog(const QString& message) {
  appendLog(message);
}
