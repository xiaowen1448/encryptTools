#pragma once

#include <QAbstractItemView>
#include <QComboBox>
#include <QProxyStyle>
#include <QScopedPointer>
#include <QStyleFactory>

namespace WorkspaceComboBoxStyle {

class Style : public QProxyStyle {
public:
  Style() : QProxyStyle(QStyleFactory::create("Fusion")), fusion_(baseStyle()) {
    setObjectName("workspaceComboBoxStyle");
  }

  int styleHint(StyleHint hint, const QStyleOption* option = nullptr,
                const QWidget* widget = nullptr, QStyleHintReturn* returnData = nullptr) const override {
    if (hint == QStyle::SH_ComboBox_Popup) return false;
    return fusion_->styleHint(hint, option, widget, returnData);
  }

private:
  QScopedPointer<QStyle> fusion_;
};

inline void apply(QComboBox* combo) {
  if (!combo || combo->style()->objectName() == "workspaceComboBoxStyle") return;
  auto* style = new Style();
  style->setParent(combo);
  combo->setStyle(style);
  combo->view()->setStyle(style);
  combo->ensurePolished();
  combo->view()->ensurePolished();
}

}
