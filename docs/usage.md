# 使用说明

## 安装

从 [Releases](https://github.com/fuyue521/Wireless-Device-Battery-Monitor-CN/releases/latest) 下载当前安装包（文件名见 [README 的安装小节](../README.md#安装)）。

### 方式一：安装包（推荐）

1. 双击运行，按中文向导下一步即可；**不需要管理员权限**，默认安装到
   `%LOCALAPPDATA%\Programs\Wireless-Device-Battery-Monitor-CN`。
2. 安装器可选择"开机自动启动"，装完可直接启动；卸载在"设置 → 应用"里。

安装包内附带 `headsetcontrol.exe`（HeadsetControl 4.3.0，用于部分耳机），请与主程序保持同目录。

### 方式二：便携版

把 `WirelessBattery.exe`、`headsetcontrol.exe`、`LICENSE.txt`、`THIRD_PARTY_NOTICES.txt` 放到任意目录直接运行即可，不写系统目录。

> `headsetcontrol.exe` 不是可选项：走 `[HeadsetControl]` 通道的耳机（例如 MCHOSE V9 Pro、Arctis Nova、部分 HyperX/Jabra/Astro）依赖主程序**同目录**下的它来读电量。缺了这个文件，这些设备会直接在列表里消失，其它鼠标/蓝牙设备不受影响。

## 使用

- 首次启动后任务栏出现挂件；右键托盘图标可切换"任务栏挂件"与"托盘图标"两种模式。
- 想单独隐藏某个设备：右键 → 指向该设备 → "在任务栏显示/在托盘中显示"。
- 语言：右键 → "语言" → 简体中文 / 自动（跟随 Windows 语言）/ 其他。
- 显示器：右键 → "挂件显示在" → 所有显示器 / 仅主显示器 / 指定某块屏。
- 多个设备时挂件只显示一个：把鼠标移到挂件上，**滚轮向上 = 上一个设备，向下 = 下一个设备**；
  不想这样可在右键菜单里取消勾选"一次只显示一个设备（滚轮切换）"，改回全部并排显示。

## 命令行

| 命令 | 作用 |
| --- | --- |
| `WirelessBattery.exe --list` | 列出检测到的设备与电量（控制台输出，英文） |
| `WirelessBattery.exe --dump` | 导出 HID 调查信息，反馈兼容性问题时附上 |
| `WirelessBattery.exe --report` | 打开"申请支持某个设备"窗口 |
| `WirelessBattery.exe --demo` | 用演示数据预览挂件外观 |
| `WirelessBattery.exe --quit` | 退出正在运行的实例 |

## 已知限制

- 只读查询：驱动不会向设备写入任何数据（HeadsetControl 外）。
- 某些设备在休眠/关机后只能读到上次缓存电量。
- 2.4 GHz 私有协议设备依赖厂商 dongle 提供的 HID 接口，部分型号会随固件变化。
- 程序只在你主动点击时联网：右键菜单的「检查更新…」发一次 HEAD 请求到 GitHub 读最新版本号（不发送任何设备或个人信息），「申请支持某个设备…」会打开浏览器跳转到本仓库的 GitHub 新建 issue 页面。其余时间完全离线。
