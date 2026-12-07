<img width="1645" height="1016" alt="密码文件" src="https://github.com/user-attachments/assets/75578313-c83b-40fa-a9fc-7b9f49e815ac" /><img width="1650" height="1044" alt="加密文件头信息" src="https://github.com/user-attachments/assets/91b38121-1d0d-4626-af22-e418c73e1f65" /><img width="1834" height="1080" alt="ScreenShot_2026-12-06_170215_172" src="https://github.com/user-attachments/assets/7014f8f4-c2cc-4eee-b4aa-388d8ea582e5" /><img width="1834" height="1080" alt="文件工作区折叠按钮区" src="https://github.com/user-attachments/assets/99818056-9e05-475d-95cc-0d023befafdc" />
# encryptTools

跨平台文件加密与图片处理工作台，使用 `C++20 + Qt 6 + OpenSSL 3` 开发，支持 Windows、Ubuntu/Linux 和 macOS。

当前版本：`4.5.3`，版本号统一维护在根目录 [`VERSION`](VERSION) 文件中。

## 1. 项目简介

encryptTools 是一个纯 C++ 桌面应用程序，主要提供：

- 批量文件加密与解密。
- 大文件分块处理、断点续传和任务进度恢复。
- 密码文件创建、导入、修改、随机派生和 ZIP 导出。
- 图片像素置乱、像素化、图标覆盖和解密还原。
- 运行日志、内部日志、任务告警和故障诊断信息。
- Windows、Ubuntu/Linux、macOS 三平台构建与打包。

程序不依赖 .NET SDK 或 .NET 运行时，也不需要本地数据库服务。用户数据以文件形式保存，界面配置使用 Qt 的 `QSettings` 管理。

## 2. 功能特性

### 2.1 文件工作区

- 支持单个文件、多个文件和文件夹。
- 支持从文件管理器拖入文件或文件夹。
- 支持从剪贴板读取文本路径，以及资源管理器中复制的多个文件。
- 支持递归处理子目录。
- 支持覆盖原文件、自定义输出后缀和随机文件名。
- 支持 AES-256-GCM、AES-256-CBC + HMAC-SHA256。
- 通过文件头识别加密文件，不依赖扩展名。
- 已加密文件可以跳过，也可以明确选择二次加密。
- 支持暂停、继续和关闭程序后的任务恢复。
- 文件列表支持列排序、右键复制和打开文件所在目录。
- 任务结束后保留文件完成进度，便于核对处理结果。

### 2.2 图片工作区

- 支持批量导入图片。
- 支持粘贴文件、多行路径和 `file://` 路径，并可通过 `Ctrl+V` 快速加载。
- 支持原图与处理结果并排预览。
- 加密、解密和保存输出时在页面底部显示处理进度。
- 支持图标覆盖、不可逆马赛克、密钥置乱、像素 XOR、分块置乱、Arnold 猫变换。
- 图标覆盖为图片加密默认模式，支持图标乱序化和可拖动透明度设置。
- 块大小与图标块大小合并设置，支持 `8×8` 至 `256×256`。
- 支持导入自定义图标文件或图标目录。
- 处理结果保存到原图片目录的 `output` 子目录。
- 图标遮挡时压缩保存原始图片数据，显著减小内嵌元数据；加密结果不再生成 `.encmeta.json` 文件。
- 解密时直接拖入加密 PNG 即可自动识别，无需旁置元数据；旧版图片仍支持通过同名 `.encmeta.json` 识别。

> 图片处理主要用于视觉混淆、隐私遮挡和图像效果处理，不应视为敏感数据的密码学加密方案。重要文件请使用文件加密功能。

### 2.3 密码文件

- 支持创建密码文件。
- 支持导入 `.pwd` 文件和 ZIP 压缩包。
- 支持修改文件内密码、重命名、删除和刷新列表。
- 支持生成随机密码和随机文件名。
- 支持多选导出为 ZIP。
- 兼容 `WXPWD005`、`WXPWD004`、`WXPWD003` 及旧版密码文件。

### 2.4 日志与诊断

- 日志页面支持按日期、类型和关键词查看。
- 支持直接打开日志目录。
- 区分运行日志和程序内部日志。
- 记录启动版本、Qt 版本、操作系统、PID、程序路径和退出状态。
- 记录 Qt 警告、严重错误、致命错误和未捕获异常。
- 清空文件列表时同步清空当前日志显示区域，但不会删除磁盘日志文件。

## 3. 界面与交互

程序主界面分为四个主要区域：

1. 左侧菜单区。
2. 右侧上方按钮与配置区。
3. 中部文件或图片工作区。
4. 底部日志区。

各区域之间支持拖动调整大小，程序会记住窗口位置、大小和分隔条布局。

### 3.1 文件加密操作

1. 将文件、文件夹或剪贴板路径添加到工作区。
2. 选择密码文件。
3. 选择算法、输出后缀和处理选项。
4. 点击“开始加密”。

当工作区同时包含已加密和未加密文件时，程序会弹出选择窗体：

- **全部加密**：未加密文件正常加密，已加密文件再增加一层加密。
- **跳过已加密的文件**：仅处理未加密文件。
- **取消**：不执行任务。

### 3.2 文件解密操作

1. 添加需要解密的文件或文件夹。
2. 选择与加密时对应的密码文件。
3. 点击“开始解密”。

解密只会处理带有合法加密文件头的文件，普通文件会自动跳过。多重加密文件会逐层解密。

### 3.3 暂停与继续

- “暂停”按钮只在任务运行期间显示。
- 点击暂停后，按钮变为“继续”。
- 继续任务时，程序会从最后一个已完成的分块或文件继续。
- 任务完成后，“暂停”和“继续”按钮自动隐藏。

### 3.4 进度显示

- 总进度条显示综合百分比。
- 进度文本显示已处理文件数、总文件数和预计剩余时间。
- 列表中的每个文件显示独立进度。
- 跳过文件不计入实际加密/解密字节进度。

### 3.5 文件列表操作

- 单击列标题可按该列升序或降序排序。
- 任务运行中暂不支持排序，避免索引错位。
- 右键菜单支持复制显示内容、复制整行和打开文件目录。
- 双击已加密文件可查看文件头详细信息。

### 3.6 关闭与启动提示

- 关闭程序时，如果存在未完成任务或文件列表，会提示选择：
  - 保存进度并退出。
  - 不保存并退出。
  - 取消。
- 启动时如果检测到上次保存的任务进度，会提示选择：
  - 加载上次进度。
  - 不加载。

## 4. 快速开始

### 4.1 Windows

下载发布包中的安装程序：

```text
encryptTools-setup.exe
```

安装后从开始菜单或桌面快捷方式启动。

也可以直接运行便携版：

```text
encryptTools.exe
```

便携版无需安装，但需要将同目录下的 Qt 运行库和插件目录一起保留。

### 4.2 Ubuntu / Linux

使用 DEB 包安装：

```bash
sudo apt install ./encryptTools_linux-x64.deb
```

安装后从应用程序菜单启动，或执行：

```bash
encryptTools
```

也可以使用便携版：

```bash
unzip encryptTools_linux-x64.zip
cd encryptTools_linux-x64
./encryptTools
```

### 4.3 macOS

打开 PKG 安装包，按提示将 `encryptTools.app` 安装到 `Applications`。

也可以直接解压 `.tar.gz` 或挂载 `.dmg` 后运行 `encryptTools.app`。

## 5. 详细使用说明

### 5.1 准备密码文件

首次使用建议先进入“管理密码文件”：

1. 点击“新建密码文件”。
2. 选择随机生成或手动输入密码。
3. 输入文件名并保存。
4. 返回文件工作区，在“密码文件”下拉框中选择该文件。

密码文件是解密的重要凭据。程序不会把密码明文保存到配置文件中，但 `.pwd` 文件本身包含解密所需信息，应像保管密码一样妥善保管。

### 5.2 添加处理文件

支持以下方式：

- 拖入一个或多个文件。
- 拖入文件夹。
- 点击“粘贴路径和文件”，读取剪贴板中的路径或复制的文件列表。
- 将文本路径复制到剪贴板后粘贴。

添加文件夹时，是否递归处理由“递归子目录”选项控制。

### 5.3 加密选项说明

| 选项 | 说明 |
| --- | --- |
| 密码文件 | 加密时用于派生密钥，解密时用于匹配密码 |
| 算法 | AES-256-GCM 或 AES-256-CBC + HMAC-SHA256 |
| 后缀 | 加密输出文件的扩展名，默认 `.enc2` |
| 覆盖原文件 | 加密成功后删除源文件；解密时替换原文件 |
| 递归子目录 | 处理文件夹时包含子目录 |
| 随机文件名 | 使用随机 UUID 作为输出文件名 |

### 5.4 大文件与断点续传

文件加密采用分块处理，默认分块大小为 `4 MiB`。

暂停或程序异常退出后，程序可能保留以下临时文件：

- `.encrypting.tmp`
- `.decrypting.tmp`

这些临时文件用于断点续传。继续任务时，程序会校验临时文件与原始文件是否匹配，匹配后从已完成的分块继续。

如果临时文件损坏或与源文件不匹配，程序会清理临时文件并重新处理该文件。

### 5.5 图片处理流程

1. 进入“图片加密”。
2. 点击“选择图片”或拖入图片。
3. 选择密码文件。
4. 选择处理模式和块大小，拖动滑块调整图标覆盖透明度。
5. 点击“开始加密”或“开始解密”。
6. 处理完成后点击“保存输出”。

图片输出默认保存在：

```text
原图片目录/output/
```

### 5.6 日志查看

进入“日志查看”后：

- 通过日期下拉框选择日志文件。
- 通过搜索框过滤关键词。
- 点击“打开日志目录”直接打开日志文件夹。

运行日志和内部日志分开保存，排查崩溃、认证失败、权限不足和任务异常时应优先查看内部日志。

## 6. 数据目录与配置

### 6.1 目录说明

| 数据 | 保存位置 |
| --- | --- |
| 密码文件 | 程序目录下的 `pwd` |
| 导入图标 | 程序目录下的 `ico` |
| 运行日志 | 程序目录下的 `log/encryptTools-yyyyMMdd.log` |
| 内部日志 | 程序目录下的 `log/internal-yyyyMMdd.log` |
| 任务进度 | 用户数据目录下的 `task-progress.json` |

用户数据目录：

- Windows：`%LOCALAPPDATA%\encryptTools`
- macOS：`~/Library/Application Support/encryptTools`
- Linux：`$XDG_DATA_HOME/encryptTools` 或 `~/.local/share/encryptTools`

程序目录是指可执行文件所在目录：

- Windows 便携版：`encryptTools.exe` 所在目录。
- Windows 安装版：默认 `%LOCALAPPDATA%\Programs\encryptTools`。
- Linux 便携版：`encryptTools` 可执行文件所在目录。
- DEB 安装版：通常为 `/usr/lib/encryptTools`。
- macOS：`encryptTools.app/Contents/MacOS`。

> 如果程序安装在系统只读目录或普通用户无写权限的目录中，`pwd`、`ico`、`log` 可能无法创建。此时建议使用便携版，或为安装目录配置相应写权限。

### 6.2 界面与任务配置

程序使用 `QSettings` 保存：

- 窗口位置和大小。
- 窗口最大化状态。
- 菜单区与内容区分隔条大小。
- 文件工作区各分隔条大小。
- 图片工作区分隔条大小。
- 加密算法、后缀、覆盖模式、递归和随机文件名选项。

### 6.3 任务进度文件

任务进度使用 JSON 保存，主要记录：

- 处理模式：加密或解密。
- 文件列表和文件大小。
- 每个文件的当前状态和进度。
- 已生成但尚未完成的输出文件路径。
- 已经完成的文件数量。
- 已耗时时间和密码文件路径。

关闭程序时选择“保存进度并退出”，下次启动即可选择“加载上次进度”。

## 7. 项目架构

### 7.1 技术栈

| 层级 | 技术 |
| --- | --- |
| 语言 | C++20 |
| GUI | Qt 6 Widgets |
| 并发 | Qt Concurrent / QThreadPool |
| 加密 | OpenSSL 3 libcrypto |
| 压缩 | libarchive |
| 构建 | CMake |
| 配置 | QSettings |
| 任务进度 | JSON + QFile |
| 打包 | Inno Setup、dpkg-deb、pkgbuild、tar、zip |

### 7.2 目录结构

```text
encryptTools/
├── EncryptTools.Qt/
│   ├── CMakeLists.txt
│   ├── resources/
│   │   ├── icons/
│   │   ├── app.ico
│   │   ├── app.rc
│   │   └── resources.qrc
│   ├── src/
│   │   ├── main.cpp
│   │   ├── core/
│   │   │   ├── AppPaths.cpp
│   │   │   ├── CryptoService.cpp
│   │   │   ├── CryptoUtils.cpp
│   │   │   ├── ImageEffects.cpp
│   │   │   ├── Logger.cpp
│   │   │   ├── PasswordFile.cpp
│   │   │   ├── PasswordService.cpp
│   │   │   └── TaskProgress.cpp
│   │   └── ui/
│   │       ├── MainWindow.cpp
│   │       ├── FileWorkspace.cpp
│   │       ├── ImageWorkspace.cpp
│   │       ├── LogWorkspace.cpp
│   │       ├── PasswordManager.cpp
│   │       └── CreatePasswordDialog.cpp
│   └── tests/
├── installer/windows/
├── docs/images/
├── build-qt.cmd
├── build-qt.sh
├── build-qt-macos.sh
├── VERSION
└── README.md
```

### 7.3 核心模块

| 模块 | 职责 |
| --- | --- |
| `main.cpp` | 程序入口、应用信息、目录初始化、日志安装和未捕获异常处理 |
| `MainWindow` | 主窗口、菜单导航、工作区切换、窗口状态和布局记忆 |
| `FileWorkspace` | 文件列表、加密解密任务、暂停继续、进度、排序和右键菜单 |
| `ImageWorkspace` | 图片导入、效果处理、预览、图标覆盖和输出保存 |
| `LogWorkspace` | 日志文件列表、关键词过滤和日志目录打开 |
| `PasswordManager` | 密码文件新建、导入、修改、删除和导出 |
| `CreatePasswordDialog` | 密码复杂度校验、随机密码和文件名生成 |
| `CryptoService` | 文件头解析、加解密、断点续传、旧版文件头迁移 |
| `CryptoUtils` | AES、HMAC、PBKDF2、随机数和密钥擦除 |
| `PasswordFile` | 新旧 `.pwd` 文件格式解析与保存 |
| `PasswordService` | 密码文件发现、指纹、组合密码和校验 |
| `ImageEffects` | 图片像素变换、图标覆盖和元数据序列化 |
| `TaskProgress` | ETA 估算、文件/数据综合进度计算 |
| `AppPaths` | 程序目录、用户数据目录和资源目录管理 |
| `Logger` | 运行日志、内部日志和 Qt 消息处理 |

### 7.4 并发模型

文件加解密和图片处理不会直接阻塞界面线程。

```text
界面线程
  └─ 创建任务快照
       └─ QThreadPool 工作线程
            ├─ 读取文件
            ├─ 加密/解密分块
            ├─ 更新进度回调
            └─ 通过 Qt 信号槽回到界面线程
```

主要机制：

- 使用 `QThreadPool` 执行耗时任务。
- 使用原子变量传递停止请求。
- 使用信号槽更新表格、进度条和日志。
- 进度回调按时间节流，避免高频刷新界面。
- 工作线程持有文件列表、密码信息和选项快照，避免界面修改造成数据竞争。

### 7.5 文件任务流程

```text
添加文件
  → 扫描文件夹
  → 识别加密文件头
  → 构建工作区列表
  → 用户选择密码和处理模式
  → 二次加密策略确认
  → 创建任务快照
  → 分块处理
  → 进度、ETA、日志更新
  → 完成、暂停或失败
  → 保存任务进度
```

## 8. 加密格式与安全设计

### 8.1 文件识别

加密文件使用固定 Magic Header：

```text
WXENC001
```

程序通过文件头而不是扩展名判断文件是否已加密，因此即使修改扩展名，也不会误判为普通文件。

### 8.2 算法

默认算法：

- AES-256-GCM。
- PBKDF2-HMAC-SHA256。
- 迭代次数：`600,000`。
- 分块大小：`4 MiB`。

GCM 模式：

- 每个分块使用独立随机 nonce。
- 文件头、分块大小、明文长度和块序号纳入认证。
- 密文被篡改时认证失败。

CBC 模式：

- AES-256-CBC。
- Encrypt-then-MAC。
- 解密前先验证 HMAC-SHA256。

### 8.3 文件头版本

- 新文件使用 `WXENC001` v10 文件头。
- 记录 KDF、明文长度、MIME 类型、标志位和认证头信息。
- 使用 HMAC-SHA256 保护完整头元数据。
- 兼容读取旧版 v1 至 v8 文件。
- 支持将旧版文件头迁移到 v10，无需重新加密载荷。

### 8.4 密钥擦除

文件加密和密码文件模块中的派生密钥在使用后通过 `OPENSSL_cleanse` 擦除，降低密钥在进程内存中残留的时间。

### 8.5 密码文件格式

新版 `.pwd` 使用 `WXPWD005` 格式：

- 使用 AES-256-GCM 认证密码内容。
- 认证长度、时间戳和密钥头。
- 密码不明文保存。

### 8.6 使用建议

- 不要将 `.pwd` 文件与加密文件一起公开传输。
- 密码文件丢失后，程序无法恢复加密文件。
- 重要文件建议保留额外备份。
- 图片处理结果不应作为高敏感数据的唯一保护手段。

## 9. 构建环境

### 9.1 依赖

- CMake 3.16+
- C++20 编译器
- Qt 6.2+
- OpenSSL 3 开发包
- libarchive 开发包

平台要求：

| 平台 | 编译器 | 额外工具 |
| --- | --- | --- |
| Windows | Visual Studio 2022 MSVC | Inno Setup 6（可选，用于安装包） |
| Ubuntu/Linux | GCC 11+ | dpkg-deb（可选，用于 DEB） |
| macOS | Xcode Command Line Tools | pkgbuild、macdeployqt |

## 10. 手动构建与测试

### 10.1 Linux / macOS

```bash
cmake -S EncryptTools.Qt -B build-qt \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=ON

cmake --build build-qt --parallel

ctest --test-dir build-qt --output-on-failure
```

### 10.2 Windows

```bat
cmake -S EncryptTools.Qt -B build-qt ^
  -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DBUILD_TESTING=ON

cmake --build build-qt --config Release --parallel

ctest --build-config Release --test-dir build-qt --output-on-failure
```

### 10.3 测试内容

| 测试 | 覆盖范围 |
| --- | --- |
| `app_paths_test` | 程序目录、用户数据目录和资源目录 |
| `logger_test` | 运行日志和内部日志写入 |
| `core_test` | 核心加解密和密码文件功能 |
| `image_test` | 图片效果与元数据 |
| `task_progress_test` | ETA 估算和综合进度 |
| `crypto_auth_test` | 认证、完整性和密码错误处理 |
| `crypto_resume_test` | 分块断点续传 |
| `crypto_header_update_test` | 旧版文件头迁移 |

## 11. 一键打包

### 11.1 Windows

```bat
build-qt.cmd
```

输出目录：

```text
publish/windows/
```

主要产物：

- `encryptTools.exe`
- `encryptTools.zip`
- `encryptTools-setup.exe`
- `SHA256SUMS`

如果 `windeployqt` 不在 `PATH` 中，可设置：

```bat
set QT_ROOT_DIR=C:\Qt\6.8.2\msvc2022_64
set OPENSSL_ROOT_DIR=C:\OpenSSL-Win64
build-qt.cmd
```

未安装 Inno Setup 6 时，脚本会跳过安装包生成，但不会影响便携版构建。

### 11.2 Ubuntu / Linux

```bash
sudo apt install build-essential cmake qt6-base-dev libssl-dev libarchive-dev
chmod +x build-qt.sh
./build-qt.sh
```

输出目录：

```text
publish/linux/
```

常用参数：

```bash
PACKAGE_DEB=0 ./build-qt.sh
QT_ROOT_DIR=/path/to/Qt/6.8.2/gcc_64 ./build-qt.sh
CMAKE_EXTRA_ARGS="-DCMAKE_PREFIX_PATH=/path/to/Qt" ./build-qt.sh
```

### 11.3 macOS

```bash
chmod +x build-qt-macos.sh
./build-qt-macos.sh
```

输出目录：

```text
publish/macos/
```

常用参数：

```bash
CREATE_DMG=1 ./build-qt-macos.sh
PACKAGE_PKG=0 ./build-qt-macos.sh
SIGN_IDENTITY="Developer ID Application: Your Name" ./build-qt-macos.sh
```

## 12. 自动构建

仓库提供 GitHub Actions 工作流：

```text
.github/workflows/build.yml
```

支持自动构建：

- Windows x64。
- Linux x64。
- macOS Intel。
- macOS Apple Silicon。

触发方式：

- 推送到 `main`。
- 推送版本标签 `v*`。
- Pull Request。
- 手动触发 workflow。

构建产物会上传到 GitHub Actions Artifact，默认保留 14 天。

## 13. 故障排查

### 13.1 找不到 Qt6

确认已安装 Qt 6，并设置 `CMAKE_PREFIX_PATH` 或 `QT_ROOT_DIR`。

Linux 示例：

```bash
cmake -S EncryptTools.Qt -B build-qt \
  -DCMAKE_PREFIX_PATH=/opt/Qt/6.8.2/gcc_64
```

### 13.2 找不到 OpenSSL 或 libarchive

Ubuntu：

```bash
sudo apt install libssl-dev libarchive-dev
```

macOS：

```bash
brew install openssl@3 libarchive
```

Windows 需要安装对应的开发包，并设置 `OPENSSL_ROOT_DIR`。

### 13.3 Windows 打包缺少 Qt 运行库

确认 `windeployqt.exe` 可用，或设置：

```bat
set QT_ROOT_DIR=C:\Qt\6.8.2\msvc2022_64
```

### 13.4 无法创建 pwd、ico 或 log 目录

程序目录可能没有写权限。建议：

- 使用便携版。
- 将程序安装到用户可写目录。
- 为系统安装目录配置适当权限。

### 13.5 任务暂停后无法继续

检查：

- 临时文件是否仍然存在。
- 源文件是否被移动、修改或删除。
- 密码文件是否仍可用。
- 任务进度 JSON 是否损坏。

内部日志中会记录断点校验和续传失败原因。

### 13.6 忘记密码或丢失密码文件

程序无法绕过加密算法恢复明文。请检查密码文件备份、密码管理器备份或其他安全存储位置。

### 13.7 解密失败

- 确认选择了正确的密码文件。
- 确认文件未被截断或篡改。
- 多重加密文件需要对应的多层密码文件。
- 旧版文件可尝试“更新头信息”后再解密。

## 14. 常见问题

### 14.1 为什么已经加密的文件还会被处理？

点击“开始加密”时，如果工作区中同时存在已加密和未加密文件，程序会要求选择处理方式。选择“跳过已加密的文件”即可只处理未加密文件。

### 14.2 为什么修改扩展名后仍能识别加密文件？

程序通过 `WXENC001` 文件头识别加密文件，不依赖扩展名。

### 14.3 暂停后会不会丢失进度？

不会。已完成的分块和文件状态会保存在任务进度中。正常暂停或关闭程序时选择保存进度，即可继续恢复。

### 14.4 为什么任务结束后列表进度仍然是 100%？

这是为了便于核对处理结果。任务完成后会保留每个文件的完成进度，清空列表或重新扫描后会重置。

### 14.5 图片加密和文件加密有什么区别？

文件加密使用 OpenSSL 进行密码学加密。图片处理主要用于像素置乱、视觉遮挡和图标覆盖，不属于同等级别的敏感数据保护方案。

## 15. 开发说明

### 15.1 代码风格

- 使用 C++20。
- Qt 对象尽量使用父子关系管理生命周期。
- 界面更新放在界面线程。
- 耗时操作放入 `QThreadPool`。
- 取消操作使用原子变量。
- 日志同时写入运行日志和内部日志。

### 15.2 新增功能建议

- 文件相关功能优先扩展 `CryptoService` 和 `FileWorkspace`。
- 图片相关功能优先扩展 `ImageEffects` 和 `ImageWorkspace`。
- 新文件格式需要同时考虑旧版兼容和测试覆盖。
- 新增跨平台路径时统一通过 `AppPaths` 管理。
- 新增后台任务需要提供取消、进度、错误日志和断点恢复能力。

### 15.3 版本发布

1. 更新根目录 `VERSION`。
2. 运行全部测试。
3. 分别构建 Windows、Linux、macOS 安装包。
4. 核对 `SHA256SUMS`。
5. 提交代码并推送标签。

## 16. 截图

### 文件工作区

<img width="1834" height="1080" alt="ScreenShot_2026-12-06_170137_178" src="https://github.com/user-attachments/assets/567e2717-d0cb-489e-8fb8-d72cfa134ded" />

<img width="1650" height="1044" alt="加密文件头信息" src="https://github.com/user-attachments/assets/4c076b18-227d-4b4d-bfea-0c63ff3bcbc4" />
<img width="1834" height="1080" alt="ScreenShot_2026-12-06_170232_293" src="https://github.com/user-attachments/assets/21cc9fb9-2594-4456-bf46-34d2aa8921a6" />
<img width="1834" height="1080" alt="ScreenShot_2026-12-06_170215_172" src="https://github.com/user-attachments/assets/f0e1600c-d5ce-4451-8c43-5d433fe1560e" />
<img width="1645" height="1016" alt="密码文件" src="https://github.com/user-attachments/assets/64a0ed28-e518-4697-ac58-02bd7dc7b1ca" />
<img width="1834" height="1080" alt="文件工作区折叠按钮区" src="https://github.com/user-attachments/assets/1f417038-2e48-471a-9736-b10ec6199369" />


### 图片工作区
<img width="1834" height="1080" alt="图片加密无序化" src="https://github.com/user-attachments/assets/d52d2c33-8793-4483-ace7-5e48cebe3955" />
<img width="1650" height="1025" alt="图片加密1" src="https://github.com/user-attachments/assets/fbf87ce5-9824-4683-855f-7d7b005c0d92" />
<img width="1834" height="1080" alt="图片解密" src="https://github.com/user-attachments/assets/8ed68677-55b8-4b14-8e45-97e09eb3ba83" />




## 17. 项目信息

- 项目名称：encryptTools
- 当前版本：4.5.3
- 主要语言：C++20
- 界面框架：Qt 6 Widgets
- 加密库：OpenSSL 3
- 支持平台：Windows、Ubuntu/Linux、macOS
