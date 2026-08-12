# LN882H LiteOS-WiFi — J-Link 断点调试

基于 **J-Link + arm-none-eabi-gdb** 的源码级断点调试。比"改代码→烧录→看 printf"快得多：
单步、看寄存器/变量、设条件断点、捕获 fault。

## 环境已确认
- GDB: `%CROSS_TOOLCHAIN_ROOT%\bin\arm-none-eabi-gdb.exe`
- J-Link: `D:\Program\SEGGER\JLink_V642c\JLinkGDBServerCL.exe`（在 PATH 上）
- Debug 镜像: `build-liteos-wifi-dbg/bin/liteos_m_wifi.elf`（`-ggdb` 全符号，无优化）

## 用法（三步）

### 1. 先把 Debug 镜像烧进板子
调试用的 `.elf` 和**烧进 flash 的镜像必须是同一次 Debug 构建**（否则行号/符号对不上）。
```
烧 build-liteos-wifi-dbg/bin/flashimage.bin  （用你的烧录工具 / JFlash）
```

### 2. 一键启动调试
双击或在终端运行：
```
project\liteos_m_wifi\debug\run_gdb.bat
```
它会：起 J-Link GDB server → 连 GDB → 加载符号 → `monitor reset/halt` → 设好断点。
停在 reset，GDB 提示符里敲 `continue` 开跑。

### 3.（或手动两窗口）
- 窗口 A：`start_gdbserver.bat`（保持开着）
- 窗口 B：`arm-none-eabi-gdb -x project/liteos_m_wifi/debug/debug.gdb`（在仓库根目录跑）

## 首批断点（已预设，见 debug.gdb）
| 断点 | 用途 |
|---|---|
| `HalHwiDefaultHandler` | **抓"中断走到了 LOS 默认handler"**——命中即说明 VTOR/hwiForm 把 wifi 的 ISR 覆盖了 |
| `HalExcHardFault` / `MemFault` / `BusFault` | 抓异常，看 fault 寄存器+栈 |
| `wifi_rf_calibration` / `wifi_rf_preprocess` / `rf_do_rfpll_single_cal_ln882h` | RF 校准卡死排查（单步看轮询的 RF 寄存器读回值） |
| `wifi_rf_image_cal` | TX 镜像校准入口 |
| `main` | boot 起点 |

## 常用 GDB 命令
```
continue            继续跑到下一个断点
step  / next        单步（step=进入函数，next=跨过）
until <行号>        跑到某行
p/x *(volatile uint32_t*)0x40012008   读 RF/PHY 寄存器（改地址）
p/x SCB->VTOR       看 VTOR 现在指向哪（我的 __Vectors 还是 LOS hwiForm）
info registers      全部 CPU 寄存器
bt                  当前调用栈
info breakpoints    列断点；delete N 删；clear <函数> 清
monitor reg         J-Link 看所有寄存器
load                （可选）通过 J-Link 重新下载 .elf——需 J-Link 认得 flash 算法，
                    LN882H 若不在设备库则失败，改用步骤 1 的烧录工具
```

## 排查 VTOR 问题的最快路径
1. `run_gdb.bat` → `continue`。
2. 若停在 `HalHwiDefaultHandler`：`bt` 看是哪个 IRQ 编号，`p/x SCB->VTOR` 确认被改没。
   （`LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0` 应已让 LOS 不接管向量表。）
3. 若停在 `wifi_rf_preprocess`：`step` 进 `rf_pll_cal_all_freq_point_ln882h`，
   到 `rf_do_rfpll_single_cal_ln882h` 的 `do{}while`，`p/x *(volatile uint16_t*)0x40012008`
   看 PLL 完成位（bit9=0x0200）有没有置位。

## VS Code（可选）
`.vscode/launch.json` 提供了 **attach** 模式（不重新烧录，附加到已运行的板子）。
前提：装 **Cortex-Debug** 扩展。F5 前 `Build liteos_m_wifi (Debug)` 任务保证符号最新。
（launch 模式会触发 J-Link 下载，LN882H 若不在 J-Link 设备库会失败，故用 attach。）
