# GD32E230 的 CLion / GCC 环境

工程：`E:\GD32\Clion\UART_to_RS485`

依据原工程 `.cproject`：芯片为 **GD32E230G6U6TR**，Cortex-M23，无硬件 FPU；链接脚本分配 **32 KiB Flash / 6 KiB RAM**。如果实物型号不同，应先核对容量。

## 已接入的文件

| 文件 | 用途 |
| --- | --- |
| `CMakeLists.txt` | 编译应用、HLY、GD32 标准外设库、系统初始化、syscalls 和 GCC 启动文件；输出 ELF/HEX/BIN/MAP |
| `cmake/arm-none-eabi-gcc.cmake` | ARM GCC 交叉编译工具链，Cortex-M23 / Thumb / soft-float |
| `CMakePresets.json` | `gd32-debug`、`gd32-release` 两套配置 |
| `openocd/gd32e230-cmsis-dap.cfg` | 本机 OpenOCD 的 GD32E23x + CMSIS-DAP 配置 |

现有 `gcc_startup/startup_gd32e23x.S` 已经是 GCC 汇编启动文件，无需重写；继续使用 `ldscripts/gd32e23x_flash.ld`。原业务源码、固件库、Eclipse 工程和原 GD 定制 OpenOCD 配置保留。

## 本机工具

以前用于 STM32 的 `arm-none-eabi-gcc` 也是 ARM 裸机交叉编译器，本工程已实际编译验证可以复用。GD32 需要换用本芯片的外设库、启动文件、链接脚本和调试目标配置。

| 工具 | 路径 |
| --- | --- |
| C 编译器 | `E:/STM32CubeCLT/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin/arm-none-eabi-gcc.exe` |
| C++ 编译器 | `E:/STM32CubeCLT/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin/arm-none-eabi-g++.exe` |
| ARM GDB | `E:/STM32CubeCLT/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin/arm-none-eabi-gdb.exe` |
| CMake | `E:/STM32CubeCLT/STM32CubeCLT_1.21.0/CMake/bin/cmake.exe`，也可使用 CLion 内置版本 |
| Ninja | `E:/STM32CubeCLT/STM32CubeCLT_1.21.0/Ninja/bin/ninja.exe`，也可使用 CLion 内置版本 |
| OpenOCD | `E:/OpenOCD-20231002-0.12.0/bin/openocd.exe` |

换电脑时，把编译器加入 PATH，或设置 `ARM_TOOLCHAIN_ROOT` 为包含 `bin` 的工具链根目录。工具链文件有本机路径的自动探测，主构建脚本不依赖手工填写编译器。

## 在 CLion 中使用

1. 打开本工程根目录的 `CMakeLists.txt`，以 CMake 工程加载；若已经打开目录，执行 **Reload CMake Project / 重新加载 CMake 项目**。如果以前缓存过 Windows 编译器，执行 **Reset Cache and Reload Project / 重置缓存并重新加载**。
2. 在 **Settings → Build, Execution, Deployment → CMake** 中启用 `gd32-debug`、`gd32-release` 预设，平时选择 `gd32-debug`。CLion 导入的预设可能默认未启用。原有普通 Debug 配置也能使用，因为 `CMakeLists.txt` 会在 `project()` 前指定交叉编译工具链。
3. 选择 `UART_to_RS485` 目标并执行 **Build**。构建文件会自动覆盖 CLion 工具链里的 C/ASM 编译器选择；CMake 配置日志应显示 `GNU 14.3.1` 和 `arm-none-eabi-gcc.exe`。
4. 若想单独管理，可在 **Toolchains** 新建 `GD32 ARM GCC`，填入上表 C/C++ 编译器、CMake 和 Ninja，再让 CMake 配置选择它。无需修改之前的 STM32 工具链。
5. 板上调试需要另行选择 **ARM GDB**。如果当前 CLion 在 Toolchains 中显示 Debugger，就在那里设置上表 ARM GDB；若版本使用独立 **Debug Profiles**，就在调试配置中设置。编译器由 CMake 选择并不代表调试器也会自动切换。

参考：[CLion CMake 预设](https://www.jetbrains.com/help/clion/cmake-presets.html)、[CLion 工具链](https://www.jetbrains.com/help/clion/how-to-create-toolchain-in-clion.html)。

## 命令行编译

在工程根目录的终端中执行：

```powershell
cmake --preset gd32-debug
cmake --build --preset gd32-debug

cmake --preset gd32-release
cmake --build --preset gd32-release
```

产物分别位于 `cmake-build-debug` 和 `cmake-build-release`：

- `UART_to_RS485.elf`：带符号的固件，用于调试。
- `UART_to_RS485.hex`、`UART_to_RS485.bin`：烧录镜像。BIN 起始地址为 `0x08000000`。
- `UART_to_RS485.map`：链接布局；`compile_commands.json`：编译命令。

`src/*.c`、`HLY/Src/*.c` 和标准外设库源文件会自动收集，增加 C 文件后再次构建即可。当前项目只启用 C 与汇编；以后添加 C++ 时还需启用 CXX 并设置相应选项。

## 烧录与调试（默认 GD-Link / CMSIS-DAP）

这是按工程已有探针类型准备的配置，尚未进行板上连接或烧录验证。实物探针若是 ST-Link / J-Link，应改为对应的接口配置。

新配置调用本机 OpenOCD 自带的 `target/gd32e23x.cfg`，该目标使用 `stm32f1x` Flash 驱动，这是这份 GD32E23x 目标脚本的实现。原 `openocd_gdlink/openocd_gdlink.cfg` 指定 `gd32e23x` 驱动，面向 GD 定制 OpenOCD，不能直接假定适用于本机通用版本。

在 **OpenOCD Download & Run** 配置中填写：

- Target：`UART_to_RS485`；Executable：对应构建目录的 `UART_to_RS485.elf`。
- OpenOCD executable：上表 OpenOCD 路径。
- Board config：`openocd/gd32e230-cmsis-dap.cfg`。
- Debugger：上表 ARM GDB；入口断点可选 `main`。

也可以在工程终端执行以下命令。**flash 目标会实际擦写芯片**，连接并确认目标板之后再运行：

```powershell
cmake --build cmake-build-debug --target flash
```

仅启动 GDB 服务：

```powershell
cmake --build cmake-build-debug --target gdb-server
```

此服务持续运行，GDB 地址为 `localhost:3333`，结束时按 Ctrl+C。使用 CLion 自带的 OpenOCD 调试配置时，无需再手动启动此服务。

## 验证与现有代码情况

2026-09-13 使用本机 GCC 14.3.1 完整重建 Debug 和 Release，均为 0 错误、0 警告：

| 构建 | Flash | RAM（包含链接脚本预留堆栈） |
| --- | --- | --- |
| Debug（-Og / -g3） | 7836 B / 32768 B | 3544 B / 6144 B |
| Release（-Os） | 7132 B / 32768 B | 3544 B / 6144 B |

OpenOCD 新配置已通过无硬件的解析检查；这不等于已连接或烧录实物。

时钟频率打印已使用 `PRIu32` 匹配 `uint32_t`；syscalls 中有意不用的形参已用 `(void)` 标明，原有占位接口行为保留；延时变量声明已改为 `static volatile`。Flash 中的 `.preinit_array`、`.init_array`、`.fini_array` 已用链接脚本的 `READONLY` 属性标记为只读，消除了 RWX 加载段。该属性需要支持它的 GNU ld，本机工具链已验证通过。未关闭原有警告检查。

已检查两种构建的 ELF：Flash 加载段为读/执行，RAM 加载段为读/写；RAM、堆和栈的关键符号地址与修改前一致。完整重建日志位于 `.environment-check/debug-warnings-fixed.log` 和 `.environment-check/release-warnings-fixed.log`。

以上构建数据为当时的环境验证记录，不代表当前固件大小。当前系统先使用内部 IRC8M 以 8 MHz 启动，再由 `drv_clock_init()` 配置 PLL 至 72 MHz，不使用外部晶振。

## 当前运行模式：Modbus RTU 转发网关

`main.c` 现在调用 `app_modbus_init()` 和 `app_modbus_poll()`。TTL 侧是唯一上游主站，RS485 侧接从站；一个完整请求转发出去，等待匹配应答，再返回 TTL。原 `app_bridge.c/.h` 保留作普通字节透传备选，但没有在主循环中运行，不能与网关共用串口同时运行。

### 接线与参数

- TTL：USART1，PA2 发送、PA3 接收；RS485：USART0，PB6 发送、PB7 接收，PB5 控制 /RE 和 DE。
- 两侧默认均为 **115200、8N2**，与此前普通透传的 8N1 不同。上位机和从站必须同步设置。
- `HLY/Inc/app_modbus.h` 使用 `APP_MODBUS_TTL_*` 和 `APP_MODBUS_RS485_*` 分别配置两侧波特率与格式，也集中配置超时。支持 8N2、8E1、8O1；8N1 仅用于非标准设备兼容。
- 上游每次只发一个请求，收到应答后才发下一笔；网关忙时的新请求会丢弃并计数，不排队执行潜在过期写命令。
- 默认完整应答等待时间为 500 毫秒；故障后隔离迟到数据 500 毫秒，再返回异常。115200 波特率时，上游超时建议至少 1500 毫秒；慢设备或低波特率须增大相应配置。广播后上游至少等待 150 毫秒（当前波特率；包含下游发送和 100 毫秒处理等待）。

### 支持范围

功能码 `01/02/03/04/05/06/0F/10/16/17` 会检查请求长度、数量、字节数和地址范围。其他合法单播功能码默认透明转发，由实际从站解释，应答按地址、功能码、CRC 和基本长度匹配；如需恢复严格拒绝，可将 `APP_MODBUS_ALLOW_UNKNOWN_UNICAST` 设为 0。地址 1～247 保持原地址转发，不建立本地寄存器表。地址 0 仅转发已知且合法的广播写操作，不返回任何应答。参数结构不合法返回异常 03；CRC 错误或保留地址的请求静默丢弃。

应答检查 CRC、地址、功能码、长度/字节数，以及写操作的地址/数量/数据回显；有效的从站异常应答原样返回。读应答本身不携带起始寄存器地址，因此不能声称按寄存器地址匹配读应答。

`modbus_rtu.c/.h` 负责 CRC 和分帧。每路一个 256 字节帧槽位，通过串口中断记录字符完成时间，使用微秒时钟判断 t1.5/t3.5，并检查接收硬件是否仍在采样。高速串口采用 750/1750 微秒阈值；不高于 19200 波特率时按字符时长计算。完整帧一次提交发送，不能再使用原来的字节流读取接口消费这些串口。

### 异常恢复和状态

- 帧内间隔错误、硬件接收错误或超过 256 字节的帧整帧丢弃，经过完整静默间隔重新同步；帧槽位未取走时拒绝覆盖旧帧。
- 驱动忙时保留当前请求/应答，但等待有上限；转发路径不可用返回 0A，目标应答超时返回 0B。
- 发送超时按实际帧长与波特率计算，并额外留出 50 毫秒裕量。卡住时中止发送，RS485 驱动恢复接收。已经发出的请求不自动重试，包括读请求；尤其不能因超时自动重复写操作。
- 恢复期间丢弃迟到应答，完成隔离后才通知上游。RTU 没有事务编号，超过隔离窗口、且地址/功能/长度相同的极迟应答无法绝对识别。恢复窗口须按设备最坏响应时间调整。
- 应答时限以最后一个字节的到达时间为准；如果它在截止点前到达，状态机会额外等待必需的 t3.5 静默完成封帧，但不会让截止点后的字节或持续占线无限续期。
- 正常状态 LED 每 500 毫秒翻转；通信故障锁存为常亮，但状态机继续恢复和服务。`app_modbus_get_stats()` 提供故障位、状态和错误计数；`app_modbus_clear_faults()` 只清告警，`app_modbus_clear_stats()` 只清累计统计，二者都不重发请求。
- 主循环应至少每毫秒运行一次。约 2 秒的独立看门狗只在主循环完成协议和诊断调度、且毫秒节拍前进至少 10 毫秒后刷新。SysTick 停止时，即使串口中断不断唤醒主循环也不会继续喂狗；无通信流量的正常空闲不受影响。内核异常会记录原因后软件复位，调试器暂停内核时看门狗自动冻结。
- 时钟、串口或看门狗初始化失败时，统一关闭中断和 SysTick，保持 RS485 接收及 LED 常亮；不继续喂狗，已经启动的看门狗仍可触发硬件复位。

### SWD 诊断入口

连接调试器后直接查看全局变量 `g_app_health`：`reset_flags` 是本次启动的硬件复位来源，`last_fault` 是上一次 NMI/HardFault/SVC/PendSV 复位原因，`startup_status` 表示初始化结果，`modbus` 是每 100 毫秒更新的统计快照。

向 `g_app_health.command` 写入 `1` 可清故障灯，写入 `2` 可清累计统计，写入 `3` 可同时清除；主循环处理后会把命令自动清零，并在 `command_result` 中记录结果。该入口只通过 SWD 内存访问，不占用 Modbus 地址，也不会与真实从站地址冲突。

当前工程不调用动态内存，链接脚本默认堆为 0，仍完整预留 2 KiB 栈并带 SRAM 越界断言。当前 Debug/Release 构建 RAM 均为 4608 B / 6144 B（75.00%）；如以后引入 `malloc`，必须显式增加 `__heap_size` 并重新检查余量。

主机测试可通过 `tests/run_tests.ps1` 一次执行，详见 `tests/modbus/README.md`；普通透传回归测试保留在 `tests/bridge`。已覆盖真实驱动代码在模拟寄存器下的控制流程，以及异波特率/异格式网关。实物验收步骤见 `tests/HARDWARE_ACCEPTANCE.md`，实际引脚波形和独立看门狗复位仍须上板确认。

协议依据：[Modbus 串行规范 V1.02](https://www.modbus.org/file/secure/modbusoverserial.pdf)、[应用协议 V1.1b3](https://www.modbus.org/file/secure/modbusprotocolspecification.pdf)。
