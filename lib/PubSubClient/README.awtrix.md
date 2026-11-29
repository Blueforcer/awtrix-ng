# PubSubClient 2.8 — local security maintenance

Upstream: <https://github.com/knolleary/pubsubclient>

Base: release 2.8, commit `2d228f2f862a95846c65a8518c79f48dfc8f188c`.
The source/header and MIT license were copied from the existing PlatformIO 2.8
dependency. No TC002 port code is included. Original file SHA-256 values:

| File | SHA-256 |
| --- | --- |
| `src/PubSubClient.cpp` | `c5ab036263d514791b1955fe44aacca103b2eea4ca07cd539bff25dd88cc4ede` |
| `src/PubSubClient.h` | `376ddb9ecda5816dfeff344f8742253d487adc16272455ebe2dfa4c071cdd348` |
| `LICENSE.txt` | `b416abfc7294f9279480389e4825463ac71b2b064b892aa7d95abd5d4b6edc63` |

Local patch `awtrix.1` validates inbound lengths before copying or indexing topic
and QoS1 packet-ID bytes. Malformed, unsupported QoS2/reserved-QoS and truncated
packets disconnect without invoking the application callback.

Local patch `awtrix.2` reads a well-formed nonstreamed PUBLISH larger than the
buffer to its end and drops it instead of disconnecting: the application callback
is skipped, `setDroppedCallback` reports topic and packet size, and a QoS1 packet
is still acknowledged so the broker does not redeliver it. Its topic must still
fit the buffer. Only packets up to `setDrainLimit` bytes (default 64 KiB) are
skipped this way, which caps how much unwanted data is read before giving up; a
larger one closes the connection as before and is reported with a null topic.

Streamed payloads remain supported when their topic/header fit the existing
buffer. QoS0/QoS1 delivery and acknowledgement contracts remain unchanged.

This addresses an out-of-bounds topic copy in upstream 2.8: for example,
`30 02 FF FF` declares a 65535-byte topic inside a two-byte MQTT body. It previously
reached `memmove` without checking that the topic existed in the packet/buffer.

Local patch `awtrix.3` splits `connect()` into `beginConnect()`, which opens the
TCP connection and sends CONNECT, and `pollConnect(expired)`, which reads CONNACK
only once bytes have arrived and never waits for them. It returns 0 while nothing
has arrived, 1 when the broker accepted, and -1 on a refusal, a malformed answer
or, with `expired` set, a timeout (`MQTT_CONNECTION_TIMEOUT`). `connect()` is these
two calls around the old busy wait on `setSocketTimeout`, so the CONNECT bytes and
the CONNACK handling have one code path. `MqttLink` calls them across loop ticks
with its own deadline, so the loop keeps running while a slow broker checks a
password. `tests/host/test_mqtt_link.cpp` covers it.

Local patch `awtrix.4` makes inbound packets non-blocking. `loop()` and
`pollConnect()` read whatever bytes have arrived into the buffer and return; the
packet is parsed and dispatched once it is complete, possibly many calls later.
The type and first remaining-length byte are read together, the other length
bytes one at a time, the body in chunks of what `available()` reports, never past
the end of the packet. The rest of an oversized packet is read over the payload
already stored, keeping its header, topic and packet ID. An oversized packet
other than a PUBLISH is skipped and reading goes on with the next one. All
`awtrix.1` and `awtrix.2` checks still run, as soon as the bytes they need are in.
`setSocketTimeout` now limits how long a started packet may go without a new
byte, measured across calls; past it the packet is rejected with the new state
`MQTT_READ_TIMEOUT` (-5), so a stall can be told from a malformed packet (-1) and
a missed PINGRESP (-4). `setBufferSize()` while a packet is half read rejects it
(state -1): its bytes were checked against the old size and the stream cannot be
resynchronized. The receive state is cleared whenever the connection ends.

Outgoing packets are built in a separate transmit buffer, first allocated at 128
bytes and grown to the largest header and topic sent (and payload, for
`publish()`), so publishing or subscribing between two `loop()` calls cannot
overwrite half a received packet. PINGREQ, PINGRESP, PUBACK and DISCONNECT use no
buffer. CONNECT is still built in the receive buffer, which is safe because
`beginConnect()` clears the receive state first and nothing is read until
CONNACK. `beginPublish()` and `publish_P()` refuse a topic that does not fit the
buffer, like `publish()`, and `publish_P()` a payload whose remaining length
would need more than four bytes. `tests/mqtt_parser` feeds packets split at every
byte, stalled, batched and interleaved with sends, on a test clock.

Local patch `awtrix.5` lets one `loop()` call handle several packets that have
already arrived, until `MQTT_LOOP_MILLIS` (5 ms) has passed; it always handles at
least one. Upstream handled one per call, so traffic faster than the caller's
loop built a backlog, and the PINGRESP waiting behind it could miss the
keepalive. As upstream, the callback's topic and payload point into the receive
buffer, so a callback must not call `loop()`: the inner call would overwrite them,
and may now handle 5 ms of packets before returning.

All ESP32, Linux and cross-build targets use this same local source.
There is no additional receive buffer. `tests/mqtt_parser` exercises valid traffic
and malformed packets against it, with AddressSanitizer/UndefinedBehaviorSanitizer
when the build is configured with `AWTRIX_SANITIZE=ON` on supported host compilers.
