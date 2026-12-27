<div align="center">

# Audio-Video

基于 Qt 的 Windows 实时音视频会议客户端，支持摄像头、桌面共享、语音和房间聊天。

**[默认版本](VERSION.txt) · Windows x64 · MSVC**

[GitHub](https://github.com/orion-yc/Audio-Video) ·
[中文文档](README.zh-CN.md) ·
[网络诊断](docs/login-network-diagnostics.md) ·
[WebRTC 迁移说明](docs/webrtc-migration.md)

</div>

## 项目简介

Audio-Video 是面向小型会议场景的 Windows 桌面客户端。客户端使用 Qt 构建，默认通过 HTTPS API 完成登录、资料和房间管理，通过 WSS 传输聊天消息，通过 LiveKit WebRTC 传输 H.264 视频和 Opus 音频。

项目也保留了 `transport=tcp` 兼容模式，用于连接旧版 TCP/FRP 服务端。客户端、服务端模板和发布脚本分别位于本仓库的客户端源码、`deploy/` 和 `packaging/` 目录中。

## 核心功能

| 能力 | 说明 |
| --- | --- |
| 房间会议 | 创建、查看和加入当前房间，查看成员列表，参与房间内聊天 |
| 摄像头视频 | H.264 编码，优先 NVENC，其次尝试 Windows 硬件编码，最后回退到 OpenH264 |
| 桌面共享 | 支持 720p、1080p、1440p、4K，以及 15/30/60 FPS |
| 鼠标合成 | 共享桌面时自动将鼠标指针合成到画面 |
| 语音与系统声音 | WebRTC 麦克风经过降噪、回声消除与自动增益处理，再混入 Windows 系统声音 |
| 网络面板 | 点击会议左上角的延迟标签，查看实际发送帧率、码率、丢包、抖动和 RTT |
| 版本更新 | 在设置中检查 GitHub 稳定版，按需下载安装包或便携 ZIP 并校验 SHA-256 |
| WebRTC 媒体 | LiveKit C++ SDK 1.13.0，使用预编码 H.264 源和 Opus 音频 |
| 连接恢复 | 登录、媒体连接、轨道发布和桌面共享停滞检测 |
| 诊断日志 | 异步记录启动信息、编码器选择、共享阶段耗时和网络统计 |
| 用户资料 | 注册、昵称、头像和资料修改 |

## 系统架构

```mermaid
flowchart LR
    UI[Qt 界面] --> Core[CKernal 核心控制]
    Core --> API[HTTPS Gateway API]
    Core --> Chat[WSS 房间聊天]
    Core --> Capture[摄像头 / DXGI 桌面捕获]
    Capture --> Encoder[H.264 编码器]
    Encoder --> RTC[LiveKit WebRTC]
    Core --> Audio[麦克风 / WASAPI Loopback]
    Audio --> RTC
    RTC --> Remote[远端成员]
```

一次会议的主要流程是：客户端读取 `config.ini`，登录 Gateway，创建或加入房间，建立 LiveKit 媒体会话；视频采集线程将图像交给 H.264 编码线程，编码后的帧进入 LiveKit 预编码视频源，音频则以 48 kHz 单声道 PCM 提交给 LiveKit。

## 快速开始

### 使用发布包

1. 运行 `Audio-Video-MSVC-Setup-<version>.exe` 完成安装，或解压 `Audio-Video-MSVC-Portable-<version>.zip`。
2. 便携版运行目录中的 `Audio-Video.exe`。
3. 登录后可以创建房间，点击 **查看房间** 选择会议，或点击 **加入房间** 粘贴完整房间号，例如 `room-a1b2c3d4`。

便携版中的 DLL、`config.ini`、级联分类器和许可证文件需要与 `Audio-Video.exe` 保持相对位置不变。
安装版覆盖升级时保留已有的 `config.ini`。更新便携版时建议解压到新目录，再复制原来的配置文件。

### 查看当前房间

在大厅点击 **查看房间**，可以浏览当前网关上的所有房间。列表显示房间号、成员人数和容量。点击 **加入** 即可入会。满员的房间允许已有成员重新加入。展开时每 15 秒刷新一次，也可手动刷新。每页最多 50 个房间，收起列表或最小化大厅会停止刷新。

新版 Go 网关向所有已登录用户开放 `GET /v1/rooms`，因此知道房间号不再是发现会议的前提。加入前无法通过列表查看成员姓名、聊天内容或媒体令牌。人数以网关记录为准，异常断线可能导致房间保留到过期。旧版网关和传统 TCP 模式仍可通过房间号加入。

创建或加入会议后，客户端立即从网关获取成员名单，之后每 5 秒同步一次。LiveKit 的成员和订阅事件也会更新卡片。卡片上出现“等待音视频连接”说明网关已确认该成员在房间中，本机还没有收到对方的音视频连接信息。无需打开摄像头或发送聊天消息来显示成员。

### 使用会议控件

- 在 WebRTC 房间右键点击成员卡片，可在本机将该成员的播放音量设为静音、50%、100% 或 150%。离开房间后音量设置清空。
- 单击成员卡片可固定主画面。主画面保留接收到的分辨率，其余视频以最高约 15 FPS、384 × 216 以内的缩略图显示。隐藏列表会暂停生成这些缩略图。
- 共享前选择显示器、画质和帧率。共享中的显示器断开时，客户端会停止共享和系统声音。重新选好显示器后需手动勾选桌面采集。
- 点左上角的延迟标签可以调整 WebRTC 共享策略。默认的 **画质优先** 保持目标码率。**流畅优先** 在持续拥塞时较快降低码率，**智能调节** 会等更长时间并逐级降低。后两种模式都会在网络稳定后逐步恢复。分辨率和目标帧率始终由你选择。

### 在设置中检查更新

从大厅打开 **设置 → 软件更新**，可以查看当前版本、安装类型和检查结果。登录后，客户端默认每天向本项目的 GitHub Releases 查询一次稳定版。取消勾选“每天自动检查 GitHub 稳定版”即可关闭自动查询，仍可点击 **检查更新**。仅在主动点击下载后才会获取文件，创建或加入房间会中止正在进行的更新请求。

客户端会核对发布版本、文件名、大小和 GitHub 提供的 SHA-256。安装版在再次确认后退出并启动安装程序，便携版会打开 ZIP 所在目录，供你解压到新目录。仅上传到 Actions 的 Artifact 不会出现在更新提示中。

### 在 GitHub Actions 手动打包

1. 在 [Package Windows MSVC](https://github.com/orion-yc/Audio-Video/actions/workflows/package-msvc.yml) 中点击 **Run workflow**。
2. 在 **Use workflow from** 选择分支，例如 `dev` 或 `main`。构建使用触发时的提交，重跑同一任务仍使用该提交。
3. 版本号留空时使用所选提交的 [VERSION.txt](VERSION.txt)。临时指定 `X.Y.Z` 可覆盖本次构建版本，每段范围为 0 到 65535，不能带前导零。仓库文件保持不变。
4. 默认只上传保留 7 天的 Artifact。**勾选发布后会公开创建 GitHub Release 和 `vX.Y.Z` 标签**，使用本次通过测试的文件。已有标签会阻止发布，仍可下载 Artifact。

已经登录 GitHub CLI 的用户也可以在仓库目录手动打包开发版。

```bash
gh workflow run package-msvc.yml --ref dev
```

工作流缓存 Qt 和 LiveKit 压缩包，使用 jom 并行编译。客户端和网络恢复测试共用一次构建的静态库。测试还覆盖网关重试、多人混音、远端缩略图、版本校验和 H.264 编解码。打包后还会检查两个版本的启动、文件版本和覆盖安装时的配置保留情况。真实 WebRTC 联调需另外执行。

### 从源码构建

Windows PowerShell 下直接运行脚本会使用 `VERSION.txt`，也可以显式传入版本号。

```powershell
.\packaging\build-release-msvc.ps1 -Version 2.0.3
```

也可以运行仓库根目录的 `build-latest-msvc.bat`。该批处理会获取并快进 `origin/dev`，然后调用 MSVC 发布构建脚本。若 `PATH` 中有 `jom.exe`，构建和测试会使用它并行编译，否则使用 `nmake`。

构建完成后，发布文件位于：

```text
dist\MSVC\Audio-Video-MSVC-Setup-2.0.3.exe
dist\MSVC\Audio-Video-MSVC-Portable-2.0.3.zip
dist\MSVC\Audio-Video-MSVC-SHA256-2.0.3.txt
```

将下载的三个文件放在同一目录，在 Git Bash 或 Linux 中运行 `sha256sum -c Audio-Video-MSVC-SHA256-2.0.3.txt`，检查 EXE 和 ZIP。其他版本请替换命令中的版本号。

## 环境要求

- Windows 10 或 Windows 11，64 位
- Visual Studio 2026 Community 或更高版本，安装“使用 C++ 的桌面开发”和 MSVC x64 工具集
- Qt 6.11.1 MSVC 2022 64 位，包含 Qt Multimedia 和 Qt WebSockets，默认路径为 `E:\App\Qt\6.11.1\msvc2022_64`
- Inno Setup 6（仅生成安装程序时需要）
- 摄像头和麦克风（参加音视频会议时需要）
- NVIDIA 显卡不是必需项；没有 NVENC 时会自动选择其他编码后端

项目专用依赖已随仓库提供：

- `third_party\vcpkg\installed\x64-windows`：OpenCV 和 Speex 的头文件、库与运行库
- `third_party\ffmpeg-master-latest-win64-lgpl-shared`：FFmpeg 头文件、导入库和运行 DLL
- LiveKit C++ SDK：由 `packaging\install-livekit-sdk.ps1` 下载并校验固定版本

本仓库不包含 `package.json`、`go.mod` 或 `Dockerfile`，因此不使用 Node.js、Go 或 Docker 作为客户端构建入口。

## 安装与配置

客户端读取可执行文件同目录下的 `config.ini`。发布包默认使用 HTTPS + LiveKit WebRTC：

```ini
[Net]
transport=webrtc
gateway=https://video.onnotify.top
livekit=wss://video.onnotify.top
```

旧版 TCP 兼容模式使用以下配置：

```ini
[Net]
transport=tcp
host=8.163.3.67
port=8000
```

客户端默认不持久化密码、JWT 或登录令牌。修改服务地址后，需要确保客户端网络能够访问 Gateway、LiveKit 信令和部署侧要求的媒体端口。

## 本地开发

使用 Qt Creator 打开 `Meeting02.pro`，选择 Qt 6.11.1 MSVC2022 64bit Kit 和 Release 配置，然后执行 qmake、清理和构建。

常用测试命令：

```powershell
.\tests\run-network-recovery.ps1
.\tests\run-gateway-recovery.ps1
.\tests\run-h264-smoke.ps1
```

需要验证 NVIDIA 硬件编码时，给 `run-h264-smoke.ps1` 添加 `-RequireNvenc`。

WebRTC 联调工程位于 `tests\webrtc_integration.pro`，脚本为 `tests\run-webrtc-integration.ps1`。该测试会创建临时账号并访问配置的真实 Gateway，运行前请确认测试环境和清理策略。

诊断日志默认保存在：

```text
%APPDATA%\Audio-Video\diagnostics
```

日志写入使用后台线程，不自动上传，房间界面提供打开诊断日志目录的入口。

## 生产部署

### 客户端发布

使用 `packaging\build-release-msvc.ps1` 生成安装程序和便携包。发布包会整理 Qt、LiveKit、OpenCV、FFmpeg、Speex 和 MSVC 运行库，并附带第三方许可证文件。

### 旧版 TCP/FRP 服务端

仓库提供 `deploy\` 下的 FRP 和 systemd 模板，包括：

- `deploy\meeting-server.service`
- `deploy\frp\frps.toml.example`
- `deploy\frp\frpc.toml.example`
- `deploy\meeting-server.env.example`
- `deploy\database-hardening.sql`

完整的服务端构建、数据库账号、FRP 验证和防火墙边界请阅读 [`deploy/README.md`](deploy/README.md)。当前仓库没有 Dockerfile，也没有 Docker Compose 配置。

## 常见问题

<details>
<summary>启动后提示无法连接或登录超时</summary>

确认 `config.ini` 中的 `gateway`、`livekit` 或 TCP `host/port` 与服务端部署一致，并检查防火墙、代理和证书。登录请求有总超时限制，详细阶段信息写入诊断日志。

</details>

<details>
<summary>大厅里显示的网关延迟很高</summary>

把鼠标停在网关数字上，可以查看最近一次 HTTP 请求的分段耗时。发送前的耗时包括排队、域名解析和建立连接。发出至完成的耗时包括网络往返、服务处理和接收响应。第一次连接可能比后续复用连接慢。进入会议后，房间窗口的“媒体”数字单独测量 LiveKit 往返时间。

</details>

<details>
<summary>共享桌面时本机预览是黑屏，只看得到鼠标</summary>

先确认“屏幕”选中的是要共享的显示器。客户端会在叠加鼠标前处理桌面像素的透明度。若 DXGI 尚未提供完整画面，客户端会临时使用同一显示器的 Qt 截屏。首次采集得到全黑画面时，可在诊断日志中查找 `dxgi_black_first_frame` 和 `desktop_capture_backend`，确认是否已切换到备用采集。受保护的视频内容仍可能被系统遮挡。

</details>

<details>
<summary>桌面共享卡顿或文字不清晰</summary>

先点击会议左上角的延迟标签，比较采集、编码、入队、实际发送和丢帧数据，再查看 `%APPDATA%\Audio-Video\diagnostics` 中的 RTT、丢包、抖动、实际码率和各阶段 P95。高分辨率共享同时受 GPU、CPU、上行带宽和接收端解码能力影响。

</details>

<details>
<summary>没有使用 NVENC</summary>

确认 NVIDIA 驱动支持 NVENC，并查看启动诊断日志中的编码器检测结果。不可用时客户端会回退到 Windows 硬件编码或 OpenH264 软件编码。

</details>

<details>
<summary>便携版启动缺少 DLL</summary>

请从完整的 ZIP 中解压并保持目录结构，不要只复制 `Audio-Video.exe`。发布脚本会把 Qt、LiveKit、FFmpeg、OpenCV、Speex 和 MSVC 运行库一起放入发布目录。

</details>

## 项目目录

```text
include/       C++ 头文件，按音频、视频、网络和界面模块分组
src/           C++ 实现文件，与 include/ 模块结构对应
AudioApi/      音频模块 qmake 配置
VideoApi/      视频模块 qmake 配置
netapi/        网络模块 qmake 配置和 Gateway 客户端
uiapi/         通用 Qt 界面组件
tests/         网关、网络恢复、H.264 和 WebRTC 测试
packaging/     MSVC 构建、LiveKit SDK、运行库整理和安装包脚本
deploy/        TCP/FRP 服务端部署模板
docs/          WebRTC 迁移和网络诊断文档
images/        应用图标和界面资源
Meeting02.pro  客户端 qmake 工程
client.pri     客户端和网络测试共用的源码、表单和依赖清单
client-core.pro  Windows 打包工作流复用的静态库工程
LICENSE        GNU GPL v3 许可证
```

## 贡献方式

提交 Issue 时，请附上客户端版本、Windows 版本、复现步骤、使用的传输模式和相关诊断日志信息。提交 Pull Request 时，请保持改动聚焦，说明测试命令和结果，不要提交 `build*`、`dist` 或其他生成文件。

## License

本项目使用 [GNU General Public License v3.0](LICENSE)。

第三方组件遵循各自许可证。发布包中的 `THIRD_PARTY_NOTICES.txt` 和 `THIRD_PARTY_LICENSES/` 需要在重新分发时一并保留。
