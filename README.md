<div align="center">

# Audio-Video

适用于 Windows 的小型会议客户端，支持语音、摄像头、桌面共享和房间聊天。

**[v2.0.4](https://github.com/orion-yc/Audio-Video/releases/tag/v2.0.4) · Windows 10 / 11 x64 · Qt 6**

[下载安装](#快速开始) · [使用指南](README.zh-CN.md) · [网络诊断](docs/login-network-diagnostics.md) · [从源码构建](#从源码构建)

</div>

## 快速开始

使用发布版无需单独安装 Qt 或 Visual Studio。安装版和便携版任选一种。

| 2.0.4 下载 | 使用方法 |
| --- | --- |
| [安装版 EXE](https://github.com/orion-yc/Audio-Video/releases/download/v2.0.4/Audio-Video-MSVC-Setup-2.0.4.exe) | 按向导安装到当前用户目录。覆盖升级会保留已有的 `config.ini`。 |
| [便携版 ZIP](https://github.com/orion-yc/Audio-Video/releases/download/v2.0.4/Audio-Video-MSVC-Portable-2.0.4.zip) | 完整解压到新目录，运行 `Audio-Video.exe`。如有自定义配置，再复制原来的 `config.ini`。 |
| [SHA-256 校验文件](https://github.com/orion-yc/Audio-Video/releases/download/v2.0.4/Audio-Video-MSVC-SHA256-2.0.4.txt) | 可选。用 PowerShell 的 `Get-FileHash -Algorithm SHA256` 计算下载文件的哈希值，与同名文件的记录比对。 |

1. 启动客户端，注册或登录账号。可在大厅的 **设置** 中修改昵称和头像。
2. 点击 **创建房间** 发起会议，或从 **查看房间** 的列表中选择 **加入**。已知完整房间号时，也可点击 **加入房间** 并粘贴房间号，例如 `room-a1b2c3d4`。
3. 在会议窗口按需开启 **麦克风** 或 **摄像头**。要共享桌面，先选择显示器、画质和帧率，再勾选 **桌面采集**。

## 2.0.4 更新

- **会议大厅** 增加了房间列表，可直接查看人数和容量。修复了反复展开、收起列表后标题栏上方出现黑条的问题。
- **成员显示** 入会即同步名单，音视频连接尚未建立时也能看到成员姓名和头像。媒体重连后会重新核对成员状态。
- **桌面共享** 修复了部分 Windows 设备上预览黑屏、只显示鼠标的问题。首次采集没有可用桌面时，会尝试从同一显示器获取画面。
- **网络诊断** 将鼠标悬停在大厅的网关延迟上，可分别查看发送请求前和发出请求后的耗时。
- **软件更新** 检查更新入口移至 **设置 → 软件更新**，大厅保留 **查看房间**。

## 会议功能

### 查看当前房间

房间列表向同一网关的所有已登录用户显示房间号、人数和容量。每页最多 50 个房间，展开时每 15 秒自动刷新，也可手动刷新。收起列表或最小化大厅会停止刷新。满员时，已在名单中的成员仍可点击 **重新加入**。

入会后，客户端立即获取成员名单，之后每 5 秒同步一次。LiveKit 的成员和订阅事件也会更新卡片。卡片上的 **等待音视频连接** 表示网关已确认该成员在房间内，本机仍在等待对方的媒体连接信息。无需开摄像头或发送消息来显示成员。

列表人数以网关记录为准，异常断线后可能暂时保留。若网关不支持房间列表，仍可通过房间号加入。

### 使用会议控件

| 操作 | 方法 |
| --- | --- |
| 固定主画面 | 单击成员卡片。通过 **查看** 调整倍率，放大后可拖动画面。 |
| 调整成员音量 | 在 WebRTC 房间右键单击已连接的成员，选择静音、50%、100% 或 150%。只影响本机，退房后清空。 |
| 摄像头特效 | 打开摄像头后，在 **特效** 中选择头饰、眼镜或脸部装饰。对方和本机预览都能看到，选 **无** 即可关闭。 |
| 共享屏幕 | 支持 720p、1080p、1440p、4K 和 15 / 30 / 60 FPS，自动叠加鼠标指针。显示器断开时会停止共享，重新选择后需手动开启。 |
| 共享系统声音 | 桌面共享时勾选 **系统声音**，可跟随 Windows 默认播放设备或选择指定设备。建议使用耳机减少回声。 |
| 房间聊天 | 点击 **聊天** 打开聊天面板，按 Enter 发送消息。 |
| 查看网络状态 | 点击会议窗口左上角的 **媒体** 标签，查看发送帧率、码率、丢包、抖动和往返时间（RTT）。 |

网络面板中默认使用 **画质优先**，保持目标码率。网络持续拥塞时，**流畅优先** 会较快降低码率，**智能调节** 会分级调整。后两种模式会在网络稳定后逐步恢复码率，保留所选分辨率和目标帧率。

### 在设置中检查更新

打开 **设置 → 软件更新** 可查看当前版本、安装类型和上次检查结果。登录后，客户端默认每天检查一次稳定版。取消勾选 **每天自动检查 GitHub 稳定版** 后，仍可手动点击 **检查更新**。

点击下载后，客户端会核对版本、文件名、大小和 SHA-256。安装版经确认后启动安装程序，便携版会打开 ZIP 所在目录。创建或加入房间会取消正在进行的更新请求。

## 连接配置

客户端读取 `Audio-Video.exe` 同目录下的 [config.ini](packaging/config.ini)。使用默认服务时无需修改。

```ini
[Net]
transport=webrtc
gateway=https://video.onnotify.top
livekit=wss://video.onnotify.top
```

使用自建服务时，将 `gateway` 和 `livekit` 改为相应的网关和信令地址，重启客户端。客户端不会把登录密码或会话令牌写入配置文件。

旧版 TCP/FRP 服务需要显式设置 `transport=tcp`，并提供 `host` 和 `port`。详见[旧版 TCP 兼容模式](README.zh-CN.md#旧版-tcp-兼容模式)和[部署说明](deploy/README.md)。

## 常见问题

<details>
<summary>大厅的网关延迟很高，通话也会卡吗？</summary>

大厅显示一次 HTTP 请求的总耗时。将鼠标停在数字上，查看时间主要花在发送前的排队、解析和建连，还是发出后的网络往返、服务处理和接收响应。首次连接可能比后续复用连接慢。判断通话质量时，请查看会议窗口的媒体 RTT、丢包和抖动。

</details>

<details>
<summary>进房后能看到成员，但一直显示“等待音视频连接”</summary>

核对双方的完整房间号，确认两端连接到同一网关。再检查各自的媒体连接状态和 `config.ini` 中的 `livekit` 地址。自建服务还需要确保各端都能访问信令地址和媒体端口。

</details>

<details>
<summary>桌面预览黑屏或共享卡顿</summary>

先确认选中了正确的显示器。若只有鼠标可见，可在日志中查找 `dxgi_black_first_frame` 和 `desktop_capture_backend`，确认是否切换到备用采集。受保护的视频内容仍可能被系统遮挡。

若画面卡顿，点击左上角的延迟标签，比较采集、编码、入队和实际发送帧率。高分辨率共享也受显卡、CPU、上行带宽和接收端解码能力影响。

</details>

<details>
<summary>登录超时或便携版提示缺少 DLL</summary>

登录超时时，检查 `config.ini` 中的服务地址、系统代理和证书。若提示缺少 DLL，请重新完整解压便携包，保留程序、运行库、插件和资源目录的相对位置。

</details>

点击会议窗口右上角的诊断日志按钮可打开 `%APPDATA%\Audio-Video\diagnostics`。日志保存在本机，不会自动上传。更多排查方法见[登录与延迟诊断](docs/login-network-diagnostics.md)。

## 系统架构

默认模式通过 HTTPS 管理账号、资料和房间，通过 WSS 传输聊天消息，通过 LiveKit WebRTC 传输 H.264 视频和 Opus 音频。

```mermaid
flowchart LR
    UI[Qt 界面] --> Core[CKernal 核心控制]
    Core --> API[HTTPS 网关]
    Core --> Chat[WSS 房间聊天]
    Core --> Capture[摄像头 / DXGI 桌面采集]
    Capture --> Encoder[H.264 编码器]
    Encoder --> RTC[LiveKit WebRTC]
    Core --> Audio[麦克风 / WASAPI Loopback]
    Audio --> RTC
    RTC <--> Remote[远端成员]
```

视频优先使用 NVIDIA NVENC，其次尝试 Windows 硬件编码，最后回退到 OpenH264 软件编码。麦克风经过回声消除、降噪和自动增益处理，再与系统声音混合，以 48 kHz 单声道 PCM 提交给 LiveKit。详见 [WebRTC 迁移说明](docs/webrtc-migration.md)。

## 从源码构建

### 本地开发环境

- Windows 10 或 11 x64，Visual Studio 2026 Community，安装“使用 C++ 的桌面开发”和 MSVC x64 工具集。
- Qt 6.11.1 MSVC 2022 64 位，包含 Qt Multimedia 和 Qt WebSockets。脚本默认使用 `E:\App\Qt\6.11.1\msvc2022_64`。
- 仓库的 `third_party/` 目录已包含 OpenCV、Speex 和 FFmpeg。首次构建前可运行 `packaging\install-livekit-sdk.ps1` 下载并校验 LiveKit C++ SDK 1.13.0。
- 运行完整的本地发布脚本还需要 Inno Setup 6。

使用 Qt Creator 打开 [Meeting02.pro](Meeting02.pro)，选择上述 Qt Kit 和 Release 配置，执行 qmake 后构建。

如需在本机生成安装版和便携版，在仓库根目录打开 PowerShell 并运行以下命令。

```powershell
.\packaging\build-release-msvc.ps1
```

脚本默认读取 [VERSION.txt](VERSION.txt)，缺少 LiveKit SDK 时会自动下载。可用 `-QtRoot` 和 `-VsDevCmd` 指定工具路径。安装程序、便携 ZIP 和校验文件输出到 `dist\MSVC\`。

### 本地测试

```powershell
.\tests\run-network-recovery.ps1
.\tests\run-gateway-recovery.ps1
.\tests\run-h264-smoke.ps1
```

使用 `run-h264-smoke.ps1 -RequireNvenc` 可验证 NVIDIA 硬件编码。[WebRTC 联调脚本](tests/run-webrtc-integration.ps1) 会访问真实服务并创建临时账号。请通过 `-GatewayUrl` 和 `-LiveKitUrl` 指定测试环境，完成后清理测试数据。

### 项目目录

```text
include/         C++ 头文件
src/             客户端实现，包括界面、网关、音视频和更新模块
AudioApi/        音频模块 qmake 配置
VideoApi/        视频模块 qmake 配置
netapi/          网络模块 qmake 配置
uiapi/           界面组件 qmake 配置
tests/           网关、网络恢复、H.264 和 WebRTC 测试
packaging/       MSVC 构建脚本、安装程序和运行库配置
deploy/          旧版 TCP/FRP 服务端部署模板
docs/            WebRTC 迁移和网络诊断文档
images/          应用图标和界面资源
Meeting02.pro    客户端 qmake 工程
client.pri       客户端和测试共用的源码、表单及依赖清单
client-core.pro  客户端和测试共用的静态库工程
```

## 参与贡献与许可证

提交问题时，请附上客户端版本、Windows 版本、传输模式、复现步骤和相关日志片段。提交代码时，请说明改动和测试结果，避免提交 `build*`、`dist` 等生成目录。

本项目使用 [GNU General Public License v3.0](LICENSE)。第三方组件遵循各自许可证，重新分发时请保留 `THIRD_PARTY_NOTICES.txt` 和 `THIRD_PARTY_LICENSES/`。
