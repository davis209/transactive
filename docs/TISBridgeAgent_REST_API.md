# TISBridgeAgent REST API 对接说明

> J155 适配进行中：STIS 请求直接调用新版 ISTISManagerCorbaDef，需要目标 TISAgent 实现对应方法。Bridge 不提供 ITTISManagerCorbaDef 的 REST 接口。

本文档供 Web 版 STIS Manager 及第三方后端对接使用。`TISBridgeAgent` 将 JSON REST 请求转换为现有 TISAgent CORBA 调用。异步结果由 Kafka 接口提供。

## 1. 基本约定

- 默认端口：`8089`，可通过 `--rest-port` 修改。
- Content-Type：`application/json`。
- 客户端通过独立认证流程获取 AuthenticationAgent 签发的有效 TransActive Session ID。除 `GET /health` 外，每个 GET 和 POST 请求都必须在 HTTP Header 中提供 `X-Transactive-Session-Id: <session-id>`；不要放入请求体或 URL。
- 缺少 Header 时业务接口返回 HTTP `401`。Bridge 将 Session 传给需要它的 TISAgent CORBA 方法，但不创建、注销或主动验证客户端 Session；没有 Session 参数的查询接口也只检查 Header 是否存在。TISAgent CORBA 异常目前返回 `502`，不能据此区分无效 Session 与权限不足。
- `GET /health` 不要求 Session，其结果只表示 REST 服务正在响应，不验证 Session 或下游服务。应通过可信 TLS 反向代理使用 HTTPS，并避免记录 Session ID。
- STIS 控制请求成功返回 HTTP 200 和 `{"accepted":true}`，表示 CORBA 调用正常返回；具体操作结果以目标 TISAgent 和下游设备为准。

通用错误：

```json
{"error":"TISAgent CORBA call failed","status":502}
```

| HTTP 状态 | 含义 |
|---|---|
| 200 | 调用成功或已接受 |
| 400 | 参数检查失败，如 `fontType` 或 `rowPosition` 超出范围 |
| 401 | 缺少 Session Header |
| 404 | 接口不存在 |
| 500 | JSON、参数转换或 Bridge 内部错误 |
| 502 | TISAgent CORBA 调用失败 |

## 2. 公共接口

### `GET /health`

```json
{"status":"ok"}
```

## 3. STIS 查询接口

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/tis/stis/library-versions` | 获取 STIS/TTIS 库版本、同步状态及当前时刻表版本 |
| GET | `/api/tis/stis/ratis` | 获取全部待处理 RATIS 消息 |
| GET | `/api/tis/stis/ratis/{messageId}` | 获取指定 RATIS 消息详情 |
| GET | `/api/tis/stis/ratis-vetting` | 查询是否启用 RATIS 人工审批 |
| POST | `/api/tis/stis/current-display/query` | 查询一个 PID 当前显示内容 |

当前显示查询请求：

```json
{
  "destination": {
    "station": "DBG",
    "levels": ["Platform"],
    "pids": ["PDP01"]
  }
}
```

返回：

```json
{
  "messageContent": "Train service is delayed",
  "startTime": "20261001100000",
  "endTime": "20261001103000",
  "priority": 3
}
```

## 4. STIS 控制接口

| 方法 | 路径 | 说明 |
|---|---|---|
| POST | `/api/tis/stis/display/predefined` | 发送预定义车站显示消息 |
| POST | `/api/tis/stis/display/free-text` | 发送自由文本车站显示消息 |
| POST | `/api/tis/stis/display/clear` | 清除 PID 消息 |
| POST | `/api/tis/stis/pid/control` | 打开或关闭 PID |
| POST | `/api/tis/stis/pid/lock` | 锁定或解锁 PID |
| POST | `/api/tis/stis/library/station/upgrade` | 升级车站消息库 |
| POST | `/api/tis/stis/library/train/upgrade` | 升级列车消息库 |

目的地数组统一格式：

```json
"destinations": [
  {"station":"DBG","levels":["Platform"],"pids":["PDP01","PDP02"]}
]
```

预定义消息请求：

```json
{
  "destinations": [{"station":"DBG","levels":["Platform"],"pids":["PDP01"]}],
  "librarySection": "NORMAL_SECTION",
  "libraryVersion": 12,
  "messageTag": 101,
  "startTime": "20261001100000",
  "endTime": "20261001103000",
  "priority": 3
}
```

自由文本请求除公共字段外支持：`messageContent`、`fontType`、`rowPosition`、`displayMode`、`scrollSpeed`、`repeatInterval`、`displayTime`、`justification`、`plasmaFontType`、`plasmaFontSize`、`plasmaFontColour`、`plasmaBackgroundColour`、`ledFontSize`、`ledIntensity`、`ledFontColour`、`ledBackgroundColour`。

`fontType` 为 0（normal）或 1（bold），`rowPosition` 当前为 0（centre）；省略时默认 0。`displayMode` 可使用 `SCROLL_LEFT`、`SCROLL_RIGHT`、`SCROLL_CENTER`、`ROLL_UP`、`ROLL_DOWN`、`ROLL_CENTER`、`BLINKING` 或枚举数值，默认为 `SCROLL_LEFT`。

清除请求：

```json
{
  "destinations": [{"station":"DBG","levels":["Platform"],"pids":["PDP01"]}],
  "upperPriority": 8,
  "lowerPriority": 1
}
```

PID 控制与锁定：

```json
{"destination":"DBG.TIS.Platform.PDP01","command":"TURN_ON"}
```

```json
{"destination":"DBG.TIS.Platform.PDP01","locked":true}
```

库升级请求为 `{"version":13}`。

## 5. RATIS 接口

| 方法 | 路径 | 说明 |
|---|---|---|
| POST | `/api/tis/stis/ratis` | 提交 RATIS 消息 |
| POST | `/api/tis/stis/ratis/{messageId}/vetting-response` | 审批或拒绝 RATIS 消息 |
| POST | `/api/tis/stis/ratis-vetting` | 开启或关闭 RATIS 人工审批 |

提交 RATIS：

```json
{
  "messageContent": "Service delay at DBG",
  "priority": 3,
  "tag": "OPS-001",
  "destination": "DBG",
  "startTime": "20261001100000",
  "endTime": "20261001103000",
  "type": "RATIS_OUT_NEW",
  "overridable": false,
  "vetting": true
}
```

审批请求：

```json
{"approved":true,"priority":3,"content":"Approved message text"}
```

审批模式：`{"enabled":true}`。
