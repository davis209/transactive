# 列车 UDP 协议模拟器

使用 C# WinForms 开发，兼容 Visual Studio 2017 和 .NET Framework 4.6.1，无需 NuGet 包。它模拟 TCCU 及原样转发的 DINT、PI 事件，用于与 TrainVoiceAgent 进行 UDP 协议联调；不实现 SIP 注册、通话或媒体传输。

## 编译和启动

在 VS2017 打开 `TrainVoiceSimulator.sln`，选择 Debug 或 Release，生成后运行 `bin/Debug/TrainVoiceSimulator.exe`（Release 对应 `bin/Release`）。也可在开发人员命令提示符中执行：

```powershell
msbuild TrainVoiceSimulator.sln /t:Build /p:Configuration=Debug /p:Platform="Any CPU"
```

## 配置和操作

1. 配置模拟器本机绑定 IPv4 和接收端口，默认 `127.0.0.1:61001`；配置 CCW 的 IPv4 和接收端口，默认 `127.0.0.1:61002`，点击“开始监听”。跨机器时填写可互相访问的实际 IPv4，并放通相应 UDP 端口。
2. TrainVoiceAgent 的 Control 实例使用 `--train-bind-address` 配置绑定地址，UDP 接收端口当前固定为 61002。数据库的列车及 TCCU 信息要与模拟器一致：列车 ID、TCCU 协议设备 ID（类型 0x02 与界面中的设备序号组合）、TCCU IP 和 `control_port` 指向模拟器的绑定地址及端口。Agent 会校验来源地址及设备信息。
3. 勾选“自动回复 0x01”，可选择允许、拒绝或不回复；收到符合目标的音频请求后发送 0x02，保持请求的列车 ID 和序号。停止请求按照协议始终回复允许。回复的 6 字节 ASCII Callee Info 可在界面设置。
4. 按钮可手动发送司机请求/取消 `0x06`、PI 状态 `0x03`、音频中断 `0x02 Reset`、TCCU 心跳 `0x08`、MD DI `0x09`、MD RS422 `0x0D` 和行李检测/清除 `0x0C`。这些事件使用界面所选的列车及设备 ID。也可以输入任意完整十六进制 UDP 数据报并发送，用于异常报文测试；此功能不会自动修正校验码。
5. 日志显示时间、方向、对端、解析信息和完整 HEX 报文；错误帧也保留原始数据。最多保留最近 3000 条记录。

勾选“应答所有列车 ID”时，一个实例可以响应多个列车 ID，但它们共享该实例的绑定 IP、端口和 TCCU 设备序号；Agent 的数据库配置必须与此对应。如需模拟不同源 IP，可在具有相应本机地址的环境下启动多个实例，并分别配置绑定地址、端口和数据库记录。手动发送事件始终使用界面中当前选择的列车 ID。

模拟器能显示并解析 0x01、0x02、0x03、0x04、0x06、0x0A、0x0C 和 0x25 等报文；可选自动回复 0x01 以及对 0x25 自动发送 0x26，其他命令只记录，不自动模拟设备状态变化。0x25 文本按 UTF-8 显示。

若默认端口无法绑定，请检查端口占用、Windows 端口保留及防火墙策略。模拟器端口可以修改；Agent 的 61002 当前不是运行参数，改变模拟器的 CCW 目标端口不能改变 Agent 的监听端口。

## 协议检查

在项目目录运行以下命令可执行独立的编解码测试，测试程序生成到临时目录：

```powershell
$csc = "$env:WINDIR\Microsoft.NET\Framework\v4.0.30319\csc.exe"
& $csc /nologo /out:"$env:TEMP\TrainVoiceProtocolTests.exe" TrainProtocol.cs tests\ProtocolTests.cs
& "$env:TEMP\TrainVoiceProtocolTests.exe"
```
