# Rule60 V3 6095 三模 Vial 固件

## 发布版本

当前发布版本 **v1.1.1**：`rule60_6095_vial_trimode_v1.1.1.bin`（57,908 字节）。

```
SHA-256: 4f1150091d0453c2c89d59deebdf96f0b8ec64b5804a5225928df186650a47e3
```

发布规格：

- USB：VIA 协议 9、Vial 协议 6，32 层 2208 键位，内嵌 Vial 定义 748 字节
- 2.4G：原装接收器 32 字节通道，Vial Web 免侧载加载，重连和超时重试不串包
- 128 个宏，宏内容共享 3125 字节缓冲区
- Tap Dance、Combo、Key Override、Alt Repeat Key 各 128 项
- 12 KiB EEPROM 镜像，外置 Flash 双槽断电保护

已知限制：

- `RULE60_DEEP_SLEEP` 深睡仍是实验特性，发布固件默认不启用
- 官方 `vial.rocks` 会因接收器同时暴露两个 `FF60:61` 接口而静默退出，请使用仓库内的 `vial-web-6095`
- 接收器丢失后只能更换同型号原装接收器，配对依赖 `Fn+V` 长按
- 32 层及 128 项高级功能已通过干净构建和存储布局检查，仍建议逐项实板验证
- Vial 的 Key Override 层掩码固定为 16 位，Layer Tap 键码也只支持层 0–15；其他层切换键码可以使用全部 32 层

历史上的 **v1.1.0** 是更改状态灯前的版本，需要时可用对应源码重新构建。**v1.0.0** 与仓库内实机验证通过的 8 层 V9 二进制 `rule60_6095_vial_trimode_2g4_vial_v9.bin` 完全一致。

原厂文件 `6095-4-0822.bin` 的 USB VID/PID 为 `FFFE:0063`。主控丝印是 `HFD22Q01A`。USB 基址 `0x40014000`、USB 中断 14、EXTI 基址 `0x40001800` 和 QSPI 基址 `0x40003000` 都符合 WB32 寄存器映射，因此选 `WB32FQ95` 作为兼容编译目标。原厂启动代码使用 12 MHz 外部晶振、72 MHz 主频，与 Vial-QMK 的 WB32FQ95 默认配置一致。

实板刷机日志确认引导设备为 WB32 DFU（`342D:DFA0`），引导版本为 0.4，应用写入地址为 `0x08000000`。引导程序上报的芯片 ID 为 `0x3A50E980`，Flash 为 256 KiB，SRAM 为 36 KiB。构建采用与容量对应的 `WB32FQ95xC` 链接脚本。芯片订货型号仍待确认。

矩阵 GPIO 取自原固件偏移 `0xB784`（列）和 `0xB7BC`（行）。矩阵扫描函数逐列拉低并读取 5 行，QMK 对应 `ROW2COL`。Vial 布局取自同 VID/PID 的 [6095 商家 VIA 定义](https://thekeebs.store/blogs/huong-dan-su-dung/huong-dan-su-dung-rule60-v3-mach-6095-3-modes)，保留拆分退格、ISO 回车、Shift 和底排选项。

将此目录复制到 Vial-QMK `dd43959ae5c08d8a28d38a1acf7b04e86b14a344` 的 `keyboards/rule60/trimode_6095`，从 Vial-QMK 根目录构建。

```sh
make rule60/trimode_6095:vial
make rule60/trimode_6095:vial_trimode
make rule60/trimode_6095:vial_trimode RULE60_DEEP_SLEEP=yes
```

`vial_trimode` 对应三模无光 PCB 的 32 层最大规格版，当前产物为 `rule60_6095_vial_trimode_v1.1.1.bin`，用 Esc + Enter 解锁 Vial。已验证的 8 层 V9 保留为 `rule60_6095_vial_trimode_2g4_vial_v9.bin`（与 v1.0.0 完全一致）。`vial` 对应有线测试版 `rule60_6095_vial_usb_prototype.bin`。用 `make rule60/trimode_6095:vial_trimode RULE60_PERSISTENT_SETTINGS=no` 可以构建三模 RAM 版。有额外灯珠的版本可编译 `RULE60_UNDERGLOW=yes` 启用 QMK 底灯效果，使用 PC15 上的第 2–31 颗灯珠，第一颗留给状态灯。光效由 QMK 提供，需确认实板灯带接法。

新版从 `0822` 固件恢复 Windows、Windows Fn、macOS、macOS Fn 四层默认键位和拆分键位。按 Fn+M 切换 Win/Mac，Windows 层的 Fn+Win 切换 Win 键锁定。长按 Fn+Backspace 3 秒会重置 Vial 键位、宏、高级功能设置和系统层，恢复默认连接模式。开机优先使用上次手动选择的模式。上次是有线且本次无 USB 枚举时，自动进入 2.4 GHz。Vial 改键、宏、Tap Dance、Combos、Key Overrides、Alt Repeat Key、QMK Settings 和鼠标键可经 USB 配置，由三模共用。[Vial 功能手册](https://get.vial.today/manual/)

Vial 显示编号 0–31 的 32 层。0–3 为 Win、Win Fn、Mac、Mac Fn，4–31 默认为透明键。要启用自定义层，可在对应的 Fn 层分配 `MO(4)` 至 `MO(31)`，然后在目标层设置键位。在 Fn 层分配时，按住 Fn 和该按键即可临时使用目标层。[Vial 层切换说明](https://get.vial.today/manual/layers.html)

无线经 PA9/PA10 上的 UART1 使用原装 CH582F 和原装接收器。USB 默认开启 NKRO，无线在 6 键基本报文之后发送额外按键位图。等待无线应答时按顺序处理按键报文，可在长宏执行中继续发送。无线已连接且空闲 10 分钟，或回连失败 20 秒后，固件释放 PB7 让无线模块休眠。普通构建通过间隔扫描进入浅睡，收到按键后启动无线回连并暂存首键报文。[WB32 + CH582F 协议参考](https://github.com/emolitor/WestberryTech-WB32/blob/main/docs/wireless/ch582f-protocol.md)

USB 与 2.4G 的 Vial 配置、8 层键位和高级功能已在 V9 上实板验证。32 层最大规格版已完成编译和存储迁移检查，仍需实板验证。蓝牙配对与回连沿用原厂流程，充电检测、STOP 深睡和长宏报文队列仍需按测试清单逐项确认。

## STOP 深睡测试版

`rule60_6095_vial_trimode_8layers_btfix.bin` 是包含蓝牙修复的 LP4 STOP 测试版。进入深睡前等待状态灯熄灭、UART 空闲和待保存设置写入。使用五行矩阵、无线 UART RX 和 USB 数据线事件唤醒。唤醒后恢复系统时钟和矩阵扫描，再启动原无线模式回连。USB 供电检测 PB8 和矩阵 PC8 共用 EXTI[8]，因此保留 PC8 唤醒，USB 通过独立的 EXTI[18] 检测数据线事件。纯充电线插入时可能需要按键唤醒。STOP 电流、插线唤醒和短按首键仍需实板验证。[WB32FQ95 参考手册](https://www.westberrytech.com/uploads/file/WB32FQ95xx/EN_RM2905025_WB32FQ95xx_V01.pdf)

测试版从同一个 WB32 DFU 写到 `0x08000000`。拔掉 USB 后让无线键盘空闲 10 分钟，按一个普通键检查唤醒与重新连接，再插 USB 查看诊断。可回刷普通的 `rule60_6095_vial_trimode_8layers.bin`。

短按 Fn+Z/X/C 选择 Bluetooth 1/2/3。蓝牙槽位收到 CH582F 的 `0x36` 回连拒绝时，固件按 `0822` 的流程发起一次配对，蓝灯进入快闪。长按对应组合 3 秒也会发起配对。在系统蓝牙设置里查找 `6095ble-1/2/3`。

## 无线 Vial 透传

32 层固件在所有无线模式接收 CH582F 的 `0x81` Raw HID 并用 `0x91` 回复，交给原有 Vial 协议处理。6095 使用的 CH582F 会转发 `0x91`，但不会像普通报文一样返回 UART ACK，而且要等后续有效命令帧才提交响应。固件在 Raw HID 响应前后发送无副作用的模块版本查询：前一帧唤醒并同步无线模块，后一帧提交响应。`0x91` 本身只发送一次；连续第二个完全相同的非轮询请求按 Vial 超时重试处理，只确认而不生成重复响应，第三次则重新响应以容错。矩阵状态和解锁轮询不去重。[CH582F UART 报文](https://github.com/emolitor/WestberryTech-WB32/blob/main/docs/wireless/ch582f-protocol.md)

原装接收器保持 `0C45:FEFE`，同时暴露 64 字节和 32 字节两个 `FF60:61` 通道。键盘透传使用 32 字节通道，64 字节通道只处理接收器本地命令。官方 `vial.rocks` 要求 WebHID 选择结果恰好只有一个设备；Chrome 会为该接收器同时返回两个 Raw HID 接口，导致网页静默退出。仓库根目录的 `vial-web-6095` 保留官方 Vial Web 运行时，只修改连接逻辑以自动选择输入和输出均为 32 字节的接口。页面会读取 Vial UID 并自动加载固件内嵌定义，无需侧载 JSON，Tap Dance、Combos、Key Overrides 和 QMK Settings 均可使用。Vial Desktop 不会主动探测无魔术序列号的设备，仍需侧载 `6095-2.4G-VIA.json`，且只能提供 VIA 基础页面。原厂 `0822` 主控固件的 UART 状态机只处理 `0x5A/0x5B/0x5C`，没有无线 `0x81` 分支。

本地 Vial Web 需要安全上下文和 WebAssembly 线程响应头，从仓库根目录启动：

```sh
python3 tools/serve_vial_web.py
```

然后用 Chrome 打开 `http://127.0.0.1:8766/`，点击 **Start Vial** 并选择 `6095 2.4G`。

macOS 下可以在工作区根目录编译只读探针。它检查键盘回显、层数和 Vial UID，并输出休眠诊断。运行时关闭占用配置接口的 VIA 或 Vial。

```sh
clang tools/probe_6095_vial.c -framework IOKit -framework CoreFoundation -o /tmp/probe_6095_vial
/tmp/probe_6095_vial usb
/tmp/probe_6095_vial 2g4
/tmp/probe_6095_vial ble
```

先通过 USB 验证读取，再拔掉键盘线分别运行 2.4 GHz 和蓝牙探针。看到 `Verified` 才表示该路径能往返访问键盘的 Vial 数据。看到 HID 集合但无回显时，USB 写入成功只说明接收器收到了报告。

## 状态灯

状态灯使用原厂 `PC15` 上的第一个 GRB 像素。充电提示按原厂固件的电平组合读取 `PB8/PB9`，两路持续为低时亮白色约 5 秒。手动切换模式会结束正在显示的充电提示，让模式颜色立即可见。

| 操作 | 状态灯 |
| --- | --- |
| Fn+B 切换 USB | 白色闪 3 次 |
| Fn+V 切换 2.4 GHz | 黄色 |
| Fn+Z/X/C 切换蓝牙 | 蓝色 |
| Fn+M 切换系统 | Windows 蓝色闪 3 次，macOS 白色闪 3 次 |
| 长按 Fn+Backspace 3 秒 | 红、绿、蓝依次显示 3 轮 |
| 长按无线组合键 3 秒配对 | 对应颜色快闪，最长 60 秒 |
| 无线回连 | 对应颜色慢闪，最长 20 秒 |
| 收到无线连接成功回报 | 对应颜色常亮 3 秒 |
| 电池电量 76–100% | 连接后或跨档时绿色常亮 3 秒 |
| 电池电量 51–75% | 连接后或跨档时蓝色常亮 3 秒 |
| 电池电量 21–50% | 连接后或跨档时黄色常亮 3 秒 |
| 电池电量 6–20% | 红色提示 3 秒，随后持续慢闪 |
| 电池电量 0–5% | 红色提示 3 秒，随后持续快闪 |
| Caps Lock | 白色常亮 |

无线连接期间每 30 秒向 CH582F 查询一次电量。连接后的首次有效电量和后续跨档变化显示 3 秒，避免周期查询造成频繁闪灯；低电量告警会持续到接入 USB 或电量恢复。模式、充电或电量提示结束后，状态灯恢复显示主机的 Caps Lock 状态。充电输入电平和灯珠仍待实板验证。[6095 使用说明](https://thekeebs.store/blogs/huong-dan-su-dung/huong-dan-su-dung-rule60-v3-mach-6095-3-modes)

## 设置保存

原厂 `0822` 固件通过外置 SPI NOR 保存 VIA 键位和宏。原厂配置和变更记录位于外置 Flash 的 `0x000000–0x000FFF`，整理记录时使用 `0xD8` 擦除首个 64 KiB 块。Vial 版经原厂的 `PC12`（片选）、`PB3`（SCK）、`PB4`（MISO）和 `PB5`（MOSI）访问这片 Flash。[P25Q80SH 数据手册](https://www.puyasemi.com/download_path/数据手册/Flash%20芯片/P25Q80SH_Datasheet_V1.5.pdf)

Vial 最大规格版使用外置 Flash 的 `0x0F0000–0x0F8FFF`。启动时读取 `0x9F`，只有返回 `85 60 14`，并且这段区域为空或带有本固件的标记，才允许保存。区域为空时，首次修改设置才会写入。两份配置交替保存并校验，写入中断后优先恢复最近一份有效配置。遇到芯片 ID 不符、目标区域有其他数据或读写错误时，可继续在 RAM 中改键。

32 层固件会迁移旧版四层及 V9 八层 Vial 的有效配置，保留原有键位、宏和前 32 项高级设置；新增层和新增高级功能项初始化为空。升级前仍建议在 Vial 里用 **File → Save current layout** 存一份 `.vil`。旧版固件无法识别新的 32 层快照，回刷后需用备份还原键位与宏。[Vial 布局导入导出实现](https://github.com/vial-kb/vial-gui/blob/main/src/main/python/protocol/keyboard_comm.py)

Raw HID 的 32 字节诊断请求以 `70 36 30 39 35` 开头，字节 28–31 可填随机值检查回显，其余字节填零。STOP 测试版的响应版本是字节 5 的 `4`。按从零开始的偏移，字节 15 是存储状态，16–18 是 JEDEC ID，19 表示有尚未保存的更改，20 是电量（`255` 表示未知），21 表示无线休眠，22 表示无线已连接，23 表示请求经无线 UART 到达，24 表示编译时启用 STOP，25 是最近唤醒标志（位 0 为矩阵、位 1 为 UART、位 2 为 USB、位 7 表示执行过 WFI），26–27 是大端序的 STOP 进入次数。

## 实板测试和回刷

1. 保留 `6095-4-0822.bin`。`flash.log` 确认 49,164 字节已写入 `0x08000000`，并执行了 DFU 复位。
2. 在 QMK Toolbox 关闭 Auto-Flash，按 PCB 说明短接触点并插入 USB，等到日志出现 `WB32 DFU` 和 `342D:DFA0`。选择 `rule60_6095_vial_trimode_v1.1.1.bin` 后手动点 **Flash**。
3. 刷完后测试有线输入。如有需要，按 Fn+B 切换到 USB。在 Vial 查看层编号 0–31 并试配 `MO(31)`。临时修改一个普通按键，等待 2 秒，再拔 USB 并关闭电池开关，重新接上 USB 后测试该按键是否仍是修改后的键位。
4. 插入原装 `0C45:FEFE` 接收器并按 Fn+V 切换到 2.4 GHz。运行 `/tmp/probe_6095_vial 2g4`；只有 32 字节通道出现 `Verified` 才表示 Vial 请求和响应真正往返到键盘主控。
5. 保持键盘只使用电池和 2.4 GHz，启动 `tools/serve_vial_web.py` 并打开 `http://127.0.0.1:8766/`，不加载 JSON，直接连接 `6095 2.4G`。确认页面原生显示 32 层和每类 128 项 Vial 高级功能，修改一个普通按键并立即测试。短按 Fn+Z/X/C 测试蓝牙槽位，并检查第 3 步改过的按键。已有蓝牙配对无法连接时，长按对应组合 3 秒开始重新配对。
6. 在电池未充满且 Caps Lock 关闭时插入 USB，观察白灯是否亮约 5 秒。分别按 Fn+B、Fn+V、Fn+Z 和 Fn+M 核对颜色。无线连接后检查电量档位颜色，按 Caps Lock 确认白灯常亮；断开 USB 检查无线休眠后的首键能否到达主机。三种模式都可用同一组大于六键的和弦、长宏和鼠标键测试。
7. 确认可清除改键后，长按 Fn+Backspace 3 秒，观察红绿蓝提示并核对默认键位。断电后再启动，确认恢复持久化。
8. 如需回刷，按同样的方法进入 `342D:DFA0` WB32 DFU，选择 `6095-4-0822.bin` 写入 `0x08000000`，复位后检查有线和无线输入。

刷写地址和命令见 [QMK WB32 DFU 文档](https://docs.qmk.fm/flashing.html#wb32-dfu)。
