<div align="center">

<img src="res/icon_preview.png" alt="Lumina Icon" width="108" />

# Lumina

**轻量化、简洁高级的 Windows 原生截图与录屏工具**

*Lightweight, minimalist, native C++20 screenshot & screen recording utility for Windows 10/11.*

![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0071E3?style=flat-square)
![Language](https://img.shields.io/badge/C%2B%2B-20%20Native%20Win32%2FGDI%2B-1D1D1F?style=flat-square)
![Size](https://img.shields.io/badge/Single%20EXE-~730%20KB-34C759?style=flat-square)
![Privacy](https://img.shields.io/badge/Offline-Zero%20Telemetry-6E6E73?style=flat-square)

</div>

---

## 设计理念

**Lumina** 专为追求**极致轻量、克制高级感与零打扰体验**的 Windows 用户打造：

- **单文件即开即用**：原生 C++20 + Win32 / GDI+ / Media Foundation 实现，整个可执行文件仅约 **730 KB**，无需 Electron、WebView2、FFmpeg 或任何第三方运行库。
- **纯粹本地隐私**：无登录、无广告、无联网遥测；开机自启默认关闭，所有截图与录屏文件直存本地桌面。
- **高级克制视觉**：Apple 风格柔和层次、高 DPI 逐屏自适应（Per-Monitor DPI V2）、微秒级 QPC 丝滑动画与局部脏矩形重绘。

---

## 核心功能

### 1. 智能截图与标注
- **区域 / 窗口 / 全屏截图**：支持窗口与 UI Automation 控件智能吸附（滚轮切换层级），单击吸附区域即锁定并弹出浮动工具栏，双击或 `Enter` 快速完成。
- **实时尺寸显示**：框选、悬停、移动、缩放全过程实时显示高对比度 `W × H` 像素尺寸胶囊，边缘自动防裁切。
- **内置轻量标注**：矩形、箭头、画笔、文字（支持中文输入法跟随）、马赛克像素打码、5 色快捷切换与撤销（`Ctrl+Z`）。
- **默认剪贴板，无损输出**：截图完成后（点击「完成」/ `Enter` / 双击选区 / 全屏截图）默认直接**复制到剪贴板**（同时写入无损 `CF_DIB` + `PNG`），不污染桌面；按需点击「保存」或 `Ctrl+S` 即可无损 PNG 落盘桌面。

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
- **三种录制模式**：全屏录屏、窗口录屏、自定义区域录屏，每种模式均支持独立全局快捷键。
- **系统原生编码**：
  - **高清近无损（MP4）**：调用 Windows 原生 Media Foundation 硬件/系统 H.264 + AAC 编码
  - **无损模式（AVI）**：未压缩 RGB24 + 48kHz PCM 音轨
  - 支持 **原画 / 1080p / 720p** 与 **30 / 60 fps**，支持系统声音与麦克风独立采集
- **纯净画面保障**：录制控制条、红框指示与提示气泡全程保留在你的视野中，但通过原生 DWM 捕获排除机制**不会被录进视频画面**。

---

## 默认快捷键

可在主界面「设置」中自由自定义，并支持一键切换经典键位预设：

| 功能 | 默认快捷键 |
| :--- | :--- |
| 区域截图 | `Ctrl + Shift + A` |
| 窗口截图 | `Ctrl + Shift + W` |
| 全屏截图 | `Ctrl + Shift + F` |
| 全屏录屏 / 停止 | `Ctrl + Shift + R` |
| 窗口录屏 | `Ctrl + Alt + W` |
| 区域录屏 | `Ctrl + Alt + A` |
| 暂停 / 继续录屏 | `Ctrl + Alt + P` |
| 截图贴到屏幕（截图中） | `F3` / `Ctrl + T` |

---

## 从源码构建

项目支持在 Linux 下通过 `mingw-w64` 交叉编译生成独立 Windows x64 可执行文件：

```bash
# 依赖：x86_64-w64-mingw32-g++-posix、windres、python3 (Pillow)、zip
bash build.sh
```

编译产物会输出到 `release/Lumina.exe` 与 `release/Lumina-win64-portable.zip`。

---

## 目录结构

```text
├── build.sh             # 一键构建与打包脚本
├── res/
│   ├── gen_icon.py      # 光学光圈应用图标生成器
│   ├── app.ico          # 多分辨率 Windows 图标
│   ├── app.manifest     # PerMonitorV2 DPI 与视觉样式清单
│   └── app.rc           # Windows 资源脚本
└── src/
    ├── app.h            # 共享数据结构与模块接口
    ├── main.cpp         # 程序入口、DPI 初始化、单实例守护与自动化自检
    ├── mainwin.cpp      # 主窗口、录制抽屉、媒体库、设置页与系统托盘
    ├── overlay.cpp      # 冻结截屏、窗口/UIA 吸附、实时尺寸、标注与工具栏
    ├── pin.cpp          # 悬浮贴图窗口、滚轮缩放、透明度、无损旋转翻转与右键菜单
    ├── recorder.cpp     # 屏幕采集、WASAPI 音频采集与 MP4/AVI 编码
    ├── gfx.cpp          # 圆角、柔和阴影、24×24 线性图标与排版渲染引擎
    └── util.cpp         # 无损 PNG 编解码、剪贴板、Toast、设置持久化与开机自启
```
