# 支持设备

| 类别 | 覆盖范围 |
| --- | --- |
| 罗技 | HID++ 1.0/2.0 鼠标与键盘、G435 等耳机 |
| 雷蛇 | 鼠标、键盘、耳机（含 Barracuda） |
| 赛睿 / 海盗船 / HyperX / Astro / NZXT / 美商海盗船 | 鼠标、耳机、底座 |
| 游戏手柄 | Xbox、PlayStation DualSense/DualShock、Switch Pro、Steam Controller、八位堂、飞智（Vader 4 Pro 需切 DInput 模式）、北通、盖世小鸡 |
| 真无线耳机 | Galaxy Buds、AirPods、Jabra、JBL、漫步者（部分）、水月雨；MCHOSE V9 Pro / V9 Turbo 系列、AULA A7Pro、XIBERIA K03S |
| 蓝牙设备 | 任何 Windows 能报电量的蓝牙外设 |
| 手机 | 通过 Phone Link 连接的手机电量 |
| 国产键鼠 | ATK/VXE、玄派 PD87M（`320F:5088` 2.4G 接收器，支持电量及充电状态）、MCHOSE（含 K99 V3 `3837:3033`、Mix 87-III `3837:300D` 键盘与 A5 Pro/Pro Max）、Rapoo、Kysona、Pulsar、G-Wolves、Endgame、VAXEE、WLmouse、Finalmouse、AULA（含 F99 MAX、X9 Ultra 鼠标）、iLovBee B98（`258A:01BB` 2.4G 接收器）、SONiX（含 FEFC `0C45:FEFC`）、Redragon/Areson、Delux/Ajazz（含 AK992、AJ200/AJ200P）、Attack Shark、达尔优、雷柏、PMOKEY WAVE 75（WOBKEY）、Akko V9 Dash Pro / Dash V9 Ultra、VGN Dragonfly Turbo、CROCIRIS X7、DEXP GS Flare、Fantech Raigor、DARKRIM SHADOW、Solakaka SM809 Pro、Scyrox V12M、Thunderobot ML903 NearLink、Press Play ICARUS V2、AJAZZ AJ159NL P 等 |
| 耳机 / 手柄 | HECATE G5 Max、MOJHON 手柄、XIBERIA K03S、DARKRIM SHADOW 等 |

完整型号清单见源码 `src/drivers/` 下各驱动的注释（每个文件头部都标注了协议出处）。

## Sinowealth 接收器（`258A:002F`）

Redragon M602-KS 等使用该接收器的鼠标。`258A` 是 Sinowealth 的共享厂商 ID，`002F` 也不证明具体鼠标是 M602-KS；驱动只按下列完整 collection 形状匹配，不按产品名匹配，显示名固定为 `Sinowealth wireless mouse`。

- 传输：2.4 GHz 接收器；接口 1、厂商页 `FF00`、用途 `0001`、8 字节特征报告，无输入和输出报告。只以零访问方式打开特征报告句柄，只发送两条只读特征查询。
- 链路与电量：先发 `05 80 00 00 00 00 00 00`，等待约 100 ms 后取回；回显为 `05 80` 且链路字节为 `1` 才发 `05 90 00 00 00 00 00 00`。取回 `05 90` 回显、标志 `0x11` 和 0–100 的真实百分比才算成功，不把 101 截成 100。
- 输出与失败：成功为一个 Mouse 观测，`via` 为 `2.4 GHz receiver`，非充电、非满电、非休眠，宽限为 0。成功后设置型号级与实例级 claim；任何失败都不产生观测或 claim，下一轮重新从链路检查开始。两段等待和全部特征控制调用共用同一个 4 秒截止时间。
- 身份限制：只承诺一个接收器对应一个鼠标的型号级单实例身份；同型号的多个鼠标/接收器，以及接收器与线缆，都不分别识别；显示名和路径不参与身份。
- 验证：**未实机验证**。仅有模拟 HID 传输测试、Windows 编译和静态检查；协议依据是 OpenMouse-Project `mouse-protocol` 的 Redragon M690 Pro 测试记录及上游 `2c90c5c` 的 Sinowealth 驱动与测试先例。上游记录曾在 M602-KS 上核对，不代表 CN 已实机验证。
