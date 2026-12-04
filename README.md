# encryptTools

跨平台文件加密与图片处理工作台，使用 `C++20 + Qt 6 + OpenSSL 3`，支持 Windows、Ubuntu/Linux 和 macOS。

## 主要功能

- 文件批量加密、解密，支持文件夹递归、覆盖原文件和随机文件名。
- 智能加密仅处理工作区中未加密的文件，已加密文件自动跳过。
- 大文件加解密支持分块断点续传，停止后可从上次完成的分块继续。
- 支持更新旧版加密文件头信息，仅迁移密码文件匹配的文件，不改变原算法、盐值和密文。
- AES-256-GCM、AES-256-CBC + HMAC-SHA256。
- 兼容读取旧版 `WXENC001` v1 至 v8 文件。
- 图片批量导入、原图/结果并排预览、预览缩放和保存输出。
- 支持像素化、密钥置乱、像素 XOR、分块置乱、Arnold 置乱和图标覆盖。
- 图片处理属于视觉混淆，不用于敏感数据的密码学加密。
- 密码文件支持新建、导入、重命名、修改密码、随机派生密码和多选 ZIP 导出。
- 兼容 `WXPWD005`、`WXPWD004`、`WXPWD003` 及旧版密码文件。
- 日志页面支持按日期、类型和关键词查看加密、解密、错误及系统记录。
- Ubuntu 支持从文件管理器拖入一个或多个文件、文件夹。
- 纯 C++ 桌面程序，不依赖 .NET SDK 或 .NET 运行时。

## 安全设计

- 默认 AES-256-GCM，PBKDF2-HMAC-SHA256 迭代次数 `600,000`。
- GCM 每个 4 MiB 分块使用独立随机 nonce，文件头、分块大小、明文长度和块序号均纳入认证。
- AES-256-CBC 使用 Encrypt-then-MAC，解密前先验证 HMAC-SHA256。
- 新文件使用 `WXENC001` v10 文件头，记录 KDF、明文长度、MIME 文件类型、标志位和认证头信息，并使用 HMAC-SHA256 保护完整头元数据；旧版文件可迁移到 v10，无需重新加密载荷。
- 文件加密和密码文件模块中的派生密钥在使用后通过 `OPENSSL_cleanse` 擦除。
- 新版 `.pwd` 使用 `WXPWD005` 格式，通过 AES-256-GCM 认证密码内容、长度、时间戳和密钥头。

> `.pwd` 文件本身包含解密所需信息，请像保管密码一样妥善保管，不要与加密文件一起公开传输。

## 环境要求

- CMake 3.16+
- C++20 编译器
  - Windows：Visual Studio 2022 MSVC
  - Linux：GCC 11+
  - macOS：Xcode Command Line Tools
- Qt 6.2+
- OpenSSL 3 开发包
- libarchive 开发包（密码文件 ZIP 导出）
- Ubuntu DEB 需要 `dpkg-deb`
- ZIP 输出需要 `zip` 或 Python 3
- 图标缩放优先使用 Python Pillow 或 ImageMagick，缺失时复制原始图标

项目版本号统一保存在根目录 `VERSION` 文件中。

## 手动构建与测试

```bash
cmake -S EncryptTools.Qt -B build-qt -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-qt --parallel
ctest --test-dir build-qt --output-on-failure
```

Windows 可使用：

```bat
cmake -S EncryptTools.Qt -B build-qt -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build-qt --config Release --parallel
ctest --build-config Release --test-dir build-qt --output-on-failure
```

## 打包

### Ubuntu / Linux

```bash
sudo apt install build-essential cmake qt6-base-dev libssl-dev libarchive-dev
chmod +x build-qt.sh
./build-qt.sh
```

输出目录：`publish/linux`

默认生成：

- `encryptTools_linux-x64.AppDir`
- `encryptTools_linux-x64.tar.gz`
- `encryptTools_linux-x64.zip`
- `encryptTools_linux-x64.deb`
- `SHA256SUMS`

常用参数：

```bash
PACKAGE_DEB=0 ./build-qt.sh
QT_ROOT_DIR=/path/to/Qt/6.8.2/gcc_64 ./build-qt.sh
CMAKE_EXTRA_ARGS="-DCMAKE_PREFIX_PATH=/path/to/Qt" ./build-qt.sh
```

ZIP 解压后进入 `encryptTools_linux-x64` 目录，运行：

```bash
./encryptTools
```

便携包已包含 Qt6 运行库和常用插件。

DEB 安装：

```bash
sudo apt install ./publish/linux/encryptTools_linux-x64.deb
```

DEB 安装到 `/usr/lib/encryptTools`，通过 `/usr/bin/encryptTools` 启动，并创建带图标的应用程序菜单入口。图标安装到 `/usr/share/icons/hicolor/`。

### Windows

```bat
build-qt.cmd
```

输出目录：`publish/windows`

- `encryptTools.exe`
- `encryptTools.zip`
- `encryptTools-setup.exe`（安装 Inno Setup 6 时生成）
- `SHA256SUMS`

脚本会自动运行 `windeployqt`。如 OpenSSL 不在 `PATH` 中，请设置：

```bat
set OPENSSL_ROOT_DIR=C:\OpenSSL-Win64
build-qt.cmd
```

### macOS

```bash
chmod +x build-qt-macos.sh
./build-qt-macos.sh
```

输出目录：`publish/macos`

- `encryptTools_macos_<arch>/encryptTools.app`
- `encryptTools_macos_<arch>.tar.gz`
- `encryptTools_macos_<arch>.pkg`
- `SHA256SUMS`

常用参数：

```bash
CREATE_DMG=1 ./build-qt-macos.sh
PACKAGE_PKG=0 ./build-qt-macos.sh
SIGN_IDENTITY="Developer ID Application: Your Name" ./build-qt-macos.sh
```

脚本会根据当前主机或 `RID` 设置 `CMAKE_OSX_ARCHITECTURES`，不会把同一主机架构重复打包成两个架构。

## 自动构建

仓库提供 GitHub Actions 工作流 `.github/workflows/build.yml`，自动构建并上传：

- Windows x64
- Linux x64
- macOS Intel
- macOS Apple Silicon

## 数据目录

- Windows：`%LOCALAPPDATA%\encryptTools`
- macOS：`~/Library/Application Support/encryptTools`
- Linux：`$XDG_DATA_HOME/encryptTools` 或 `~/.local/share/encryptTools`

密码文件和导入图标分别保存在数据目录的 `pwd`、`ico` 子目录；任务进度保存在数据目录的 `task-progress.json`。日志保存在程序安装目录的 `log` 子目录，可通过日志页面的“打开日志目录”直接访问。
