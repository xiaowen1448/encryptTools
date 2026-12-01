# encryptTools

跨平台文件加密与图片处理工作台，使用 `C# + Avalonia + .NET 8`，支持 Windows、Ubuntu/Linux 和 macOS。

## 程序页面

### 文件加密

![文件加密工作区](docs/images/file-workspace.png)

- 批量添加文件、文件夹或粘贴路径。
- 支持 AES-256-GCM、AES-256-CBC + HMAC-SHA256。
- 支持覆盖加密、递归目录、随机文件名和任务取消。
- Windows 支持勾选“加密为 EXE”，将文件流式封装为独立可执行解密器。
- 三段式布局，工具栏、文件列表和日志区可拖动调整大小。

### 图片加密

![图片加密工作区](docs/images/image-workspace.png)

- 图片批量导入、原图/结果并排预览、缩放和保存输出。
- 支持像素化、密钥置乱、像素 XOR、分块置乱、Arnold 置乱和图标覆盖。
- 图片处理属于视觉混淆，不用于敏感数据的密码学加密。

## 主要功能

- 左侧菜单切换文件、图片、日志和密码文件管理。
- 密码文件支持新建、导入、重命名、修改密码、随机派生新密码和多选 ZIP 导出。
- 日志页面支持按日期、类型和关键词查看加密、解密、错误及系统记录。
- 白底黑字日志区，悬停不变色；运行日志自动保存到程序目录 `log`。
- 批量任务在后台线程执行，避免界面卡死。
- 单次导入超过 200 个文件时弹出确认，避免一次性加载过多文件。
- 停止任务使用独立取消令牌，取消后及时释放按钮和界面。
- Windows 自定义标题栏支持拖动和最大化后还原拖动。
- 单文件发布，Windows/Linux 不依赖额外 DLL；macOS 仅保留必要原生 `dylib`。

## 安全设计

- 默认 AES-256-GCM，PBKDF2-HMAC-SHA256 迭代次数 `600,000`。
- GCM 每个 4 MiB 分块使用独立随机 nonce，文件头、分块大小、明文长度和块序号均纳入认证。
- AES-256-CBC 使用 Encrypt-then-MAC，解密前先验证 HMAC-SHA256。
- 新文件格式为 `WXENC001` v3，兼容读取旧版 v1/v2 文件。
- 派生密钥在使用后通过 `CryptographicOperations.ZeroMemory` 擦除。
- 新版 `.pwd` 使用 `WXPWD004` 格式，通过 AES-256-GCM 保护文件内密码内容。

> `.pwd` 文件本身包含解密所需信息，请像保管密码一样妥善保管，不要与加密文件一起公开传输。

## 环境要求

- .NET 8 SDK
- Windows 安装包需要 Inno Setup 6
- macOS 安装包需要 Xcode Command Line Tools（`pkgbuild`）
- Ubuntu DEB 需要 `dpkg-deb`

## 构建与运行

### Windows

```bat
build.cmd
```

输出目录：

- `publish\windows\encryptTools.exe`
- `publish\windows\EncryptTools.GcmCli.exe`
- `publish\windows\encryptTools.zip`
- `publish\windows\encryptTools-setup.exe`

安装器默认安装到 `%LOCALAPPDATA%\Programs\encryptTools`，创建开始菜单快捷方式，可选桌面快捷方式。
`encryptTools-setup.exe` 是独立自解压安装包，可单独分发，不依赖 `encryptTools.zip`；ZIP 仅作为便携版压缩包。

### Ubuntu / Linux

```bash
chmod +x build-ubuntu.sh
SELF_CONTAINED=true ./build-ubuntu.sh
```

输出目录：`publish\linux`

默认生成：

- `encryptTools` 单文件程序
- `encryptTools_linux-x64.AppDir`
- `encryptTools_linux-x64.tar.gz`
- `encryptTools_linux-x64.deb`

DEB 安装到 `/usr/lib/encryptTools`，通过 `/usr/bin/encryptTools` 启动，并创建应用菜单快捷方式。

### macOS

```bash
chmod +x build-macos.sh
SELF_CONTAINED=true ./build-macos.sh
```

输出目录：`publish\macos`

默认生成：

- `encryptTools.app`
- `encryptTools_macos_<arch>.tar.gz`
- `encryptTools_macos_<arch>.pkg`

PKG 安装到 `/Applications`。可通过 `SIGN_IDENTITY` 配置应用和安装包签名。

## 命令行工具

文件加解密：

```bash
EncryptTools.GcmCli --encrypt --input plain.bin --output plain.bin.enc2 --password-file password.txt
EncryptTools.GcmCli --decrypt --input plain.bin.enc2 --output restored.bin --password-file password.txt
```

密码文件：

```bash
EncryptTools.GcmCli --encrypt-pwd --output secret.pwd --password-file password.txt
EncryptTools.GcmCli --decrypt-pwd --input secret.pwd
```

## 日志

程序运行时自动在可执行文件目录创建 `log` 文件夹，按日期保存：

```text
log/encryptTools-YYYYMMDD.log
```

日志包含任务发现、算法参数、GCM 分块、CBC 完整性校验、输出大小和异常信息，不记录密码或密钥。
