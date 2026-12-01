# Fluent Serial Assistant 设备端协议示例

库采用 C99，通过写入回调输出数据。将 `src/fsa_device.h` 和 `src/fsa_device.c` 加入 RT1064、STM32 等固件工程。`FsaWriter.write` 接入设备的 UART、USB CDC 或 TCP 写入函数，将设备收到的字节逐个交给 `fsa_receive_command()`。

## 运行 Arduino 示例

将示例库 ZIP 用 Arduino IDE 的「添加 .ZIP 库」导入，再打开 `Fluent Serial Device Protocols → SerialDevice` 示例。修改 `mode`，烧录后在 Fluent Serial Assistant 连接设备，默认使用 `115200` 波特率。波特率需与设备上的 `baudRate` 一致。

| 示例模式 | 画布选择 | 设备回报 | MCP 采集协议 |
| --- | --- | --- | --- |
| `Mode::FireWater` | FireWater | 文本采样和图像 ID `0` | `fireWater` |
| `Mode::JustFloat` | JustFloat | 二进制采样和图像 ID `0` | `justFloat` |
| `Mode::RawData` | RawData | `kp:1.25`、`switch:1` 等文本回报 | `keyValue` |

FireWater 和 JustFloat 模式每 50 ms 发送一组采样，每秒发送一张 16 × 8 的 Gray8 测试图。添加「波形」与「图像」控件，给图像控件设置 ID `0`。`CH1` 是当前 `kp`，`CH2` 是开关值，`CH3` 是用于观察滚动曲线的变化值。

## 调参与回报

| 画布控件 | 文本模板及行尾 | HEX 模板及行尾 |
| --- | --- | --- |
| 数值调节 | `kp:%.2f`，选择 LF | `AA 01 %% 55`，行尾选「无」 |
| 开关 | `switch:%d`，选择 LF，开/关值设为 `1`/`0` | `AA 02 %% 55`，行尾选「无」 |

`%%` 表示四字节小端 Float32。示例固件将 `kp:1.25\n` 或 `AA 01 00 00 A0 3F 55` 应用到同一个变量。可发送带 LF 的 `get:kp` 和 `get:switch` 查询当前值。RawData 模式回报对应的文本字段。FireWater 和 JustFloat 模式则立即回报一组包含当前值的采样。

这些调参命令是本示例定义的，设备端和上位机模板需要约定一致。JustFloat 示例接收文本指令，但设备发往上位机的采样与回报保持二进制格式。

用 MCP 时，先调用 `telemetry_configure`，再用 `serial_send_text` 或 `serial_send_hex` 发送。把发送返回的 `telemetryCursor` 传给 `telemetry_check_value` 的 `after`。FireWater 和 JustFloat 选择 `CH1` 或 `CH2`，RawData 选择 `kp` 或 `switch`。例如发送 `kp:1.25` 后，检查目标值 `1.25`。MCP 配置详见项目的 `docs/ai-control.md`。

## C 接口

| 接口 | 用途 |
| --- | --- |
| `fsa_send_firewater` | 发送 1–32 个有限浮点数，使用逗号分隔并以 LF 结束 |
| `fsa_send_justfloat` | 发送 1–32 个小端 Float32，帧尾为 `00 00 80 7F` |
| `fsa_send_image` | 发送 FireWater 或 JustFloat 图像头，接着发送调用方提供的像素或图片文件字节 |
| `fsa_send_raw` | 原样发送字节，可用来发送自定义 JSON 或二进制协议 |
| `fsa_receive_command` | 处理分批到达的文本或 HEX 指令，返回参数名、写入值或查询命令 |
| `fsa_send_parameter_value` | 回报 LF 结尾的键值文本 |

`fsa_send_image()` 按 VOFA+ 图像格式编号发送。Gray8（24）、RGB565（7）和 RGB888（13）的像素可紧凑排列，也可逐行按 4 字节对齐。RGB565 请提供小端字节序。JPEG（27）、PNG（28）和 SVG（34）传入已有图片文件字节，宽高可设为 `-1`。上位机支持 16 MiB 图像载荷、最长 4096 像素一边和最多 4,194,304 像素。库在发送前检查声明尺寸，图片文件的实际尺寸由上位机解码读取。[FireWater](https://www.vofa.plus/docs/learning/dataengines/firewater/) · [JustFloat](https://www.vofa.plus/docs/learning/dataengines/justfloat/) · [图像格式](https://www.vofa.plus/docs/learning/dataengines/picture_format/)

写入回调需在返回前消费报告写入的字节。它可以短写，库会继续发送其余字节。返回 `0` 表示失败。若一帧已部分发出，先让接收端重新同步，再发送后续帧。同一链路的多个发送者应依次发送整帧，尤其是图像头和载荷。接收新会话时，用 `{0}` 初始化一个新的 `FsaCommandReader`。

使用小数点为 `.` 的 C 数值区域设置。FireWater 和文本回报使用 `snprintf` 的浮点格式化。有些嵌入式工具链需启用该功能，例如 newlib-nano 需要链接选项 `-u _printf_float`。波形或图像的 JustFloat 编码使用定长字节。

## 在电脑上试运行

从仓库根目录运行以下命令。`fsa_device_demo` 可以模拟设备端收发，输入走 stdin，协议字节走 stdout。

```bash
cmake -S examples/device-protocols -B build/device-protocols
cmake --build build/device-protocols
ctest --test-dir build/device-protocols --output-on-failure
printf 'kp:1.25\nswitch:1\nget:kp\n' | build/device-protocols/fsa_device_demo raw
printf 'kp:1.25\n' | build/device-protocols/fsa_device_demo justfloat | od -An -tx1
```

`libfsa_device.a` 是本机编译的静态库。在固件工程里使用目标 MCU 工具链重新编译两份源码。若固件项目使用 CMake，也可用 `add_subdirectory()` 引入并链接 `fsa_device`。

源码沿用项目的 GPL-3.0-only 许可，许可文本在仓库根目录和示例库 ZIP 中。
