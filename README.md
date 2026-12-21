# 无线设备电量监视器 CN · Wireless-Device-Battery-Monitor-CN
[![ci](https://github.com/fuyue521/Wireless-Device-Battery-Monitor-CN/actions/workflows/ci.yml/badge.svg)](https://github.com/fuyue521/Wireless-Device-Battery-Monitor-CN/actions/workflows/ci.yml)

把无线鼠标、耳机、键盘和手柄的电量直接显示在 Windows 任务栏上，不装厂商软件、不要管理员权限、没有后台服务。

![任务栏效果](docs/screenshot.png)

<sub>上图是上游原版的并排显示截图；本分支默认改为「一次只显示一个设备」（可在右键菜单关闭），详见[改动清单](docs/changes.md#本分支相对上游的改动)。</sub>

这是 **Wireless Battery** 的简体中文本地化分支：界面默认中文、词条经过逐条校订、安装包与项目名改为 `Wireless-Device-Battery-Monitor-CN`。本分支独立维护，在上游旧基线 `958a60a` 之上还包含挂件改进和设备身份/归并模块等改动；上游已恢复更新，但本分支不会自动合并上游的新提交。

---

## 文档

- [使用说明](docs/usage.md)：安装、用法、命令行、已知限制
- [支持设备](docs/devices.md)：支持的品牌与型号
- [开发与构建](docs/development.md)：构建、53 个单元测试、打包、目录结构、翻译
- [发布流程](docs/releasing.md)：CI、发版步骤与版本号规则
- [上游关系与改动记录](docs/changes.md)：GPLv3 修改声明、本分支相对上游的改动
- [参与贡献](CONTRIBUTING.md) · [更新日志](docs/release-notes/)

## 维护状态

> **⚠️ 警惕 issue 评论区的“修复脚本”**：有人用新注册的账号在设备请求 issue 下评论，自称遇到同样的问题，让你在 PowerShell 里粘贴 `iex (irm ...)` 之类经过混淆的命令来“清理 HID 缓存”。这是**恶意脚本**，不是解决办法，请不要执行；遇到请点评论右上角 **Report → Report content** 举报。维护者不会在评论里要求你运行这类命令，发布包只从本仓库的 Releases 页面下载。此类评论会被自动删除并在 issue 里留下警告。

**随缘维护（best-effort）。**

这是一个个人利用业余时间维护的汉化分支，我不承诺响应时间，也不保证每个需求都能实现：

- **会做**：构建失败、崩溃、汉化或打包错误这类明显问题；以及合并能通过 CI 构建、写明协议来源、只读不写设备的外部 PR。
- **多半做不了新设备**：我手上只有少数几台设备，没有硬件就无法验证协议，盲写只会给出错误的读数——这类 issue 通常只能停在"需要抓包"这一步。
- **代码能力有限**：本仓库的不少改动是在 AI 辅助下完成的，所以我更依赖 CI 构建、静默安装/卸载和真实设备上的 `--list` 来验证，也因此不敢合并未经验证的改动。

如果你想要更大的改动、更快的节奏，**欢迎直接 fork 自行维护**：GPLv3 明确允许修改与再分发，构建脚本（`build.bat`、`Makefile`）、CI、NSIS 打包脚本和各驱动的协议注释都在仓库里，`upstream-final` 标签还保留着本分支起步时的上游基线，可以从任意起点开始。改好的成果也欢迎以 PR 形式提回来，我会尽量合。

> 简言之：这是"能修就修"的项目，不是"有求必应"的项目；需要稳定支持的话，fork 是最实际的路。

<sub>English: this is a best-effort, single-person branch maintained with heavy AI assistance. Bug fixes and well-tested PRs are welcome; new device support usually needs a hardware trace I don't have. Forking is explicitly encouraged.</sub>

## 赞助

<a id="sponsor"></a>

觉得好用的话，可以扫码请我喝杯咖啡。随喜就好，一次付清，不用续费。

<img src="docs/sponsor-wechat.png" alt="微信赞赏码" width="220">

这是给汉化分支维护者 fuyue521 的赞赏码，不是上游原作者的。

## 与上游项目的关系

| 项目 | 说明 |
| --- | --- |
| 原项目 | **Wireless Battery** |
| 原作者 | **krisgfx**（GitHub：[@krisgfx9](https://github.com/krisgfx9)） |
| 原仓库 | <https://github.com/krisgfx9/Wireless-Device-Battery-Monitor> |
| 原项目协议 | GNU GPLv3 或更高版本 |
| 本分支 | 简体中文本地化 + 中文安装包，同样以 GPLv3 发布 |

本仓库**不是**原作者维护的官方版本。中文界面、翻译措辞、打包方式相关的问题请提到本仓库。完整的 GPLv3 修改声明与本分支相对上游的改动见[上游关系与改动记录](docs/changes.md)。

### 上游状态

截至 **2026-12-19**，原作者已恢复更新：原仓库 <https://github.com/krisgfx9/Wireless-Device-Battery-Monitor> 可正常访问，主分支在 2026-12-14 仍有提交，最新发布为 [v1.1.4](https://github.com/krisgfx9/Wireless-Device-Battery-Monitor/releases/tag/v1.1.4)（2026-12-11）。

本分支仍以上游旧基线 `958a60a` 为起点，不整体合并上游之后的提交；但已从上游 v1.1.4 之后提交 `2c90c5c` 分批移植设备驱动，并按本分支的 `DeviceObservation` / 归并模块契约适配。以下内容保留为旧基线及历史记录：

- 完整保留上游 Git 历史（379 个提交，基线提交 `958a60a`），各位作者的原始署名与其提交原样未改；
- 标签 `upstream-final` 指向 `958a60a`，可用于核对本分支起步时的上游版本；
- 该基线的源码包 `Wireless-Device-Battery-Monitor-958a60a-upstream.zip` 作为历史附件挂在 [v1.0.1 Release](https://github.com/fuyue521/Wireless-Device-Battery-Monitor-CN/releases/tag/v1.0.1) 里。

GPLv3 的授权是永久且不可撤销的，上游更新或下线都不影响本分支继续分发；若原作者希望调整署名或说明，请开 issue 联系，本仓库会配合处理。本分支只接受自愿、单次的[赞赏](#赞助)，不影响软件功能，也不构成任何回报承诺。

## 功能

- **任务栏挂件**：图标 + 百分比紧贴时钟左侧；电量 ≤15% 变红，充电显示蓝色闪电，设备休眠时变暗并保留上次电量。
- **单设备显示 + 滚轮切换**：连接多个设备时默认只显示一个，鼠标指向挂件滚动滚轮即可上下切换，切换时左右滑动淡入淡出（约 0.19 秒）；右键菜单"一次只显示一个设备（滚轮切换）"可关闭，恢复全部并排。
- **固定尺寸、统一图标**：单设备挂件宽度恒定（不随电量数字位数、设备类型或是否充电变化），电量按等宽数字位左对齐、"%" 单独占位，图标与数字间距固定为 3 像素；图标仍按设备类型区分（沿用原项目图标），但图标格宽度取全设备最大宽度后固定，切换设备不会改变整体宽度；充电闪电只在有设备正在充电时才占位，其余情况挂件更紧凑。
- **托盘模式**：每个设备一个带数字的图标，低电量时弹通知；任务栏竖直摆放或找不到时自动回退。
- **同类设备区分**：两只鼠标/两个手柄会在角上标最多 3 个字母（`MX`、`PRO`，实在分不清就用数字）。
- **显示选项**：15 套品牌配色（Razer 绿、Logitech 蓝、SteelSeries 橙……）、多显示器分别显示、图标压在百分比上方、透明任务栏底色板。
- **刷新策略**：每 60 秒轮询一次，插拔设备或系统唤醒时立即刷新。
- **右键菜单**：逐设备显示/隐藏/左右移动、立即刷新、开机启动、语言切换、选择显示器、检查更新、赞助、退出。
- **多语言**：内置 13 种语言（简繁中文、英、德、西、法、日、俄、波兰、巴西葡语、土耳其、阿拉伯、希伯来），也可放入自定义词条文件即时生效。

## 安装

从 [Releases](https://github.com/fuyue521/Wireless-Device-Battery-Monitor-CN/releases/latest) 下载 `Wireless-Device-Battery-Monitor-CN-Setup-1.2.2.exe`，按中文向导安装即可，**不需要管理员权限**。便携版和详细安装说明见[使用说明](docs/usage.md#安装)。

## 许可与致谢

- 本分支与上游一致，以 **GNU GPLv3 或更高版本** 发布，见 [LICENSE](LICENSE)。
- 原作者 **krisgfx**（bimbikri）与所有上游贡献者：<https://github.com/krisgfx9/Wireless-Device-Battery-Monitor>
- 上游贡献者完整名单（共 96 人）与各自角色：[CONTRIBUTORS.md](CONTRIBUTORS.md)
- 随附 [HeadsetControl](https://github.com/Sapd/HeadsetControl) 4.3.0（GPLv3），版权归其贡献者，见 [THIRD_PARTY_NOTICES.txt](installer/THIRD_PARTY_NOTICES.txt)。
- 图标作者 nik-txt；各品牌协议细节来源于 HeadsetControl、OpenRazer、Solaar、rivalcfg 等开源项目的公开逆向成果（详见各驱动文件头注释）。
