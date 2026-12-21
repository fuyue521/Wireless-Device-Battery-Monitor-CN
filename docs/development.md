# 开发与构建

## 构建

需要 MSYS2 的 MinGW-w64 工具链（支持 C++17 的 g++、`windres`、`make`），无第三方库。
PATH 上还可能有别的旧版 g++（例如 6.3.0，会拒绝 C++17），而且 `make` 默认不在 PATH 上，
所以每条构建命令前先切到 MSYS2：

```powershell
$env:PATH='C:\msys64\mingw64\bin;C:\msys64\usr\bin;'+$env:PATH
```

```bat
:: 产出 WirelessBattery.exe（需要上面 PATH 里的 g++ 与 windres）
build.bat
```

或使用 Makefile（`make` 也在上面 PATH 的 `C:\msys64\usr\bin` 里）：

```bash
make          # 编译
make test     # 编译并运行单元测试（协议字节解析、任务栏定位等）
make clean
```

资源（图标、清单、13 种语言）由 `windres` 编译进 exe，编译参数与上游一致：`-std=c++17 -Os -static -s`。

## 打包安装程序

```bat
:: 1) 先构建出 WirelessBattery.exe
build.bat
:: 2) 在 dist\ 生成当前版本的安装包
installer\build-installer.cmd
```

脚本会校验 `third_party\headsetcontrol\headsetcontrol.exe` 的 SHA-256（`e371da04…`），不符则中止；首次运行会自动下载 HeadsetControl 4.3.0。

安装脚本 `installer/Wireless-Device-Battery-Monitor-CN.nsi` 使用 NSIS 3.x（`winget install NSIS.NSIS`），中文界面、`RequestExecutionLevel user`、LZMA 压缩。

## 目录结构

```
Wireless-Device-Battery-Monitor-CN/
├─ src/                 Win32 主体：任务栏挂件、托盘、菜单、i18n
│  └─ drivers/          70+ 个厂商驱动（只读电量协议）
├─ lang/                13 种语言词条（zh-CN.txt 为中文）
├─ res/                 图标、清单、版本资源
├─ tests/               单元测试
├─ installer/           NSIS 安装脚本 + 构建脚本 + 第三方声明
├─ docs/                截图、使用/开发文档与协议笔记
├─ linux/               实验性 Linux 版（GTK4 托盘）
├─ Makefile / build.bat
└─ README.md
```

## 翻译

界面词条是纯文本的 `lang/*.txt`，格式为 `英文原文 = 译文`，支持 `{name}`、`{percent}` 具名占位符。
想改中文措辞直接编辑 `lang/zh-CN.txt`；想加语言复制 `lang/_template.txt` 改名即可。
把文件放进 `%APPDATA%\WirelessBattery\lang` 可以覆盖内置词条，无需重新编译。

CI 与发版步骤见 [发布流程](releasing.md)。
