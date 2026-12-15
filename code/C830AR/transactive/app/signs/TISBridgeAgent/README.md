# TISBridgeAgent

TISBridgeAgent exposes STIS CORBA services to Web clients.
It follows the PABridgeAgent design: commands and snapshots use JSON REST APIs,
while existing `TISComms` notifications are converted to JSON and published to
Kafka. TISAgent does not require any modification.

## J155 CORBA interfaces

Use the J155 TIS manager and data definition headers and their corresponding
prebuilt libraries from the project's standard SDK paths. The agent does not
compile generated CORBA stubs itself.

The STIS REST endpoints call the J155 ISTISManagerCorbaDef directly. The target
TISAgent must implement and expose the requested methods using the same IDL.

Clients obtain a TransActive Authentication session separately and send it in the
`X-Transactive-Session-Id` header on every TIS REST request. `/health` does not
require a session. A missing header returns HTTP 401. The bridge forwards the
request session to TISAgent operations that require it; it does not log in,
validate, or terminate client sessions. Use HTTPS through a trusted TLS reverse
proxy and protect session IDs.

## Run parameters

- `--rest-port=<port>`: REST port, default `8089`.
- `--kafka-topic-prefix=<prefix>`: Kafka topic prefix, default `tis`; events use `<prefix>.events`, an empty key, and a JSON value with `eventType` and `payload`.
- `--kafka-servers=<host:port,...>`: Kafka bootstrap servers.
- `--kafka-spool-file=<path>`: optional file fallback for Kafka-style records.

The STIS servant is resolved from the database for the bridge location
using TISAgentAccessFactory.

The location is read from the TISBridgeAgent entity.

## Documents

- `docs/TISBridgeAgent_REST_API.md`
- `docs/TISBridgeAgent_REST_API_EN.md`
- `docs/TISBridgeAgent_Kafka_Integration.md`
- `docs/TISBridgeAgent_Kafka_Integration_EN.md`
