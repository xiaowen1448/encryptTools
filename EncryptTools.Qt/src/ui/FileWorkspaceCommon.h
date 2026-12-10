#include "FileWorkspace.h"
#include "CollapseButtonIcon.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QBrush>
#include <QColor>
#include <QCursor>
#include <QDir>
#include <QDirIterator>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSaveFile>
#include <QStandardItemModel>
#include <QScrollBar>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QSplitter>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTextEdit>
#include <QTime>
#include <QVBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QUuid>
#include <QThreadPool>
#include <QToolButton>
#include <QTimer>
#include <QMutex>
#include <QSemaphore>

#include <cmath>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "core/AppPaths.h"
#include "core/CryptoService.h"
#include "core/Logger.h"
#include "core/PasswordService.h"
#include "core/TaskProgress.h"

#include "FileWorkspaceUtils.h"

using namespace FileWorkspaceUtils;
