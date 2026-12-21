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
| Redragon Evision 接收器 | `320F:226F` 的 `FF1C:0092` collection（K1NG M999 等仅为代表型号，共享 PID 不代表具体型号）：2.4 GHz 接收器，只读查询真实百分比与充电态（状态 1/2 为充电，不推断满电）；无有效读数时报告休眠、当前百分比未知并保留 1800 秒宽限。固定显示名 `Redragon wireless mouse`。仅承诺单个接收器对应单个鼠标的型号级单实例身份；同型号多个鼠标/接收器或接收器加线缆不分别识别。**未实机验证。** |
| 耳机 / 手柄 | HECATE G5 Max、MOJHON 手柄、XIBERIA K03S、DARKRIM SHADOW 等 |

完整型号清单见源码 `src/drivers/` 下各驱动的注释（每个文件头部都标注了协议出处）。
