#pragma once

#include <functional>
#include <QLineEdit>
#include <QAction>

inline QAction* addPasswordVisibilityToggle(QLineEdit* edit) {
  edit->setEchoMode(QLineEdit::Password);
  auto* action = new QAction(QIcon(":/icons/eye-visible.svg"), "显示密码", edit);
  action->setCheckable(true);
  action->setToolTip("显示密码");
  edit->addAction(action, QLineEdit::TrailingPosition);
  edit->setStyleSheet(
      "QLineEdit { padding: 6px 30px 6px 8px; border: 1px solid #cbd5e1; "
      "border-radius: 6px; background: #ffffff; }"
      "QLineEdit:focus { border-color: #40a7e3; }");
  QObject::connect(action, &QAction::toggled, edit, [action, edit](bool visible) {
    edit->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
    action->setIcon(QIcon(visible ? ":/icons/eye-hidden.svg" : ":/icons/eye-visible.svg"));
    action->setText(visible ? "隐藏密码" : "显示密码");
    action->setToolTip(action->text());
  });
  return action;
}

inline QAction* addRandomAction(QLineEdit* edit, const QString& tooltip,
                                const std::function<void()>& generate) {
  auto* action = new QAction(QIcon(":/icons/ico/actions/random.ico"), tooltip, edit);
  action->setToolTip(tooltip);
  edit->addAction(action, QLineEdit::TrailingPosition);
  const int rightPadding = edit->actions().size() > 1 ? 60 : 30;
  edit->setStyleSheet(
      QString("QLineEdit { padding: 6px %1px 6px 8px; border: 1px solid #cbd5e1; ")
          .arg(rightPadding) +
      "border-radius: 6px; background: #ffffff; }"
      "QLineEdit:focus { border-color: #40a7e3; }");
  QObject::connect(action, &QAction::triggered, edit, generate);
  return action;
}

