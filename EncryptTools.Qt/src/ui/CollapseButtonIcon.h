#pragma once

#include <QIcon>
#include <QPixmap>
#include <QTransform>

inline constexpr int kNavigationCollapseButtonWidth = 17;
inline constexpr int kNavigationCollapseButtonHeight = 72;
inline constexpr int kWorkspaceCollapseButtonWidth = 88;
inline constexpr int kWorkspaceCollapseButtonHeight = 17;

inline QIcon collapseButtonIcon(bool expanded, bool horizontal) {
  QPixmap pixmap(":/icons/arrow-left.svg");
  if (pixmap.isNull()) return {};
  pixmap = pixmap.scaled(17, 17, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  const int angle = horizontal ? (expanded ? 0 : 180) : (expanded ? 90 : -90);
  return QIcon(pixmap.transformed(QTransform().rotate(angle)));
}
