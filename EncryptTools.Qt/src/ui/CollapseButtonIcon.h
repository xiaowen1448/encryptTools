#pragma once

#include <QIcon>
#include <QPixmap>
#include <QTransform>

inline QIcon collapseButtonIcon(bool expanded, bool horizontal) {
  QPixmap pixmap(":/icons/ico/controls/collapse.ico");
  if (pixmap.isNull()) return {};
  pixmap = pixmap.scaled(16, 16, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  const int angle = horizontal ? (expanded ? 0 : 180) : (expanded ? 90 : -90);
  return QIcon(pixmap.transformed(QTransform().rotate(angle)));
}
