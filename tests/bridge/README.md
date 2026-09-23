# 透传应用层测试

使用主机 C 编译器构建，不连接或烧录开发板。示例命令在工程根目录执行，输出位置可自行调整：

```text
gcc -std=c11 -Wall -Wextra -Werror -I tests/bridge -I HLY/Inc HLY/Src/app_bridge.c tests/bridge/test_bridge.c -o test_bridge.exe
```

运行生成的测试程序，成功时显示 `bridge tests passed`。

测试覆盖二进制双向转发、输入合并、总线接收保护间隔、忙状态暂存、发送失败重试、缓存满时停止读取、错误统计、两路发送超时、计时回绕，以及 4096 字节流顺序保持。

这里模拟的是驱动接口，不验证真实串口时序和电气行为。发送统计表示驱动接受的数据，不表示对端确认收到。仍需实板检查 PB5 方向切换、波特率、持续负载和通信双方的收发协调。
