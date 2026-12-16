# TrainVoiceAgent

## CORS for direct browser access

CORS allows any browser origin by default. Set `--rest-cors-origins` to a comma-separated
list of exact browser origins, including scheme and non-default port, for example
`--rest-cors-origins=http://10.1.2.30:8080,https://web.example.com`.
Wildcards, `null`, paths, queries and trailing slashes are not accepted. Set
`--rest-bind-address` to an accessible local interface when clients run on a
different machine; by default it listens on 0.0.0.0. The server handles OPTIONS
preflights and adds CORS headers to actual GET, POST and DELETE responses for
listed origins, or any origin when the list is omitted. Cookies / credentialed CORS are not enabled. CORS does not
provide authentication or prevent non-browser calls; restrict network access and
provide appropriate authentication. The server has no built-in TLS.

This is an initial implementation, not an operational agent. It contains the
Generic Agent integration skeleton, REST listener, Kafka event publisher,
PAPIS frame encoding and decoding, UDP socket, request correlation, event
conversion and Radio_Cd-backed train/device and active-call database access.
REST listens on 0.0.0.0 by default; /health reports HTTP 503 while train
communication is not ready. This health check covers UDP readiness, not the
database or Kafka. The server has no caller authentication or TLS; deploy it
with appropriate network access control and authentication. Configure the bind address with --rest-bind-address
and the port with --rest-port (default 8094). The Kafka producer uses --kafka-servers
and --kafka-topic-prefix (default trainvoice); events use <prefix>.events and
an empty record key. Successful publication means queued locally, not delivered.

Train transport uses UDP unicast; both Monitor and Control instances bind port 61002, with
--train-bind-address (default 0.0.0.0). Set each TCCU's IP, port and 16-bit
protocol device ID in the database; for example 0x0201 denotes TCCU index 1.
For events and audio replies, the source IP must match a configured TCCU; the source train ID is not checked against that TCCU.
Both operation modes provide the same REST and UDP functionality. Mode changes
do not close the UDP socket or cancel outstanding train requests. If two
instances run on the same host, configure different local bind addresses (and
REST endpoints); the same UDP address and port cannot be shared. Both Control and Monitor publish Kafka events and process UDP and pending call
requests. When both instances receive the same event, duplicate Kafka messages
may be produced. Overlapping instances, retries and
failover can still result in duplicate or missed Kafka notifications.

DataPoints configured under the agent must be Boolean and use address
`carId.bitIndex`. Heartbeat data offsets 2, 4 and 5 map to indexes 0, 1–8 and
9–16 respectively; RS422 data bytes 0–16 map to indexes 17–152. Bits are
least-significant first. The source protocol device ID must uniquely match an
enabled device. Only the Control agent updates DataPoints and exposes the SCADA
DataPoint access and bulk polling interfaces. Monitor forwards its locally
received heartbeat/RS422 frames once to the other server's same REST port.
Peer discovery uses the two `Server` entities at the agent's location and their
addresses; both names must uniquely identify the two hosts. The peer name is
refreshed every 60 seconds. Set `--heartbeat-timeout-seconds` (default 15) and
`--rs422-timeout-seconds` (default 30) to positive values up to 86400. Unseen
or timed-out points are Bad; a valid message restores Good quality. Heartbeat
and RS422 expire independently per car. The forwarding queue is bounded and is
not a retry mechanism; errors, mode transitions and full queues can lose data.
The internal `/internal/train-voice/forward-frame` endpoint has no built-in
authentication or TLS: restrict its network access to trusted agent hosts.

GET /api/train-voice/dva-messages reads pa_train_dva_message using Pa_Cd Read;
messageId maps to function 4's additional byte. selectable means only 0–255,
and does not guarantee the train has the matching library version.
GET /api/train-voice/trains and GET /api/train-voice/active-calls read the
database. SIP clients create calls with POST /api/train-voice/active-calls and
delete them with DELETE /api/train-voice/active-calls/{callId}. The client supplies
a lowercase UUID callId. An identical create retry succeeds; different content
with the same ID returns 409. Delete is idempotent. Clients must serialize create
and delete for each call. POST /api/train-voice/trains/{trainId}/audio-requests accepts
{"carId":101,"function":2,"start":true,"additional":0}; supported
functions are 2, 4, 6, 10 and 11. It waits up to five seconds for 0x02; a
timeout means the outcome is unknown. Version 0x02 contains six ASCII callee
bytes, returned exactly as calleeInfo (including any padding); the old device
ID/type and automatic SIP lookup are not used. No retries are performed.
POST /api/train-voice/trains/{trainId}/live-text accepts {"carId":101,"text":"Hello"}.
The message uses UTF-8 byte length, destination device FF FF and the selected
TCCU UDP endpoint. Requests are serialized globally; after sending, any valid
0x26 received within five seconds is treated as an acknowledgement, without
matching train, sender, request or sequence. HTTP 200 means an acknowledgement
was observed, not that the text was displayed. Timeout returns HTTP 504 and
means outcome unknown. No retry is performed.
POST /api/train-voice/trains/{trainId}/md-commands accepts {"carId":101,"do0":0,"do1":0};
it sends once on REST request, with no periodic transmission.
POST /api/train-voice/trains/{trainId}/pi-commands accepts {"carId":101,"command":1}.
Commands are 0 reset, 1 answer, 2 start listening, 3 end listening and 10 self-test.
HTTP 202 means UDP was sent, not that TCCU or PI executed the command.
The old train-information REST endpoint and CCW-originated 0x0B are removed.
GET /api/train-voice/heartbeat, GET /api/train-voice/md-di and GET
/api/train-voice/md-rs422 return latest 0x08/0x09/0x0D raw data per train/source IP/source device. Each item includes
receivedAtUnixMs (UTC Unix milliseconds) and data (payload bytes). Empty list means no message received; state is memory-only and
lost on restart. Valid 0x08/0x09/0x0D frames are stored without IP/source verification.

0x03 PI state, 0x06 driver callback, 0x0C baggage detection and 0x02 reset are sent to Kafka. On reset,
the agent publishes the event and does not automatically delete active-call records.
The SIP client maintains records using the REST API. Kafka errors are
only logged and there is no durable outbox or retry. Do not deploy this code to
control trains until dependencies, failover and integration tests are complete.

0x06 driver request and 0x03 passenger activation are recorded in
train_voice_call_request, deduplicated by train, type and source device until
the record is deleted. GET /api/train-voice/call-requests lists pending
requests; DELETE /api/train-voice/call-requests/{requestId} removes one and
returns 204 even when absent. requestId is a decimal string in JSON to preserve
64-bit precision. Driver cancel and PI state changes do not delete records;
the SIP client owns deletion. A later retransmission after deletion can create a
new record. A database failure is logged and the Kafka event is still attempted;
neither database nor Kafka delivery has durable retry.

The MySQL schema is in database/train_voice_mysql.sql. The SQL registrations are
in database/sqlcode_train_voice.txt and must also be present in TA_BASE's
core/data_access_interface/src/sqlcode.txt; regenerate and rebuild TA_DAI using
the project SQL generator. Radio_Cd Read and Write must reference the database
containing those tables. Pa_Cd Read must reference the database containing
pa_train_dva_message. The schema is a proposal and has not been applied or
validated against the target database. startedAt uses the DB session timezone.
For installations with existing tables, the additional table is provided by
database/train_voice_call_request_mysql.sql; do not run both schema files on the
same database without adapting the deployment.
