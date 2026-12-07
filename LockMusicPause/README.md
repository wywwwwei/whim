# LockMusicPause

一个轻量级的跨平台（macOS / Windows）C++ 工具：在系统锁屏时自动暂停网易云音乐，在解锁时恢复锁屏前的播放状态（如果锁屏前处于暂停或未运行状态，解锁后保持不变）。

## 特点

- **纯事件驱动，待机 0% CPU**：
  - macOS 使用 `NSDistributedNotificationCenter` 监听 `com.apple.screenIsLocked` / `com.apple.screenIsUnlocked`
  - Windows 使用 `WTSRegisterSessionNotification` 监听 `WM_WTSSESSION_CHANGE`
- **零第三方依赖**：仅使用系统原生 API（macOS `AXUIElement` / `MediaRemote`，Windows `WASAPI` / 媒体键）

## 目录结构

- `sync_state.hpp`：跨平台状态机与控制接口
- `mac_main.mm`：macOS 原生实现（Objective-C++17）
- `win_main.cpp`：Windows 原生实现（C++17）
- `test_sync.cpp`：状态机单元测试
- `build_mac.sh`：macOS 编译与测试脚本
- `build_win.bat`：Windows 编译脚本（支持 MSVC `cl.exe` 与 MinGW-w64 `g++`）

## 编译与使用

### macOS

```bash
./build_mac.sh
./lock_music_pause --check              # 检查当前状态
./lock_music_pause                      # 前台运行
./lock_music_pause --install-autostart  # 注册登录自启 (LaunchAgent)
./lock_music_pause --uninstall-autostart
```

> 建议在「系统设置 -> 隐私与安全性 -> 辅助功能」中授予权限，以便精准读取并控制网易云音乐菜单栏，避免误触其他播放器；未授权时会自动回退至 `pmset` + `MediaRemote` 备用方案。

### Windows

在 VS 开发者命令行或 MinGW-w64 环境下运行：

```bat
build_win.bat
lock_music_pause.exe --check
lock_music_pause.exe
lock_music_pause.exe --install-autostart
lock_music_pause.exe --uninstall-autostart
```
