#include "ui/WorkspaceComboBoxStyle.h"

#include <QApplication>
#include <QComboBox>
#include <QStyleFactory>
#include <QStyleOptionComboBox>

#include <iostream>
#include <stdexcept>

namespace {

void verifyCombo(QComboBox& combo) {
  WorkspaceComboBoxStyle::apply(&combo);
  if (combo.style()->objectName() != "workspaceComboBoxStyle")
    throw std::runtime_error("combo box does not use the shared workspace style");
  if (combo.view()->style() != combo.style())
    throw std::runtime_error("popup view does not use the combo box style");
  if (combo.style()->styleHint(QStyle::SH_ComboBox_Popup))
    throw std::runtime_error("combo box still uses a native popup");
}

}

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication application(argc, argv);
  QSize firstExpectedSize;
  QRect firstArrowRect;
  for (const QString& styleName : {"windowsvista", "fusion"}) {
    QStyle* platformStyle = QStyleFactory::create(styleName);
    if (!platformStyle) continue;
    QApplication::setStyle(platformStyle);
    QComboBox combo;
    combo.addItems({"first", "second"});
    verifyCombo(combo);
    QStyleOptionComboBox option;
    option.initFrom(&combo);
    const QRect arrowRect = combo.style()->subControlRect(
        QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, &combo);
    const QSize expectedSize = combo.style()->sizeFromContents(
        QStyle::CT_ComboBox, &option, QSize(100, 24), &combo);
    if (arrowRect.isEmpty() || expectedSize.isEmpty())
      throw std::runtime_error("shared combo box style has invalid geometry");
    if (styleName == "windowsvista") {
      firstExpectedSize = expectedSize;
      firstArrowRect = arrowRect;
    } else if (expectedSize != firstExpectedSize || arrowRect != firstArrowRect) {
      throw std::runtime_error("combo box geometry differs between platform styles");
    }
    combo.show();
    combo.showPopup();
    QApplication::processEvents();
    if (!combo.view()->isVisible())
      throw std::runtime_error("shared combo box popup did not open");
  }
  return 0;
}
