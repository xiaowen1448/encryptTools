# ICO 图标库

本目录集中管理项目使用的 `.ico` 图标，按用途分类。

## 目录规范

- `controls/`：界面控件图标，如放大、缩小。
- `file-types/`：文件类型图标，如普通文件、文件夹。
- `status/`：状态图标，如锁定、解锁、完成对号。

## 命名规范

统一使用小写英文和连字符，例如 `zoom-in.ico`、`check-ok.ico`、`locked.ico`。

## 资源引用

图标通过 `resources.qrc` 注册，代码中使用 `:/icons/ico/<分类>/<文件名>` 引用。
