<div align="center">

<img src="res/icon_preview.png" alt="Lumina Icon" width="108" />

# Lumina

**轻量化、简洁高级的 Windows 原生截图与录屏工具**

*Lightweight, minimalist, native C++20 screenshot & screen recording utility for Windows 10/11.*

![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-B4532F?style=flat-square)
![Language](https://img.shields.io/badge/C%2B%2B-20%20Native%20Win32%2FGDI%2B-1F1E1B?style=flat-square)
![Size](https://img.shields.io/badge/Single%20EXE-~630%20KB-67896A?style=flat-square)
![Privacy](https://img.shields.io/badge/Offline-Zero%20Telemetry-635F55?style=flat-square)

<img src="docs/home.png" alt="Lumina 主界面" width="760" />

</div>

---

## 设计理念

**Lumina** 专为追求**极致轻量、克制高级感与零打扰体验**的 Windows 用户打造：

- **单文件即开即用**：原生 C++20 + Win32 / GDI+ / Media Foundation 实现，整个可执行文件仅约 **630 KB**，无需 Electron、WebView2、FFmpeg 或任何第三方运行库。
- **纯粹本地隐私**：无登录、无广告、无联网遥测；开机自启默认关闭，截图与录屏只保存在本机，默认放在桌面，可在设置里改成任意目录。
- **温暖手绘视觉**：暖色纸面、衬线标题与原创手绘插画（全部由代码矢量绘制，不含图片素材），高 DPI 逐屏自适应（Per-Monitor DPI V2）、QPC 丝滑动画与局部脏矩形重绘。

---

## 核心功能

### 1. 智能截图与标注
- **区域 / 窗口 / 全屏截图**：支持窗口与 UI Automation 控件智能吸附（滚轮切换层级），单击吸附区域即锁定并弹出浮动工具栏，双击或 `Enter` 快速完成。
- **实时尺寸显示**：框选、悬停、移动、缩放全过程实时显示高对比度 `W × H` 像素尺寸胶囊，边缘自动防裁切。
- **内置轻量标注**：矩形、箭头、画笔、文字（支持中文输入法跟随）、马赛克像素打码、5 色快捷切换与撤销（`Ctrl+Z`）。
- **默认剪贴板，无损输出**：截图完成后（点击「完成」/ `Enter` / 双击选区 / 全屏截图）默认直接**复制到剪贴板**（同时写入无损 `CF_DIB` + `PNG`），不污染桌面；按需点击「保存」或 `Ctrl+S` 即可保存为无损 PNG；也可在设置里打开「截图同时保存」，每次自动存一份。
- **滚动长截图**：框选要滚动的区域后正常向下滚动页面，Lumina 会实时拼接，并自动识别固定的页眉、页脚；点「完成」复制，点「保存」存为 PNG，`Esc` 取消。

### 2. 悬浮贴图（Snipaste 风格）
- **一键贴到屏幕**：截图后点击工具栏图钉按钮（或按 `F3` / `Ctrl+T`），直接将截图（含标注）以无边框置顶窗口贴在屏幕原位，**支持同时贴多张**。
- **丝滑缩放与透明度**：
  - 左键按住跨多屏自由拖动，方向键 1px 微调（`Shift + 方向键` 10px）
  - **鼠标滚轮**围绕光标位置平滑缩放（`10%`–`800%`），接近 `100%` 自动吸附回 1:1 锐利像素；**双击**一键还原 `100%`
  - **`Ctrl + 滚轮`** 平滑调节不透明度（`20%`–`100%`）
- **贴图右键管理菜单**：
  - 复制（`Ctrl+C`）、另存为无损 PNG（`Ctrl+S`）
  - 像素级无损旋转与翻转：向右旋转 90°（`R`）、向左旋转 90°（`Shift+R`）、水平翻转（`H`）、垂直翻转（`V`）
  - 缩放预设、不透明度预设、置顶开关、销毁当前贴图（`Esc` / `Delete`）及一键**销毁全部贴图**

### 3. 轻量化原生录屏
- **三种录制模式**：全屏录屏、窗口录屏、自定义区域录屏，每种模式均支持独立全局快捷键；窗口录屏会跟随被录的窗口移动。
- **GPU 抓屏**：使用 DXGI 桌面复制，实测 4K 60 fps 满帧（取决于显卡），HDR 屏幕颜色正常；不支持时自动退回 GDI。
- **系统原生编码**：
  - **高清（MP4）**：调用 Windows 原生 Media Foundation 硬件/系统 H.264 + AAC 编码
  - **无损模式（AVI）**：未压缩 RGB24 + 48kHz PCM 音轨，画面静止时占用大幅下降，单文件到上限后自动分段
  - 支持 **原画 / 1080p / 720p** 与 **30 / 60 fps**，支持系统声音与麦克风独立采集
- **不丢录像**：磁盘将满、写入出错或关机注销时，已录好的部分会照常保存。
- **纯净画面保障**：录制控制条、红框指示与提示气泡全程保留在你的视野中，但通过原生 DWM 捕获排除机制**不会被录进视频画面**。

---

## 默认快捷键

可在主界面「设置」中自由自定义，并支持一键切换经典键位预设：

| 功能 | 默认快捷键 |
| :--- | :--- |
| 区域截图 | `Ctrl + Shift + A` |
| 窗口截图 | `Ctrl + Shift + W` |
| 全屏截图 | `Ctrl + Shift + F` |
| 长截图 / 完成 | `Ctrl + Shift + L` |
| 全屏录屏 / 停止 | `Ctrl + Shift + R` |
| 窗口录屏 | `Ctrl + Alt + W` |
| 区域录屏 | `Ctrl + Alt + A` |
| 暂停 / 继续录屏 | `Ctrl + Alt + P` |
| 截图贴到屏幕（截图中） | `F3` / `Ctrl + T` |

---

## 从源码构建

Windows（Git Bash，需要 GCC 13+ 的 mingw-w64，例如 `winget install BrechtSanders.WinLibs.POSIX.UCRT`）和 Linux（`mingw-w64` 交叉编译）都可以构建，打包步骤需要 Python 3：

```bash
bash build.sh        # 输出 release/Lumina.exe 与 release/Lumina-win64-portable.zip
bash build.sh test   # 输出带自检功能的 release/LuminaTest.exe
release/LuminaTest.exe --selftest out   # 结果写入 out/selftest.log（会临时占用剪贴板）
```

---

## 目录结构

```text
├── build.sh             # 一键构建与打包脚本
├── docs/                # 文档配图
├── res/
│   ├── gen_icon.py      # 应用图标生成器
│   ├── gen_font.py      # 标题字体裁剪脚本，只保留用到的字
│   ├── heading.ttf      # 标题字体（Noto Serif SC 子集，SIL OFL 1.1）
│   ├── app.ico          # 多分辨率 Windows 图标
│   ├── app.manifest     # PerMonitorV2 DPI 与视觉样式清单
│   └── app.rc           # Windows 资源脚本
└── src/
    ├── app.h            # 共享数据结构与模块接口
    ├── main.cpp         # 程序入口、DPI 初始化、单实例守护
    ├── mainwin.cpp      # 主窗口、录制抽屉、媒体库、设置页与系统托盘
    ├── overlay.cpp      # 冻结截屏、窗口/UIA 吸附、实时尺寸、标注与工具栏
    ├── scroll.cpp       # 滚动长截图：逐行特征匹配与拼接
    ├── pin.cpp          # 悬浮贴图窗口、滚轮缩放、透明度、无损旋转翻转与右键菜单
    ├── capture.cpp      # DXGI 桌面复制抓屏（含 HDR 换算）与 GDI 回退
    ├── recorder.cpp     # 录制调度、WASAPI 音频采集与 MP4/AVI 编码
    ├── gfx.cpp          # 配色、圆角、24×24 线性图标与排版渲染引擎
    ├── art.cpp          # 手绘插画：错位色块与抖动墨线，按尺寸缓存
    └── util.cpp         # 无损 PNG 编解码、剪贴板、Toast、设置持久化与开机自启
```
