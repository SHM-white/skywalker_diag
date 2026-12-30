# SkyWalker 诊断台 · SirinLink V2

支持桌面和移动端的 Qt 6 / QML 上位机。支持内置模拟设备、桌面串口（Windows / Linux / macOS）与 Android USB OTG 串口、变量订阅与滚动曲线、运行参数读写、三文件录制、CSV 时间轴回放和本地视图配置。

**交付状态**　本工程已在 Debian 13（WSL2）用 Qt 6.8.2 编译并启动界面，并用 Qt 6.8.3 和 MinGW-w64 交叉编译出 Windows x64 版本。Android ARM64 APK 已在 Android 15 模拟器安装并启动。GitHub Actions 已生成 iOS ARM64 未签名 IPA。移动端真机、iOS 签名、Windows 启动与串口联调待验证。16 路 × 100 Hz 是设计目标，实际性能和设备兼容性有待确认。

## 1. 模块和线程

- `src/protocol/` 独立实现 COBS、CRC32、帧边界、消息类型和协议客户端，负责请求匹配、重试、目录分页和哈希校验。
- `src/transport/` 包含 Transport 接口、桌面串口（`Qt6::SerialPort`）、Android USB OTG 串口（配合 `android/src/org/skywalker/diag/UsbSerialBridge.java`）、内置模拟设备、CSV 回放与会话管理。模拟设备和串口共用相同的线帧收发路径。
- `src/model/` 包含变量与参数模型、曲线环形缓冲、视图配置、CSV 格式和录制器。
- `src/ui/` 和 `qml/` 分别提供 C++ 控制器及绘图项、中文页面及通用控件。QML 只处理显示与交互。
- I/O 线程独占串口、模拟设备和客户端。串口使用异步通知与写入队列，收发路径不调用阻塞等待。应用退出时等待最后一批录制数据落盘。
- 界面线程按批更新模型，绘图由 C++ [QQuickPaintedItem](https://doc.qt.io/qt-6.8/qquickpainteditem.html) 在 Qt Quick 同步绘制阶段完成。每个像素列按时间顺序保留首、末、最小和最大样本。
- 录制和 CSV 回放各有独立线程。实时与回放使用不同的模型和曲线缓冲，可以同时工作。

完整字段、状态码、分页、超时及文件约定见 [协议说明](docs/protocol.md)。示例配置见 [example_view.json](configs/example_view.json)。

## 2. 开发环境

| 项目 | 要求 |
| --- | --- |
| Qt | 推荐 Qt 6.8 LTS，最低 Qt 6.5。选用与目标编译器、架构匹配的桌面套件 |
| Qt 模块 | Core、Gui、Qml、Quick、QuickControls2、QuickDialogs2、SerialPort，含对应开发文件和 QML 运行模块 |
| QML 运行环境 | QtQuick、QtQuick.Controls 的 Basic 样式、QtQuick.Layouts、QtQuick.Dialogs |
| 构建工具 | CMake 3.21 或更高、支持 C++17 的编译器。下文单配置示例使用 Ninja |
| 桌面平台 | Windows、Linux、macOS。无需额外绘图库、Python、第三方协议库或固件源码 |

使用 Qt 安装器时，在同一个桌面套件中安装 Qt Quick 和 Qt Serial Port。使用发行版包时也要安装 QML 导入模块和开发工具，并确认版本满足要求。界面使用系统字体，Linux 桌面应有可用的中文字体。

项目用 [qt_add_qml_module](https://doc.qt.io/qt-6.8/qt-add-qml-module.html) 注册 `SkyWalker.Diag`，并通过 [QQmlApplicationEngine::loadFromModule](https://doc.qt.io/qt-6.8/qqmlapplicationengine.html#loadFromModule) 打开 Main。QML 与示例视图编入资源，无需从源码目录启动程序。

## 3. 构建与启动

请在本目录，也就是包含 `CMakeLists.txt` 的 `skywalker_diag/` 内执行。以下 Qt 路径只作示例，需替换为本机套件目录，其中应包含 `lib/cmake/Qt6/Qt6Config.cmake`。

### Windows · MSVC 2022

在安装了 C++ 桌面工具的开发者 PowerShell 中执行。示例采用 x64 和 Qt 的 `msvc2022_64` 套件。

```powershell
$QtRoot = "C:\Qt\6.8.3\msvc2022_64"
cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$QtRoot"
cmake --build build-msvc --config Release --parallel
$env:Path = "$QtRoot\bin;$env:Path"
.\build-msvc\Release\skywalker_diag.exe
```

需要把程序和 Qt 运行依赖集中安装到单独目录时，可执行以下命令。安装阶段使用 Qt 的 [QML 应用部署脚本](https://doc.qt.io/qt-6.8/qt-generate-deploy-qml-app-script.html)。

```powershell
cmake --install build-msvc --config Release --prefix "$PWD\dist"
.\dist\bin\skywalker_diag.exe
```

使用 MinGW 时，请把匹配的编译器与 Ninja 加入当前终端的 PATH，并改用独立的构建目录。

```powershell
$QtRoot = "C:\Qt\6.8.3\mingw_64"
$env:Path = "$QtRoot\bin;$env:Path"
cmake -S . -B build-mingw -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$QtRoot"
cmake --build build-mingw --parallel
.\build-mingw\skywalker_diag.exe
```

### 从 Linux 交叉编译 Windows x64

以下示例使用 Debian 的 `g++-mingw-w64-x86-64-posix`，并需要同版本的 Linux Qt 主机工具及 Windows MinGW Qt 套件。Windows 套件需包含 Qt Serial Port。

```sh
QT_ROOT="$HOME/Qt/6.8.3"
cmake -S . -B build-windows-cross -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SYSTEM_NAME=Windows \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix \
  -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres \
  -DCMAKE_PREFIX_PATH="$QT_ROOT/mingw_64" \
  -DCMAKE_FIND_ROOT_PATH="$QT_ROOT/mingw_64;/usr/x86_64-w64-mingw32" \
  -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
  -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
  -DQT_HOST_PATH="$QT_ROOT/gcc_64"
cmake --build build-windows-cross --parallel
```

产物为 `build-windows-cross/skywalker_diag.exe`。运行时需要匹配的 Qt DLL、QML 模块、Windows 平台插件与 MinGW 运行库。已打包的版本解压后可直接从 `bin/skywalker_diag.exe` 启动。

### Linux

```sh
QT_ROOT="$HOME/Qt/6.8.3/gcc_64"
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT_ROOT"
cmake --build build-linux --parallel
./build-linux/skywalker_diag
```

使用系统安装且 CMake 可直接发现的 Qt 时，可以省略 `-DCMAKE_PREFIX_PATH`。运行机器需要 Qt 平台插件和相应的窗口系统依赖。可按本机环境使用 X11 或 Wayland。

### macOS

在可用的 Xcode 命令行工具和匹配架构的 Qt 桌面套件环境中执行。

```sh
QT_ROOT="$HOME/Qt/6.8.3/macos"
cmake -S . -B build-macos -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT_ROOT"
cmake --build build-macos --parallel
open build-macos/skywalker_diag.app
```

跨机器分发前需要根据目标平台处理运行依赖、签名和安装策略。切换编译器或 Qt 套件请使用不同的构建目录。

### GitHub Actions

[构建工作流](.github/workflows/build.yml)使用 Qt 6.8.3，在推送、拉取请求和手动触发时编译 Linux x64、Windows x64、macOS arm64、Android arm64-v8a 和 iOS arm64。Windows 构建成功后，可从运行页面的 Artifacts 下载 `skywalker-diag-windows-x64`，解压并运行 `bin/skywalker_diag.exe`。移动端包在同一运行页面下载，签名方式见下文。

将工作流合入默认分支后，在 GitHub 打开 **Actions → Publish release → Run workflow**，选择要发布的分支并填写标签（例如 `v2.0.0`）。[发布工作流](.github/workflows/release.yml)优先复用同一提交在 CI 中生成的最新有效 Windows x64 产物。没有可复用的产物时，它会调用同一套 Windows 构建，并使用该分支可访问的 Qt SDK 缓存。应用包准备完成后，工作流会发布 Release、生成说明并附上 ZIP。已存在的标签必须指向本次构建的提交。

### Android 和 iOS

在 **Actions → Build** 选择运行记录，下载 Artifacts 并解压。两端应用标识均为 `org.skywalker.diag`。

| 产物 | 默认签名与用途 |
| --- | --- |
| `skywalker-diag-android-arm64-v8a` | Android 9 及以上的 ARM64 手机或平板。文件名带 `temporary` 的 APK 使用本次构建临时生成的签名，可直接安装。每次签名不同，不能覆盖其他签名的版本。卸载会删除应用内数据 |
| `skywalker-diag-ios-arm64` | iPhone 和 iPad 设备版。文件名带 `unsigned` 的 IPA 用于后续签名，不能直接安装，也不能用于模拟器 |

**固定签名**　工作流只在从 `main` 手动运行 **Build** 时读取下列 GitHub Actions Secrets。两组独立配置，未提供凭据的平台沿用默认方式。不要把密码或证书提交到仓库。

- Android 使用 `ANDROID_KEYSTORE_BASE64` 和 `ANDROID_KEYSTORE_PASSWORD`。前者是 PKCS#12 文件的 Base64，别名为 `skywalker`，密钥密码与库密码相同。需要覆盖升级时请备份并复用同一个密钥。
- iOS 使用 `IOS_P12_BASE64`、`IOS_P12_PASSWORD` 和 `IOS_PROFILE_BASE64`。前者是含 Apple 签名证书和私钥的 P12，后者是对应的开发或 Ad Hoc 描述文件，均以 Base64 保存。描述文件需匹配应用标识和测试设备。工作流在临时钥匙串中导入证书并交给 Xcode 签名，不会发布到商店。

**本地构建 Android**　安装 JDK 17、Android SDK 平台 35、Build Tools 35.0.0、NDK 26.1.10909125，以及同版本的桌面 Qt 和 Android ARM64 Qt。以下示例假设已设置 `ANDROID_HOME`、`JAVA_HOME` 和 `QT_ROOT`，且 `QT_ROOT` 指向 Qt 版本目录。

```sh
"$QT_ROOT/android_arm64_v8a/bin/qt-cmake" -S . -B build-android -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH="$QT_ROOT/gcc_64" \
  -DANDROID_SDK_ROOT="$ANDROID_HOME" -DANDROID_NDK_ROOT="$ANDROID_HOME/ndk/26.1.10909125"
cmake --build build-android --target apk --parallel
mkdir -p dist
"$ANDROID_HOME/build-tools/35.0.0/apksigner" sign --ks "$KEY_DIR/android.p12" \
  --ks-key-alias skywalker --ks-pass "file:$KEY_DIR/android.password" --v4-signing-enabled false \
  --out dist/skywalker-diag-android-arm64-v8a.apk \
  build-android/android-build/build/outputs/apk/release/android-build-release-unsigned.apk
```

签名前设置 `KEY_DIR` 指向仓库外的密钥目录。iOS 本地构建需要 macOS、Xcode 和 Qt iOS，可参照 [Build 工作流](.github/workflows/build.yml) 的 iOS 任务。

**手机操作**　底栏切换五个页面。连接设备后，在曲线页点 **变量目录** 编辑订阅，点 **看曲线** 返回。右上角 **视图** 菜单支持导入和导出 JSON。录制写入应用自己的目录，回放页的 **本机录制** 可打开历史会话，**打开 CSV** 可选择外部文件。Android 端支持通过 USB OTG 直连串口（DAPLink / CH34x / USB CDC-ACM）；iOS 受系统沙盒限制不支持免 MFi 的普通 USB 串口，仅保留模拟设备与离线回放。

## 4. 无硬件演示

1. 打开 **设备连接**，选 **内置模拟设备**，点 **连接模拟设备**。主机会发送 HELLO，读取变量目录、序列号、参数和配置状态。首次启动使用示例视图，默认选择前 8 路，每路 100 Hz。
2. 点 **查看实时变量**。可点 **前 8 路** 或 **全选** 预填频率，再点 **应用订阅**。模拟器提供 16 个变量，包括 f32、i32、u32 和 bool。真机上的批量预设会遵守各变量的频率上限。
3. 点击变量名旁的色块可设颜色和量程。下方数值卡片的色条负责显示或隐藏曲线。单击数值切换叠加模式左轴，双击可编辑外观。悬停曲线查看时间和数值。分轨模式可竖向滚动，时间窗为 2、5、10、20、30 或 60 秒。
4. 在 **设备参数** 页面，把 `diag.period_ms` 从 20 改为 50，点 **写入修改**。模拟器先返回 ACCEPTED，再返回最终响应。上位机在成功后回读参数并刷新配置代数。**填入默认** 只改草稿，**重新读取** 会替换当前草稿。
5. 在 **数据录制** 选择根目录，按需设置时长或大小上限，点 **开始录制**。可以切换页面继续观察数据。点 **停止录制** 后再点 **回放本次录制**。
6. 在 **历史回放** 点击播放或暂停，拖动时间轴，选择 0.25 至 4 倍速度。也可以单独打开此前录制的 `telemetry.csv`。
7. 用 **保存视图** 导出 JSON。下次启动会恢复本地上次视图，真实端口需要手动连接。使用 **载入示例视图** 可恢复内置演示配置。

模拟设备在每次连接时新建目录哈希，LIST_V2 每页最多 6 项，SCHEMA 和 STABLE_IDS 每页 1 项。它把请求和响应拆成片段，有需要时把多帧事件合并交付。推荐的八个信号为 `gimbal.yaw`、`gimbal.yaw_rate`、`gimbal.pitch`、`gimbal.joint`、`bigyaw.rate`、`carrier.heading`、`imu.accel_norm` 和 `link.rx_errors`。其他通道提供温度、电压、电流、负载、时钟偏差、在线标志、噪声和方波。

## 5. 真实设备接入

设备端需要已启用任务书约定的 UART7 SirinLink V2 双向诊断服务。若固件仍以 VOFA、日志或关闭模式工作，主机无法通过 HELLO 自动切换到 SirinLink。工作区内的固件和第三方参考项目都不是本工程的构建依赖。

1. 将设备诊断端口接入桌面系统或支持 OTG 的 Android 设备。Windows 常见端口名为 `COM3`，Linux 常见为 `ttyUSB0`、`ttyACM0`，macOS 常见为 `cu.usbserial-…`，Android 端通过 USB OTG 枚举 DAPLink / CH34x / USB CDC-ACM 设备。以系统实际枚举为准。
2. 在 **设备连接** 选择 **桌面串口**（Android 端为 **USB 串口**），点 **刷新**，选择端口和与固件一致的 921600（默认）或 115200（降级）。串口固定为 8 个数据位、无校验、1 个停止位、无硬件或软件流控。
3. 点 **连接串口**。握手完成后检查协议版本、caps、序列号和目录哈希。设备尚未实现 IDENTITY、STABLE_IDS 等可选展示数据时，查看会话记录中的返回状态。
4. 在 **实时变量** 设定订阅。目标频率须为 5 Hz 的倍数，范围为 5 至 min(1000, max_hz)，所有通道合计最多 8000 标量/秒。橙色表示待应用的差异，生效列显示设备已确认的频率。
5. **取消全部订阅** 发送 CANCEL_ALL_V2。**清空** 只清空选择，需要再点 **应用订阅**。主动断开会关闭串口并停止重连，如需先清除设备订阅，请在断开前取消全部订阅。

串口按 [QSerialPort](https://doc.qt.io/qt-6.8/qserialport.html) 独占方式打开。端口忙时先关闭其他占用该端口的串口终端。Linux 请检查设备节点的所属组和当前用户权限，部分发行版使用 `dialout` 组。修改组成员后可能需要重新登录。

### 波特率与采样预算

8N1 每个线字节消耗 10 位，115200 的理论上限是 11520 B/s，921600 为 92160 B/s。DATA_V2 的每项由 16 B 元信息和 1 B 或 4 B 值组成。另有每包 16 B 数据头、12 B 帧头、4 B CRC、COBS 开销与两个分隔符。

| 订阅示例 | 仅样本项所需带宽 | 接入建议 |
| --- | ---: | --- |
| 8 路四字节值，各 100 Hz | 160 kbit/s | 默认 921600 可承载；115200 不可用 |
| 16 路四字节值，各 100 Hz | 320 kbit/s | 建议 921600，并保留分包和响应余量 |
| 4 路四字节值，各 50 Hz | 40 kbit/s | 115200 降级时的上限附近，建议只用于兼容抽测 |

表中数字是按格式推算的理论值。界面还按每包最多 16 项估算理想打包开销。实际带宽与分组、控制响应和串口调度有关。协议的 8000 标量/秒限制不能替代串口带宽预算。界面提示不会自动降低频率。

### 连接和参数边界

- 拔线、握手失败或目录哈希改变时自动重连。新会话重新 HELLO 和 LIST_V2，再用新哈希按名称订阅。待处理请求、旧曲线和最新值会清空。重连不会自动重发参数写入，也不会向旧录制追加内容。
- `diag.mode` 为运行时诊断输出模式，0、1、2、3 分别表示 vofa、log、off、sirinlink。真实设备切离 3 后可能停止回应。`diag.period_ms` 为 5 至 1000 的 u32，遥测频率单独按订阅设置。
- 写入前检查注册标志、类型和范围。设备端不支持 SAVE / LOAD，**保存到设备** 固定禁用。保存视图不会保存运行参数。
- 本工程只覆盖 SYSTEM、CONFIG 与 TELEMETRY SOURCE V2。没有机器人运动控制、固件升级、身份认证或加密。Windows / Linux / macOS 均支持桌面串口，Android 支持 USB OTG 串口（DAPLink / CH34x / USB CDC-ACM）；iOS 因系统限制不提供普通 USB 串口，仅保留模拟、回放和协议层。

## 6. 录制、回放和时间

桌面根目录默认为系统文档目录下的 `SkyWalker`。Android 使用应用内部数据目录，iOS 使用应用文档目录。录制时新建 `SL2_<UTC时间>_<随机后缀>/`，避免覆盖已有文件。

| 文件 | 内容 |
| --- | --- |
| `telemetry.csv` | 每个标量一行，包含主机 UTC 时间、录制相对时间、设备采样时间、序号、索引、变量名、单位、类型、频率、有效位和值 |
| `rx.bin` | 主机收到的原始字节流，包括响应、事件和可能的错误字节。仅接收方向，不附加额外记录头 |
| `metadata.json` | 来源、端口、波特率、设备标识、目录、订阅历史、时间、文件大小、样本行数和停止原因 |

回放使用 CSV 的 `elapsed_us`，数值卡片可查看设备 `sample_time_us` 和样本序号。`valid=0` 的值保留在线上记录中，界面显示无效并断开曲线。时间轴只重建至光标位置的数据。回放读取本程序的长表 CSV，原始二进制文件供后续分析。

不设置上限时录制持续至手动停止、断线、写盘异常或退出。大小限制合计 CSV 和 BIN，不含元数据。上限按整批判断。磁盘写入队列积压达到保护上限时结束录制并给出提示。界面队列和录制队列独立，“显示丢点”只统计界面侧主动舍弃的样本。

## 7. 本地视图和交付边界

- 启动恢复文件是 Qt `AppConfigLocation` 下的 `last_view.json`。实际绝对路径显示在设备连接页底部。正常修改后延迟写入，退出时再保存一次。本地配置采用临时文件提交方式。Android 系统文件选择器授权的文档直接写入。
- `connection` 保存模拟或串口选择、端口名和波特率。`layout` 保存普通窗口尺寸、最大化、当前页面、目录宽度及显隐、分轨和时间窗。`traces` 按变量名保存选中状态、频率、颜色、显隐及自动或手动量程。`recordDirectory` 保存录制根目录。
- 视图中的选中状态反映界面目标，包含尚未应用的勾选。连接成功后按该目标恢复，频率不符合新目录限制时提示修正。在线载入视图会直接更新外观，订阅修改需点 **应用订阅**，连接设置下次连接时生效。
- 若上次配置损坏，应用回退到示例视图并暂停自动保存，以保留原文件。手动导入有效配置或导出视图后恢复自动保存。
- 项目采用 UTF-8。协议算法独立实现。串口联调、长时间采集、断线重连和渲染流畅度仍待验证。

## 整车 3D（首页 · 只读）

打开首页「整车总览」即可直接查看整车 3D 电机状态与数据源连接。14 个状态点覆盖全车全部电机：底盘左前、右前、左后、右后的 4 路舵向与 4 路驱动（`swerve.steer0..3_angle`、`swerve.drive0..3_vel`），大 Yaw（`motor.bigyaw_torque`，连云台板时回退 `bigyaw.actual_rate`），以及云台小 Yaw（`motor.yaw_vel`）、Pitch（`motor.pitch_vel`）、左/右摩擦轮（`shooter.fric_l_vel`、`shooter.fric_r_vel`）和拨弹盘（`shooter.dial_vel`）。绿色表示收到有效反馈；红色表示固件报告该电机反馈失效（可能离线）；灰色表示未收到、超时、当前板卡链路无该通道或订阅额度不足。不从零角度或零转速推断离线。演示连接提供全部 14 路模拟状态。

页面只按需为未被已有曲线订阅的状态补充每路 5 Hz（连底盘板最多 45 样本/秒，连云台板最多 30 样本/秒，演示模式 70 样本/秒）；离开首页、最小化、或移动端切后台时撤销额外订阅，不改曲线选择和频率。无需改固件或协议，不发送运动控制指令。

模型来自 [rm_sentry_sim 3afb6dc](https://github.com/SHM-white/rm_sentry_sim/tree/3afb6dcff4367dcbf5db9b46bd334742f9b91f1c/models)：简化 URDF 和 SolidWorks 导出的仿真归一化 URDF，完整转换底盘与云台外观，跳过碰撞、惯性及控制数据。可手动选低精度或 CAD；自动模式在移动端优先使用低精度，桌面按设备条件尝试 CAD，拖动期间持续低帧率则退回低精度。CAD 资产离线减面，运行时不解析 STL/URDF。重新生成：`python3 tools/bake_chassis_meshes.py /path/to/rm_sentry_sim`（需 NumPy）。构建需 Qt Quick 3D。

## 本地虚拟串口与 UDP JSON 数据源

- 在桌面端「整车总览」→「桌面串口」的「手填」栏输入系统创建的虚拟串口。例如 Linux 为 `/dev/pts/7`（或指向该设备的绝对路径），Windows 为已有虚拟串口驱动提供的 `COM12`。程序不会安装驱动或创建串口。另一端需要实现双向 SirinLink V2；任意文本/原始数据不是该串口协议。
- 在「整车总览」→「数据源连接」中可直接选择 **UDP JSON** 作为第三种只读数据源，无需连接串口或启动 PlotJuggler。默认监听 `127.0.0.1:9870`，和 PlotJuggler 的 UDP Server + JSON 输入同类：每个数据报是一个 JSON 对象（例如 `{"temperature":23.5,"sensor":{"voltage":5.01}}`）。仅接收数字与布尔值，嵌套字段用斜杠连接，自动接入主界面的「实时变量」曲线、视图配色/量程与预设（最多 64 路；如果字段名与电机通道名一致，也可直接驱动首页 3D 状态）。只读模式下不提供设备参数读写与录制。若端口被 PlotJuggler 占用，请先退出旧监听器，或同时改发送端和本页的端口。

## 快捷键与诊断工具

| 适用范围 | 快捷键 | 操作 |
| --- | --- | --- |
| 主窗口 | `Ctrl+1`、`Ctrl+2`、`Ctrl+3`、`Ctrl+4`、`Ctrl+5` | 依次切换到整车总览、实时变量、设备参数、数据录制、历史回放 |
| 主窗口 | `Ctrl+S` / `Ctrl+O`（macOS 上为 `⌘S` / `⌘O`） | 保存 / 打开视图，沿用系统标准键（`StandardKey.Save` / `StandardKey.Open`） |
| 整车总览（设备连接） | `F5` | 刷新串口列表（刷新按钮可见且可用时） |
| 设备连接（`ConnectPage`） | 链路统计「复制状态」 | 将当前连接状态、数据源及端口信息和 QoS 统计复制为单行文本 |
| 整车总览（3D 模型） | `R` | 重置视角 |
| 底盘（`ChassisPage`） | 「复制状态 CSV」 | 将当前底盘状态复制为 CSV |
| 实时变量 | `Space` | 暂停或恢复曲线显示 |
| 实时变量 | `R` | 重置绘图时间窗口，也可点击「重置视图」。输入文本时快捷键无效 |
| 实时变量 | `Ctrl+F` | 展开变量目录并将焦点移到搜索框 |
| 实时变量（`PlotPage`） | `Esc` | 清空变量搜索框 |
| 实时变量（通道表） | 「复制名」 | 按显示顺序复制当前筛选结果中的通道名，每行一个 |
| 实时变量（`PlotPage`） | `Ctrl+E` /「复制快照」 | 将当前绘图通道的名称和最新值复制为 CSV。编辑文本或无数据时快捷键无效 |
| 实时变量（`PlotPage`） | 「复制列表」 | 将当前绘图通道名复制为纯文本，每行一个 |
| 设备参数 | `Ctrl+F` | 聚焦参数搜索框并选中全部搜索文字 |
| 设备参数（`ParamsPage`） | `Esc` | 清空参数搜索框 |
| 设备参数 | 工具栏「复制 JSON」 | 将全部参数（包括未写入的修改）复制为格式化 JSON |
| 设备参数（`ParamsPage`） | `Ctrl+Shift+J` /「复制差异 JSON」 | 有未写入的修改且参数操作空闲时，将差异复制为 JSON |
| 数据录制 | `Ctrl+Shift+R` | 开始或停止录制。编辑文本或选择目录时无效 |
| 数据录制（`RecordPage`） | 「打开目录」 | 在文件管理器中打开录制目录 |
| 数据录制（`RecordPage`） | 「复制路径」 | 将录制路径复制到剪贴板 |
| 历史回放 | `Space` | 播放或暂停 |
| 历史回放 | `Left` / `Right` | 后退 / 前进 5 秒 |
| 历史回放 | `Home` / `End` | 跳到回放开头 / 结尾 |
| 历史回放 | `Q` | 分析当前回放并打开质量报告 |

**QoS 快照**　底栏的 QoS 警告圆点提示链路质量异常。串口发送错误（`uartTxErrors`）、发送队列丢包（`txQueueDrops`）和报文格式错误（`malformed`）也会触发警告。点击圆点打开弹窗，即可查看并一键复制当前诊断快照。

**离线诊断**　`diag_gate`、`sl2_inspect`、`can_bus_budget`、`imu_drift_audit`、`motor_thermal_budget`、`telemetry_anomaly_report`、`batch_quality_report` 和 `sirin_audit` 的用法见 [离线诊断工具说明](tools/README.md)。

## 本机 AI MCP 接口

在「整车总览」→「AI MCP 接口」点击 **启用 MCP**，保持诊断台运行。客户端通过 Streamable HTTP 访问 `http://127.0.0.1:19870/mcp`，与界面共享当前连接、遥测缓存、参数表和回放进度，无需再次打开串口。服务仅监听本机，初始设置为关闭、只读。

也可用 `--mcp` 启用服务，或用 `--mcp-port <port>` 指定端口并启用（1024–65535）。需要控制或写参时，打开「允许控制与写参」或添加 `--mcp-allow-write`。命令行启动选项仅作用于本次会话，不会覆盖已保存的本地视图设置。本机其他程序也能访问该接口，用完请关闭写权限或停止服务。

点击面板中的 **「复制配置」** 按钮即可直接复制可用的 MCP 客户端 JSON 配置片段。若改过端口，请用「复制地址」获取当前 URL，替换下方示例中的地址。

```json
{
  "mcpServers": {
    "skywalker-diag": {
      "url": "http://127.0.0.1:19870/mcp"
    }
  }
}
```

| 类别 | 名称 |
| --- | --- |
| 只读工具 | `get_status`、`get_connection_summary`、`get_recording_status`、`get_qos_summary`、`get_motor_status`、`get_motor_summary`、`list_channels`、`get_channel_summary`、`get_channel_samples`、`get_channel_stats`、`list_parameters`、`get_parameter_diff`、`read_parameters`、`list_recordings`、`get_recording_summary`、`get_recording_quality`、`get_replay_status`、`get_replay_summary`、`get_journal`、`get_journal_summary`、`list_presets`、`get_preset_summary` |
| 控制与写参工具 | `connection_control`、`set_subscriptions`、`write_parameters`、`recording_control`、`replay_control`、`diagnostics_control` |
| JSON 资源 | `skywalker://status`、`skywalker://connection/summary`、`skywalker://recording/status`、`skywalker://qos`、`skywalker://motors`、`skywalker://motors/summary`、`skywalker://channels`、`skywalker://channels/summary`、`skywalker://parameters`、`skywalker://parameters/diff`、`skywalker://recordings/summary`、`skywalker://recording/quality`、`skywalker://replay`、`skywalker://replay/summary`、`skywalker://journal`、`skywalker://journal/summary`、`skywalker://presets`、`skywalker://presets/summary` |

- 调用 `get_qos_summary` 或读取 `skywalker://qos` 可查看当前连接的通信质量摘要。
- 调用 `get_parameter_diff` 或读取 `skywalker://parameters/diff` 可查看界面中未提交的参数数量（`dirtyCount`）和列表（`parameters`）。列表仅包含已修改的参数，可对比当前值（`current`）和编辑后的输入（`input`）。
- 调用 `get_journal_summary` 或读取 `skywalker://journal/summary` 可查看当前会话保留的消息总数（`total`，最多 60 条）和最新消息（`latest`，含 `time` 和 `message`）。日志为空时，`latest` 为 `null`。当前日志未记录消息级别，因此分级统计 `byLevel` 为空对象 `{}`。
- 读取 `skywalker://presets` 或调用 `list_presets` 可查看已保存的视图和订阅预设。
- 调用 `get_channel_summary` 可查看通道总数（`total`）、活跃通道数（`active`）和各单位对应的通道数（`units`）。`target` 默认为 `live`（实时），也可指定为 `replay`（回放）。读取 `skywalker://channels/summary` 返回实时通道摘要。
- `get_channel_stats` 返回实时或回放通道的有效样本数、最小值、最大值、均值和最新值。统计窗口默认为 5 秒，可用 `channel` 指定单个通道。
- `get_replay_status` 无需参数，返回回放是否已加载、文件路径（如有）、播放或暂停状态、当前位置、总时长和倍速。
- 调用 `get_recording_summary` 或读取 `skywalker://recordings/summary` 可查看当前录制状态（`recordingState`）、录制会话总数（`totalRecordings`）和最新录制会话（`newest`，含元数据）。没有录制会话时，`newest` 为 `null`。
- 调用 `get_recording_quality` 时，可用 `name` 指定 `SL2_` 开头的录制会话名或 CSV 文件的绝对路径。省略 `name` 或读取 `skywalker://recording/quality` 时，优先分析当前加载的回放，未加载时分析最新录制。没有可用录制时会返回提示。
- 在回放页（`ReplayPage`）点击「质量报告」可打开报告弹窗。点击「复制摘要」将提示信息和报告摘要一起复制到剪贴板，按钮会短暂显示「已复制」。
- 回放就绪后，点击「复制路径」旁的「复制状态」可复制就绪状态、播放或暂停状态、文件路径、当前位置、总时长和倍速。

`list_parameters` 查看缓存，`read_parameters` 从在线设备刷新。写参前请先处理界面中未提交的修改。将 `diag.mode` 改为 3 以外的值会断开 SirinLink，须显式传入 `allowModeChange: true`。UDP JSON 源始终只读。
