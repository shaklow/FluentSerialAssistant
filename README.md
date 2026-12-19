<div align="center">
  <img src="logo.png" alt="Fluent 串口助手 Logo" width="96" height="96">
  <h1>Fluent 串口助手</h1>
  <p>基于 C++17、Qt 6 Widgets 和 FluentQtWidgets 的跨平台串口调试工具。</p>
  <p>
    <a href="https://github.com/txp666/FluentSerialAssistant/releases/latest"><img src="https://img.shields.io/github/v/release/txp666/FluentSerialAssistant?label=%E6%9C%80%E6%96%B0%E7%89%88%E6%9C%AC" alt="最新版本"></a>
    <a href="LICENSE"><img src="https://img.shields.io/github/license/txp666/FluentSerialAssistant?label=%E8%AE%B8%E5%8F%AF%E8%AF%81" alt="许可证"></a>
    <img src="https://img.shields.io/badge/%E5%B9%B3%E5%8F%B0-Windows%20%7C%20macOS%20%7C%20Linux-0a7aca" alt="平台">
  </p>
  <p>
    <a href="README_EN.md">English</a> · 简体中文 ·
    <a href="https://serial.modusignal.cn/">官网</a> ·
    <a href="https://github.com/txp666/FluentSerialAssistant/releases/latest">下载</a> ·
    <a href="CHANGELOG.md">变更记录</a> ·
    <a href="CONTRIBUTING.md">贡献指南</a> ·
    <a href="CODE_SIGNING_POLICY.md">Code signing policy</a>
  </p>
</div>

Fluent 串口助手提供现代 Fluent 风格的串口终端，覆盖连接、收发、显示、协议解析、绘图、自动化和导出等常用调试流程，支持 Windows、macOS 和 Linux。

## 界面预览

<p align="center">
  <picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/show-zh-dark.gif"><img src="docs/images/show-zh-light.gif" alt="Fluent 串口助手操作演示" width="860"></picture>
</p>

<table>
  <tr>
    <td width="50%"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/main-window-zh-dark.png"><img src="docs/images/main-window-zh-light.png" alt="终端工作台"></picture><p align="center">终端工作台：多标签会话、日志着色和流量统计</p></td>
    <td width="50%"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/plot-window-zh-dark.png"><img src="docs/images/plot-window-zh-light.png" alt="曲线窗口"></picture><p align="center">曲线窗口：按协议提取字段并实时绘图</p></td>
  </tr>
  <tr>
    <td width="50%"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/protocol-editor-zh-dark.png"><img src="docs/images/protocol-editor-zh-light.png" alt="帧协议编辑器"></picture><p align="center">帧协议编辑器：字节结构、字段和校验一目了然</p></td>
    <td width="50%"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/data-table-zh-dark.png"><img src="docs/images/data-table-zh-light.png" alt="数据表格"></picture><p align="center">数据表格：按帧查看 HEX、文本和校验结果</p></td>
  </tr>
  <tr>
    <td colspan="2"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/protocol-analysis-zh-dark.png"><img src="docs/images/protocol-analysis-zh-light.png" alt="协议解析：按地址查看三个设备的实时字段，并在同一张图上比较曲线"></picture><p align="center">协议解析：按地址查看三个设备的实时字段，并在同一张图上比较曲线</p></td>
  </tr>
</table>

## 下载安装

在 [Releases](https://github.com/txp666/FluentSerialAssistant/releases/latest) 下载对应平台的安装包，每个安装包都附带 `.sha256` 校验文件。

| 平台 | 安装包 | 说明 |
| --- | --- | --- |
| Windows x64 | `FluentSerialAssistant-X.Y.Z-windows-x64-setup.exe` | 安装程序，需要管理员权限，默认安装到 Program Files |
| macOS（Apple 芯片和 Intel） | `FluentSerialAssistant-X.Y.Z-macos-universal.dmg` | 打开后把应用拖到“应用程序”文件夹 |
| Linux x64 / arm64 | `FluentSerialAssistant-X.Y.Z-linux-{x64,arm64}.deb` | `sudo apt install ./FluentSerialAssistant-X.Y.Z-linux-x64.deb` |

macOS 版本未经 Apple 公证，首次打开被系统阻止时，请在“系统设置 → 隐私与安全性”中点击“仍要打开”。安装后的更新可在应用内完成，见[应用内更新](#应用内更新)。

### Arch Linux

每次 push、PR 或手动运行 **Arch Linux package** 工作流，都会分别在原生 Arch Linux（x86_64）和 Arch Linux ARM（aarch64）容器中构建对应架构 的 `.pkg.tar.zst` 包、运行测试，并检查安装后的 GUI、CLI 和 MCP。成功后，在该次 GitHub Actions 运行的 **Artifacts** 下载 `fluent-serial-assistant-archlinux-<x86_64 或 aarch64>-<commit>`，解压后安装：

```bash
sha256sum -c SHA256SUMS
sudo pacman -U ./fluent-serial-assistant-*.pkg.tar.zst
fluent-serial-assistant
```

包版本包含源码版本、提交计数和短哈希，产物保留 14 天。包使用系统 Qt 6.12 或更高版本，包含 `FluentSerialAssistant`、`fluentserial-cli`、`fluentserial-mcp` 和桌面启动器。文档位于 `/usr/share/doc/fluent-serial-assistant`。安装前先更新 Arch 系统；更新应用时安装新的 Arch 包，应用内的 DEB 自动安装流程不适用于此包。

`shaklow/FluentSerialAssistant` 的 `main` 构建通过后，也会发布两个架构的 软件源输入包，并通过 `ERHAI_REPO_DISPATCH_TOKEN` 触发 [myarchrepo](https://github.com/shaklow/my-arch-repo#客户端配置) 导入和签名。该令牌只需对软件源仓库拥有 Actions 读写权限。已有软件源的用户可用 `sudo pacman -Syu myarchrepo/fluent-serial-assistant` 安装或升级。

本地构建：在仓库根目录初始化子模块后，以普通用户执行：

```bash
git submodule update --init --recursive
cd packaging/arch
makepkg -s --check
```

启动器在桌面环境默认使用 X11，Wayland 桌面需要 XWayland，也可通过 `QT_QPA_PLATFORM` 选择其他平台。串口设备通常属于 `uucp` 组；按实际设备权限把当前用户加入对应组，再注销并登录。

## 功能特性

### 连接与收发

- 顶部可直接选择端口、波特率并连接。左侧调试侧栏默认收起，展开后可拖动分隔条调整宽度，保留高级连接参数、协议模板和自动化设置。
- 紧凑发送区直接切换文本 / HEX 和行结束符。「快捷发送」列出已启用的常用包，按包保存的格式发送，保留编辑框里正在输入的内容。

- 扫描串口并显示端口名、描述、厂商、VID/PID 和序列号；支持常用及扩展波特率、数据位、校验位、停止位、流控、RTS 和 DTR。
- 文本或 HEX 发送，可选 None、CR、LF、CRLF 行结束符；接收和发送可分别选择 UTF-8、GBK、ASCII、Latin1 编码。
- 毫秒级循环发送、最近 20 条发送历史，以及按块大小和间隔分块发送文件。
- 多标签会话：每个标签独立连接一个串口，新标签复制当前配置。
- 内置虚拟串口对：开启后两个会话可分别连接 `VIRTUAL-A` 和 `VIRTUAL-B` 互相收发，无需安装驱动。

### 显示与分析

- 终端工具栏的「原始字节」以字节偏移、HEX 和 ASCII 查看收发流，每行 16 字节，RX / TX 各保留最近 64 KiB，可复制选中行。清空终端会重置字节偏移。

- 终端支持文本、HEX、混合显示，时间戳、自动滚动和暂停显示，发送记录可自定义颜色，并实时统计收发总量、速率和连接时长。
- 自动断帧：按接收间隔、帧头、帧尾或固定长度分割记录。
- 终端搜索：关键字或正则、区分大小写、高亮跳转，并可只看接收或发送记录。
- 内容着色：内置 ESP-IDF、日志等级、成功与失败、AT 指令响应等预设，也可按关键词或正则自定义颜色。
- 波形视图可与串口日志切换。曲线标签各自选择协议，支持 FireWater、JustFloat、普通文本数值、JSON 和二进制字段。可预览样例、筛选字段、设置通道的倍率和偏移，或导出 CSV。
- 画布模式可自由排布波形、图像、数值、量程条、原始数据、发送按钮、数值调节和开关，并切换逐飞 V1/V2、FireWater、JustFloat 或 RawData。
- 数据表格：按帧查看时间、方向、来源、长度、HEX、文本和校验结果，支持排序、过滤、复制，并可定位回终端记录。

### 协议与工具

- 帧协议模板：在可视化编辑器中定义帧头、长度、命令、载荷、校验和帧尾，校验可从指定偏移开始计算，用样例或最新接收帧检查解析结果；启用后接收记录会标注命令和校验状态。
- 协议解析窗口：在模板中定义载荷字段和设备地址，直接查看实时数值，勾选字段即可在同一张图上比较不同设备、不同模板的曲线。
- 校验工具：CRC16-Modbus、CRC16-CCITT、CRC32、LRC、XOR、SUM8，可手动计算或在发送时自动追加；可跳过开头和末尾的字节（如帧头、帧尾），校验码插在末尾跳过的字节和换行符之前。
- Modbus RTU：生成常用读写请求、自动追加 CRC，并解析响应摘要。

### 自动化

- 常用包：分组、备注、启用/停用、批量发送、排序和 JSON 导入导出。
- 宏命令：多步骤发送、步骤延时、等待文本或 HEX 响应、循环运行、失败中止，并导出 CSV 结果。
- 自动应答：按文本、HEX 或正则匹配，立即或延时发送应答，并在记录中标记来源。
- 脚本插件：内置 JavaScript 运行器，通过受控的 `serial` API 收发数据、读取记录和写日志。
- AI 控制：通过本地 IPC、CLI 和 MCP 服务复用 GUI 当前会话，见 [AI、CLI 与 MCP 控制](#aicli-与-mcp-控制)。

### 记录与导出

- 会话记录导出为 TXT、CSV 或 BIN。
- 自动日志按 TXT、CSV、BIN 记录收发数据，文件名包含时间、串口名和波特率，可按单文件大小滚动。
- 将接收的原始数据保存到文件。

### 界面与设置

- 浅色、深色、跟随系统主题和自定义主题色；界面字体、终端等宽字体、字号和自定义字体导入。
- Windows 11 上可开启云母效果。
- 简体中文和 English 无需重启即可切换。
- 恢复上次的串口参数、发送内容、常用包、宏命令、自动应答规则和文件发送参数，可选启动后自动连接；侧栏卡片记住折叠状态。
- 配置保存在系统标准的用户配置目录，不写入 Windows 注册表；升级时自动迁移旧版安装目录中的配置。

## 逐飞助手兼容工具

工作台顶部可切换「终端 / 逐飞工具」，终端顶部连接栏提供「网络连接」入口。先连接设备，再切换逐飞工具；工具默认整合在主界面，切回终端时继续接收和解析数据。每个会话拥有独立的工具状态。点击「弹出窗口」可将整套工具放到独立窗口，关闭窗口或点击「返回主界面」即可还原；也可通过「弹出面板」单独查看波形、图像或参数。

工具窗口与网络连接对话框统一使用项目已有的 FluentQtWidgets 控件，随应用切换浅色/深色主题。手柄快捷键栏点击后直接按组合键录入，Backspace/Delete 清除绑定；编辑绑定或发送内容时不会触发手柄发送。

TCP Client 需要填写对端 TCP Server 的 IP 与监听端口；`127.0.0.1` 指当前电脑。若提示连接被拒绝，请先检查地址、端口及对端服务。首次连接失败不会自动重试；成功连接后掉线才按「自动重连」设置重试，期间可点击「取消连接」或取消勾选「自动重连」停止。

| 功能 | 支持内容 |
| --- | --- |
| 固件协议 | SeekFree V1、V2 和 Printf；处理串口/TCP 拆包、粘包及协议校验 |
| 虚拟示波器 | V1 的 8 通道、V2 的 16 通道；通道名称/显隐/数值、暂停、显示全部、跟随、固定坐标轴、鼠标缩放和平移 |
| 波形文件 | JSON 保存/加载、CSV 导出、图表 PNG 导出 |
| 摄像头图传 | 二值、灰度、RGB565；V1 X/Y/XY 边线、V2 边线和矩形标注；像素查看、缩放、旋转、阈值二值化、PNG/BMP/JPEG 查看与保存 |
| 图像录制 | 带时间戳的无损 PNG 帧录制、逐帧/进度拖动、0.1×–2×回放 |
| CCD | V2 的 8/16 位 CCD 数据与通道颜色 |
| 参数调试 | 8 通道 float32 参数，名称/范围/步进可修改；手动发送或明确开启「调整后立即发送」 |
| 虚拟手柄 | W/A/S/D、方向键及自定义快捷键/文本，发送时追加 CRLF；编辑输入框时禁用快捷发送 |
| 网络 | TCP 客户端、TCP 服务端（最多 16 个客户端，可选目标）、UDP；收发、日志、宏与现有工具共用工作台 |

这份 RT1064 库 `libraries/zf_components/seekfree_assistant.*` 使用 **V1** 协议，应选择 `SeekFree V1 / RT1064`。采用官方新版 V2 例程时选择 `SeekFree V2`，两种帧格式不同。Printf 方式接收 `speed:1,2,3\n` 或 `1,2,3\n`。调参命令对应固件的参数 1–8，V1/V2 的校验位置分别处理，不修改单片机端已有协议。

摄像头分辨率单边最多 4096，且总像素数不超过 4 百万；波形每通道保留最近 120,000 点。网络/无线流需要重新同步时使用「重置接收」。UDP 本地端口为 0 时由系统分配；TCP 服务端和 UDP 的绑定地址决定监听的网卡。多设备混用时，先在客户端下拉框选择对应设备，再进行图像/波形解析。

录制文件采用本项目的 `.fsavideo` 格式，波形 JSON 标记为 `FSA.SeekFreeWave/1`；原版逐飞助手的专用导出文件格式尚未验证兼容。此实现依据 [逐飞助手官方仓库](https://gitee.com/seekfree/seekfree_assistant) 和 RT1064 固件协议独立编写。测试包含真实固件发送函数生成的报文、内置虚拟串口调参往返及 TCP/UDP 回环；实体 RT1064 板卡和无线模块仍需联调。

## 快速上手

1. 选择串口并设置波特率、数据位、校验位、停止位和流控，点击“连接”。
2. 在终端查看收发记录；需要时开启时间戳、自动断帧或切换 HEX 显示。
3. 在发送区输入文本或 HEX，选择行结束符和编码后发送；可勾选校验自动追加或循环发送。
4. 首次点击终端工具栏的波形按钮并确认解析设置，中央区域即显示波形。再次点击可返回串口日志；当前协议模板已定义数据字段时，会直接带入模板和字段。
5. 在左侧“协议模板”中点击“编辑协议”定义帧格式和载荷字段，保存后勾选“启用”，直接打开数据与曲线解析窗口。
6. 用常用包、宏命令、自动应答或脚本插件把重复操作自动化。
7. 点击终端工具栏最左侧的扫把按钮，同时清空终端和收发计数；用 TXT、CSV、BIN 导出记录。

### 协议解析窗口

1. 点击“编辑协议”，在“字段解析”区域按 1 / 2 / 4 / 8 B 或 Float32 / Float64 添加数据字段；字段按整帧字节顺序排列，同一行显示类型、整帧位置、原始 HEX、解析值和状态。选中一行后，在固定的右侧属性区设置名称、载荷内起点、数值类型、字节序、倍率和加值；右侧“模板设置”常驻显示，集中提供新建、切换、保存和删除操作；下方通过字段选择框配置帧头、长度、设备地址、命令、校验和帧尾。
   可上下拖动数据字段调整顺序，载荷偏移随之更新。字段值按“原始值 × 倍率 + 加值”换算，保存后生效。字节图始终显示，字段列表的色块和 HEX 底色与字节图对应；点击字节图或列表中的字段可联动查看属性；新建或切换到没有保存样例的模板、修改协议配置时，会自动生成匹配样例，并重算长度和校验；也可直接粘贴 HEX 或使用“最新接收”分析实际数据；这类样例在修改名称、倍率等配置时保留原始字节，清空样例后继续编辑可恢复自动生成。样例缺少数据时明确显示缺失字节数。
2. 同一总线上有多个设备时，设置地址字节数和地址在整帧中的偏移，解析窗口会按地址的 HEX 字节分组；不区分地址时选择“不区分设备地址”。同一个模板最多定义 32 个载荷字段，未定义时按载荷字节显示 CH1、CH2 等。
3. 勾选左侧协议模板的“启用”即可打开解析窗口；关闭窗口后可点击“解析数据与曲线”再次打开，沿用当前协议和曲线勾选。需要解析多种帧格式时，在窗口中勾选多个模板。
4. 列表显示设备地址、字段和当前值。勾选多个模板时，来源同时显示地址和模板名。悬停在当前值上可查看更新时间，拉宽左侧面板也可显示时间列。勾选“曲线”即可绘制，共用以秒为单位的时间轴。点击顶部“数据面板”可收起或展开左侧，收起后继续采集和绘图，并显示图例。窗口最多显示 256 个数据字段，同时绘制 32 条曲线；曲线保留最近 12,000 个点。关闭后再次打开或重启应用会保留曲线勾选。
5. 暂停、隐藏、最小化或关闭窗口时停止采集；清空后保留字段和勾选，更改参与解析的模板或保存模板修改后清空历史。校验失败的帧不更新数值，缺少的字段显示“—”。原始串口流按模板长度字段或固定载荷长度重组分批接收的数据；没有长度信息时，请在接收设置中先配置断帧。已断帧的数据块会跳过长度越界的残缺候选，继续解析后续帧；原始流仍等待声明长度，避免误切载荷中的帧头。

### 波形视图

- 波形和串口日志、原始字节在中央区域切换。点击波形标签栏的「+」可创建另一组曲线，标签保持各自的解析配置。左上角的协议按钮可修改当前标签的解析设置。
- FireWater 数值用逗号分隔，每行以 LF 结束，例如 `imu:1.5,-2,0.25\n`，也可省略 `imu:`。JustFloat 每个值用小端 Float32 编码，帧尾为 `00 00 80 7F`。两种数值协议均按顺序生成 CH1、CH2 等通道，会自动拼接多次接收的数据。
- 用文本或 HEX 样例预览解析结果；二进制字段可配置类型、字节偏移、大小端、比例和偏移，并从完整帧或协议模板载荷中取数。
- 协议编辑器中的“创建曲线”直接带入当前模板、字段和样例；终端工具栏也会优先使用当前已配置数据字段的模板。模板模式共用字段定义、收帧与校验逻辑，按设备地址分别绘图，可通过“编辑协议”返回编辑器。保存同名模板后，关联曲线同步字段并清空旧数据，开始重新采样。
- 点击工具栏的“通道数据”可展开或隐藏右侧面板，隐藏后曲线占满空间，数据接收和通道设置继续保留。列表显示各通道的颜色和最新值，勾选通道控制曲线显隐；拖动中间分隔条可调整列表宽度。
- “通道设置”默认收起，点击可单独展开或隐藏。选中通道后设置倍率和偏移，按“显示值 = 解析值 × 倍率 + 偏移”同步更新已有曲线、新数据和 CSV 导出；解析值保留，可用“重置当前通道”恢复。二进制字段先应用解析设置中的比例和加值，再应用这里的倍率和偏移。
- 每个标签的通道设置独立，清空数据后按通道名称保留；更换解析配置或载荷模板后重置，关闭标签后不保留。
- 曲线只采集创建后收到的数据，切换视图或标签期间继续采样。暂停或关闭标签可停止采集；每组曲线最多显示 32 个通道。

### 画布模式

需要编写 MCU 端数据发送或调参回报时，可参考 [设备端 C99 示例库](examples/device-protocols/README.md)。

1. 点击终端工具栏的「画布」，在左上角选择协议，再点「+」添加控件。RT1064 库选择 `SeekFree V1 / RT1064`，新版逐飞固件按实际协议选择 `SeekFree V2`。
2. 在「编辑布局」中拖动标题移动控件，拖动右下角调整大小。打开波形控件的齿轮，勾选要绘制的 CH 通道。数值和量程条各绑定一个通道。原始数据控件可切换 UTF-8 或 HEX。
3. 数值调节控件通过齿轮设置发送格式、上下限和步进。完成布局并连接设备后，可点击「发送」，也可打开控件上的「自动发送」，在数值修改确认后下发。自动发送默认关闭，连接断开时也会关闭。
4. 开关控件也可选发送格式，并设置开、关对应的值，默认为 1 和 0。拨动开关就会发送。固件回传的数据可用独立数值控件查看。
5. 数值调节和开关的齿轮在使用时也可打开。逐飞画布中新建控件默认使用逐飞参数，通道为 1–8。其他画布中新建控件默认使用文本模板。已配置控件沿用保存的发送格式，模板内容应与固件接收的命令一致。
   - **文本模板**使用 `kp:%.2f` 并选择 `LF` 行尾。输入 1.25 时发送 `kp:1.25` 和换行。`%f` 保留六位小数，`%d` 截断小数部分，`%%` 输出字面百分号。模板中也可输入 `\n`、`\r`、`\t` 和 `\\` 转义。
   - **HEX 模板**可填 `AA 01 %% 55`。输入 1.25 时发送 `AA 01 00 00 A0 3F 55`，其中 `%%` 替换为四字节小端 Float32。
6. 发送按钮可发送固定文本、HEX 或逐飞参数。协议、控件配置和布局会自动保存。
7. 添加「图像」控件后，选择与设备一致的逐飞 V1/V2、FireWater 或 JustFloat 协议。逐飞图像可叠加设备上报的边线和矩形。VOFA+ 图像用控件齿轮里的「图像 ID」选择，默认是 0。图像和波形可以共用同一个串口，图像按比例缩放。
   - **FireWater** 使用 `image:ID,字节数,宽,高,格式\n` 图像头，随后发送指定数量的原始图像字节。
   - **JustFloat** 将同样五个字段按小端 Int32 发送，接两个 `00 00 80 7F` 标记，再发图像字节。
   - 支持 VOFA+ 的图像格式，包括 Gray8（24）、RGB565（7）、RGB888（13）、JPEG（27）、PNG（28）和 SVG（34）。JPEG、PNG、SVG 等自带尺寸的图像文件可以将宽高填为 `-1`。图像数据上限为 16 MiB，解码上限为 4096 像素单边、4 Mi 像素总量。
8. 同时调试多个设备时，先为每个设备建立并连接一个会话。打开接收控件的齿轮，用「数据来源」选择会话，再用「输入协议」指定该控件的协议。可选「跟随画布协议」使用顶部的默认协议。顶部「数据流」按会话、协议和控件列出绑定，双击控件可修改。关闭来源会话后，其控件会等待来源恢复。应用重启后，按相应会话编号重新建连，或重新选择来源。
9. 添加「3D 姿态」控件，绑定同一采样帧里的轴数据。欧拉角可选度或弧度，X、Y、Z 分别对应横滚、俯仰、航向，模型采用 Z-Y-X 旋转顺序。四元数绑定 X、Y、Z 和标量 W。可用 FireWater 发送 `imu:10,-5,30\n` 测试欧拉角。波形控件可独立设置 1–128 点移动平均，设为 1 保留原采样。多个控件可同时绑定同一数据流，发送和调参控件沿用画布所在会话。

### 弹出会话

右键点击顶部会话标签，选择「弹出会话」。可以将独立窗口移到另一块屏幕。点击原会话标签会显示该窗口。点击独立窗口的「移回主窗口」或关闭窗口，会话会回到原标签。弹出和归位期间仍可收发数据，画布数据源和 MCP 会话 ID 保留。用标签上的关闭按钮可以结束会话。

### 内置虚拟串口对

1. 打开“设置”，开启“内置虚拟串口对”。
2. 在两个会话中分别选择 `VIRTUAL-A` 和 `VIRTUAL-B` 并连接；端口列表未更新时点击刷新。
3. 在任一端发送数据，另一端即可收到；也可配合自动应答规则测试请求与响应。

虚拟串口对只在同一应用实例内可用，不影响物理串口。它原样转发字节，不模拟波特率和流控；另一端未连接时发送的数据会被丢弃。

### 应用内更新

1. 启动后自动检查更新；没有新版本或无法联网时不弹窗。也可在“设置 → 应用更新”手动检查。
2. 发现新版本后先显示版本号和界面语言的更新说明，点击“下载并安装”才开始下载。
3. 下载使用 4 路并行连接，显示进度并可随时取消；服务器不支持分段下载时自动改用单连接。
4. 文件大小和 SHA-256 校验通过后交给系统安装，必要时会请求权限，应用保存配置后退出。

## AI、CLI 与 MCP 控制

应用运行时，可通过 `fluentserial-cli` 或 `fluentserial-mcp` 控制 GUI 当前会话。GUI 始终是串口唯一的使用者，CLI 和 MCP 通过当前用户私有的本地 IPC 复用它的连接、协议解析、记录和波形视图，不会与 GUI 抢占串口。

```bash
fluentserial-cli ports
fluentserial-cli status
fluentserial-cli send-hex --hex "01 03 00 00 00 02 C4 0B"
fluentserial-cli records --direction rx --limit 20
fluentserial-cli plot --plot-protocol keyValue --plot-field "free sram" --clear
```

CLI、MCP 需与应用使用同一版本。架构、MCP 客户端配置、全部工具和 IPC 约定见 [AI 控制、CLI 与 MCP 文档](docs/ai-control.md)。

## 从源码构建

### 获取源码

项目以 Git 子模块引入 `FluentQtWidgets`：

```bash
git clone --recursive https://github.com/txp666/FluentSerialAssistant.git
cd FluentSerialAssistant
```

已克隆但没有拉取子模块时：

```bash
git submodule update --init --recursive
```

### 环境要求

- CMake 3.21+ 和 Ninja
- Qt 6.12，包含 Widgets、SerialPort、Svg、Network、Qml 和 Core5Compat 模块（Qt 安装器中勾选 Qt Serial Port 和 Qt 5 Compatibility Module）；与发布工作流 `.github/workflows/release.yml` 中的 `QT_VERSION` 一致
- Linux 另需 `libgl1-mesa-dev`、`libxcb-cursor0` 和 `libxkbcommon-x11-0`

### Windows（MinGW）

`CMakePresets.json` 默认使用 `C:/Qt/6.12.0/mingw_64` 和 `C:/Qt/Tools/mingw1310_64`，路径不同时请修改预设。

```powershell
cmake --preset mingw-release
cmake --build --preset mingw-release --parallel
.\build\mingw-release\FluentSerialAssistant.exe
```

Debug 构建使用 `mingw-debug` 预设。链接时提示 `cannot open output file FluentSerialAssistant.exe: Permission denied`，通常是旧程序仍在运行。

### macOS 和 Linux

可以用 [aqtinstall](https://github.com/miurahr/aqtinstall) 安装 Qt，以 macOS 为例：

```bash
pip install aqtinstall
aqt install-qt mac desktop 6.12.0 clang_64 -O ~/Qt -m qtserialport qt5compat
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
```

Linux 把 `mac desktop 6.12.0 clang_64` 换成 `linux desktop 6.12.0 linux_gcc_64`。Qt 装在 Qt 安装器或 aqtinstall 的默认位置（`~/Qt`、`C:\Qt`）时，CMake 会自动使用其中最新的 Qt 6.12 及以上版本；装在其他位置时，用 `-DCMAKE_PREFIX_PATH=<Qt 目录>` 指定。

### 运行测试

```bash
ctest --test-dir build/release --output-on-failure
```

测试默认随项目构建，使用 Qt 的 offscreen 平台运行，不需要显示器或真实串口。

### VS Code

仓库内置 `.vscode/tasks.json`：`Ctrl+Shift+B` / `Cmd+Shift+B` 执行 Debug 构建，`F5` 构建并启动调试。Windows 下复用 MinGW 预设，macOS 和 Linux 下使用 `build/vscode-debug` 或 `build/vscode-release` 目录。

## 发布

Release 工作流在 GitHub Release 发布时运行；Arch 包工作流在每次 push、PR 或手动触发时运行。

1. 更新 `CMakeLists.txt` 中的版本号、`CHANGELOG.md` 和 `docs/release-notes/vX.Y.Z.md`，并推送到 main。
   发布说明直接从正文开始，不写一级标题（Release 页和应用内更新对话框已显示版本号）；先写中文，英文放在 `## English` 一行之后，应用只显示界面语言对应的部分。
2. 在 GitHub 上以 `vX.Y.Z` 为标签和标题发布 Release。
3. 工作流先把该 Release 标为预发布，在三个平台上运行测试并构建安装包，并在 Intel Mac 上启动一次 macOS 安装包里的应用；全部校验通过并上传后，再转为正式版并标记为最新。构建失败时它保持预发布，应用内更新不会看到它。

产物包括 Windows x64 安装程序、macOS 通用 DMG（同时含 Apple 芯片和 Intel 版本）、Linux x64/arm64 DEB 及各自的 `.sha256` 文件。同一个 DMG 还以 `macos-arm64.dmg` 的名字再发布一份，0.1.24 及更早版本的应用内更新只认这个名字。Windows 发布支持 SignPath Foundation 的免费开源 Authenticode 签名：配置后先签名 `FluentSerialAssistant.exe`，再构建并签名安装程序，见 [SignPath 设置说明](docs/signing/SIGNPATH_SETUP.md)。

本地打包可使用 `scripts/package_release.ps1`（Windows 便携包），三平台安装包的底层脚本为 `scripts/package_windows.ps1`、`scripts/package_unix.sh` 和 `scripts/create_deb_package.sh`。

## 目录结构

```text
.
├── .github/workflows/   # Release 测试与打包工作流
├── docs/
│   ├── ai-control.md    # AI、CLI 与 MCP 控制说明
│   ├── images/          # README 截图
│   ├── release-notes/   # 各版本发布说明
│   └── signing/         # 代码签名配置说明
├── packaging/
│   ├── linux/           # Linux 桌面入口
│   └── windows/         # Inno Setup 安装程序定义和翻译
├── scripts/             # 打包脚本
├── signing/signpath/    # SignPath 签名产物配置
├── src/
│   ├── app/control/     # 会话控制接口和本地 IPC
│   ├── app/core/        # 协议、校验、绘图解析、编码、更新等通用逻辑
│   ├── app/resources/   # Qt 资源、图标和翻译
│   ├── app/serial/      # 串口封装和内置虚拟串口对
│   ├── app/view/        # 主窗口、设置页、曲线、协议编辑器等界面
│   │   └── workbench/   # 终端工作台，按功能拆分为连接、终端、发送、宏、脚本等文件
│   ├── cli/             # 命令行工具
│   └── mcp/             # MCP stdio 服务
├── tests/               # Qt Test 自动化测试
└── third_party/FluentQtWidgets/
```

## 许可证

本项目采用 GNU General Public License v3.0 or later，详见 [LICENSE](LICENSE)。项目依赖的 `FluentQtWidgets` 同样采用 GPL-3.0-or-later，分发本项目或其派生版本时需遵守 GPL 的源代码开放和再分发要求。

## 相关项目

- [FluentQtWidgets](https://github.com/txp666/FluentQtWidgets)

## Code signing policy

Free code signing is provided by [SignPath.io](https://signpath.io/), with a
certificate from [SignPath Foundation](https://signpath.org/), after the
project's open-source application is approved. Team roles, release controls,
signed artifact scope, and the privacy statement are documented in the
[code signing policy](CODE_SIGNING_POLICY.md) and [privacy policy](PRIVACY.md).
