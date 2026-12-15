# TISBridgeAgent REST API Integration Guide

> J155 migration is in progress: STIS routes call the J155 ISTISManagerCorbaDef directly and require a target TISAgent implementing those operations. The bridge does not expose ITTISManagerCorbaDef as REST endpoints.

This API is intended for Web STIS Manager and third-party backend integration. `TISBridgeAgent` converts JSON REST calls to the existing TISAgent CORBA interfaces. Asynchronous results are delivered through Kafka.

## 1. Conventions

- Default port: `8089`, configurable with `--rest-port`.
- Content-Type: `application/json`.
- Clients obtain a valid TransActive session from AuthenticationAgent through a separate login flow. Every GET and POST request except `GET /health` must include `X-Transactive-Session-Id: <session-id>` in the HTTP header, not in the body or URL.
- Business requests with a missing header return HTTP `401`. The bridge forwards the session to TISAgent CORBA methods that require it, but does not create, end, or independently validate client sessions. Query methods without a session parameter only check that the header is present. TISAgent CORBA exceptions currently return `502` and do not distinguish invalid sessions from denied permissions.
- `GET /health` does not require a session and only indicates that the REST service is responding; it does not validate sessions or check downstream services. Use HTTPS through a trusted TLS reverse proxy and avoid logging session IDs.
- A successful STIS command returns HTTP 200 and `{"accepted":true}` when the CORBA call returns normally. The actual operation outcome depends on the target TISAgent and downstream equipment.

Common error:

```json
{"error":"TISAgent CORBA call failed","status":502}
```

| HTTP status | Meaning |
|---|---|
| 200 | Successful or accepted |
| 400 | Parameter validation failed, such as an out-of-range `fontType` or `rowPosition` |
| 401 | Session header is missing |
| 404 | Unknown endpoint |
| 500 | JSON, conversion, or internal bridge error |
| 502 | TISAgent CORBA call failed |

## 2. Health

`GET /health`

```json
{"status":"ok"}
```

## 3. STIS Queries

| Method | Path | Description |
|---|---|---|
| GET | `/api/tis/stis/library-versions` | STIS/TTIS library versions, synchronisation state, and schedule version |
| GET | `/api/tis/stis/ratis` | All pending RATIS messages |
| GET | `/api/tis/stis/ratis/{messageId}` | One RATIS message |
| GET | `/api/tis/stis/ratis-vetting` | Current RATIS vetting mode |
| POST | `/api/tis/stis/current-display/query` | Current message on one PID |

Current-display request:

```json
{
  "destination": {
    "station": "DBG",
    "levels": ["Platform"],
    "pids": ["PDP01"]
  }
}
```

## 4. STIS Commands

| Method | Path | Description |
|---|---|---|
| POST | `/api/tis/stis/display/predefined` | Submit a predefined station message |
| POST | `/api/tis/stis/display/free-text` | Submit a free-text station message |
| POST | `/api/tis/stis/display/clear` | Clear PID messages |
| POST | `/api/tis/stis/pid/control` | Turn a PID on or off |
| POST | `/api/tis/stis/pid/lock` | Lock or unlock a PID |
| POST | `/api/tis/stis/library/station/upgrade` | Upgrade the station library |
| POST | `/api/tis/stis/library/train/upgrade` | Upgrade the train library |

Destination arrays use this form:

```json
"destinations": [
  {"station":"DBG","levels":["Platform"],"pids":["PDP01","PDP02"]}
]
```

Predefined request:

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

A free-text request supports `messageContent`, `fontType`, `rowPosition`, `displayMode`, `scrollSpeed`, `repeatInterval`, `displayTime`, `justification`, `plasmaFontType`, `plasmaFontSize`, `plasmaFontColour`, `plasmaBackgroundColour`, `ledFontSize`, `ledIntensity`, `ledFontColour`, and `ledBackgroundColour`, in addition to the common destination and time fields.

`fontType` is 0 (normal) or 1 (bold), and `rowPosition` is currently 0 (centre); both default to 0. `displayMode` accepts `SCROLL_LEFT`, `SCROLL_RIGHT`, `SCROLL_CENTER`, `ROLL_UP`, `ROLL_DOWN`, `ROLL_CENTER`, `BLINKING`, or an enum number; its default is `SCROLL_LEFT`.

Clear request:

```json
{"destinations":[{"station":"DBG","levels":["Platform"],"pids":["PDP01"]}],"upperPriority":8,"lowerPriority":1}
```

PID control and locking:

```json
{"destination":"DBG.TIS.Platform.PDP01","command":"TURN_ON"}
```

```json
{"destination":"DBG.TIS.Platform.PDP01","locked":true}
```

Library upgrade requests use `{"version":13}`.

## 5. RATIS

| Method | Path | Description |
|---|---|---|
| POST | `/api/tis/stis/ratis` | Submit a RATIS message |
| POST | `/api/tis/stis/ratis/{messageId}/vetting-response` | Approve or reject a RATIS message |
| POST | `/api/tis/stis/ratis-vetting` | Enable or disable manual vetting |

Submit RATIS:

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

Vetting response: `{"approved":true,"priority":3,"content":"Approved message text"}`.

Vetting mode: `{"enabled":true}`.
