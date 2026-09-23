# Modbus RTU 网关主机测试

在工程根目录使用主机 GCC 编译。这里的 `gd32e23x.h` 模拟中断、节拍及看门狗接口，不连接或烧录硬件。

建议使用完整回归入口（编译器不在 PATH 时显式指定）：

```powershell
./tests/run_tests.ps1 -Compiler 'E:\Clion\bin\mingw\bin\gcc.exe'
```

脚本默认把中间文件放在系统临时目录 `UART_to_RS485-tests`，可用 `-OutputDirectory` 指定其他目录。任何编译或断言失败都会立即停止。

完整回归包括 6 组核心/驱动测试、22 个默认网关场景及 12 个异参数网关场景。异参数组合为 TTL→RS485：115200/8N2→9600/8E1、9600/8O1→115200/8N2、19200/8E1→38400/8O1、57600/8N1→19200/8N2；每组验证截止点前应答、255 字节应答和两侧硬件错误后恢复。原有 0～19 场景中的部分调度等待专门针对默认速率，异参数运行限定为 18/20/21。

新增的看门狗测试使用真实 `drv_watchdog.c`，检查初始化失败不喂狗、节拍冻结、回绕、时间倒退及空闲运行。启动测试直接执行真实 `main.c` 的三条失败路径，检查 SysTick 停止、中断屏蔽、LED 常亮及 RS485 接收状态。`tests/uart/test_uart.c` 链接真实 `drv_uart.c` 和 `drv_rs485.c`，模拟 USART 与 DMA，检查四种串口格式、完整 256 字节 DMA 发送、DMA/TC 与 DE 顺序、循环 DMA 接收、中止发送及接收错误恢复。

下面保留协议测试的单独编译方法：

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -I HLY/Inc HLY/Src/modbus_rtu.c tests/modbus/test_rtu.c -o test_rtu.exe
./test_rtu.exe

gcc -std=c11 -O2 -Wall -Wextra -Werror -DTEST_SYSTICK -I tests/modbus -I inc src/systick.c tests/modbus/test_systick.c -o test_systick.exe
./test_systick.exe

gcc -std=c11 -O2 -Wall -Wextra -Werror -DTEST_HEALTH -I tests/modbus -I HLY/Inc HLY/Src/app_health.c tests/modbus/test_health.c -o test_health.exe
./test_health.exe

gcc -std=c11 -O2 -Wall -Wextra -Werror -I tests/modbus -I HLY/Inc -I inc HLY/Src/modbus_rtu.c HLY/Src/app_modbus.c tests/modbus/test_gateway.c -o test_gateway.exe
foreach ($scenario in 0..21) {
    ./test_gateway.exe $scenario
    if ($LASTEXITCODE -ne 0) { throw "网关测试失败：$scenario" }
}
```

协议核心测试：已知 CRC、各功能码校验分支、请求数量和长度限制、写应答回显、异常响应、256 字节接收、257 字节溢出、帧槽位占用、硬件错误、t1.5/t3.5、9600 波特率和计时回绕。计时测试验证微秒换算、待处理节拍补偿和中断屏蔽状态恢复；诊断测试验证启动快照、周期刷新和三种清除命令。

22 个网关场景覆盖：双向请求应答、地址/长度不匹配、错误 CRC、广播无应答、读取广播拒绝、未知单播功能码透明转发、写超时不重发、迟到应答隔离、两路发送卡住、驱动错误/忙、主站违规流水请求、超长帧、255 字节完整应答、硬件错误、帧内间隔错误后的恢复、截止点前最后一字节的 t3.5 封帧边界、快速应答，以及按实际参数计算的长帧往返和两侧错误恢复。

这些测试验证协议和状态机逻辑，不验证真实波特率、中断延迟、SysTick 计时精度和 PB5 电气时序。仍需进行实际设备联调。
