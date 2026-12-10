---
only: [tc002]
---

# TC002 Home Assistant Voice

Home Assistant Voice lets a TC002 act as a microphone and speaker for Home Assistant's Assist,
started with a long press of the knob or the [wake word](wake-word.md). It runs in the Linux runtime and uses the continuous microphone stream
([Audio gate](audio-gate.md)). The transport is Home Assistant's authenticated Assist pipeline
WebSocket API; the clock does not register a satellite entity, and it detects the wake word itself.
The code lives in
[`src/platform/tc002/voice/`](https://github.com/Blueforcer/awtrix-ng/tree/main/src/platform/tc002/voice),
with the stream in `daemon/McuStream` and `contract/MicrophoneStream`. The ESP32 firmware has no
voice code; its web UI image leaves the voice section out. Setup for end users is in the
[voice guide](../../guides/voice.md). A script app can answer the same triggers instead of Home
Assistant ([Voice module](voice-module.md)).

## Setup

The web UI shows **System → Voice assistant** only where `/api/v1/capabilities` reports
`"voice": true`, that is on a supervised TC002 with a speaker. Its first row, **Assistant**, picks
Off, Home Assistant or one of the apps in `assistantApps` and saves at once. Off closes the Home
Assistant connection and keeps its data, and no trigger then starts anything. Below it, for any choice
but Off, **Status** shows `error`, or `state` with `lastError` as a note. **Wake word** and
**Sensitivity** save at once and show once the assistant is set up; a note replaces the help while
`wakeWord` is on, no request runs and `wakeListening` is false. An app also gets a link to the Apps tab.

**Home Assistant settings** shows only for Home Assistant, open while the address or token is missing
or the connection fails and closed once it is connected, unless the user opened it. Address (for
example `http://homeassistant.local:8123`) and long-lived access token go together with **Connect**,
which stores both and reconnects; the page reduces the address to its origin first. Once a connection
listed them, **HA assistant** picks an Assist pipeline with both STT (speech-to-text) and TTS
(text-to-speech), and **Room device** takes the device. Both save at once. An empty pipeline follows
Home Assistant's preferred pipeline. No field changes the target, and neither does **Remove** next to
the token. Voice connects while the target is `ha` and both an address and a token are set. HTTPS verifies the certificate chain and host name against the
runtime's CA store; there is no insecure TLS option. After a failure the runtime reconnects at most
every 10 s.

## Operation

This section describes Home Assistant as the assistant. With an app, the knob's hold, the wake word,
MQTT and the API open the app instead ([A trigger](voice-module.md#a-trigger)).

- Turning the knob opens the brightness and volume panel; the first detent opens it, later detents
  change the selected value. A short click switches rows only while that panel is open and cannot
  open it.
- Holding the knob for 500 ms (`KnobGesture::kHoldMs`) starts a request. Voice closes the
  settings panel, stops competing playback and waits for the speaker's stop acknowledgement.
  Letting go afterwards ends nothing. A detected wake word starts a request the same way
  ([Wake word](wake-word.md)).
- The overlay shows that the clock listens, in the look the `look` setting chooses (see
  `VoiceOverlay` below): the Home Assistant house wakes up into a face and opens its mouth as level
  bars appear, or two eyes open and arcs that move towards them show what the microphone hears. With
  the wake word the question may follow at once (see [Wake word](wake-word.md)); after a hold the
  user speaks once the house opens its mouth or the eyes stand open. While the house smiles next to a
  row of dim dots, Home Assistant is preparing recognition and no microphone audio is captured yet.
- The run request asks Home Assistant to clean the recording before speech detection and
  transcription: `noise_suppression_level` 2 of 4 and `auto_gain_dbfs` 31 (`kNoiseSuppressionLevel`,
  `kAutoGainDbfs`). The clock sends its microphone unprocessed. Home Assistant runs speex on it, and
  the default `audio_processing` of a speech-to-text provider prefers both.
- Home Assistant's voice activity detection ends the input: the run request sends no `no_vad`, and
  every stock speech-to-text provider sets `requires_external_vad`, so the pipeline's
  `VoiceCommandSegmenter` stops after 0.7 s of silence following speech, and after 15 s in any
  case. The microphone then stops and the request completes. A short press while Voice is busy
  (`VoiceRuntime::press`) ends the input at once while the clock listens (`endInput`), or cancels a
  request whose `stt-start` has not arrived. While Home Assistant thinks or speaks, it stops the
  answer (`AssistSession::stop`): the session sends `unsubscribe_events` for the run's subscription,
  and Home Assistant cancels the run. The session stops the microphone and the speaker and is `Ready`
  again, without an error and without a follow-up. What the cancelled run still sends carries the old
  id and is ignored. MQTT goes to `idle`, and the overlay ends as after any answer.
- After the answer the clock records again in the same conversation (`conversation_id`), without the
  wake word, when `intent-end` reports `continue_conversation`, or when the spoken answer has a
  question mark anywhere. Home Assistant sets `continue_conversation` only for an answer that ends
  with a question mark, and an agent often asks in the middle. `processed_locally` does not count for
  that: a sentence trigger that Home Assistant handles itself may ask back, or pass on what the agent
  asks. With `listenAfterAgent` on (off by default), every answer of the conversation agent is followed
  by a recording as well, also one that asks nothing: `processed_locally` is present and `false`, and
  the plain speech is not empty. It is for someone who asks the agent one thing after another, where
  Home Assistant pauses the room's media while the clock listens (the `state/voice` automation in the
  [guide](../../guides/voice.md#quiet-the-room-while-the-clock-listens)).
  Any other answer ends the conversation, so a television in the room does not reach the agent, and so
  does a command Home Assistant handled itself ("light off"), an answer without words and one without
  `processed_locally`.
  The new recording stops after 5 s if nobody speaks (`kFollowUpQuietMs`); after 10 replies in a row
  (`kMaxFollowUps`) the clock waits for the knob or the wake word again. A press ends it like any
  recording, and an answer the knob stopped is followed by none.
- With `wakeWord` and `wakeInterrupts` on, the wake word heard while Home Assistant thinks or speaks
  stops the answer as the knob does (`VoiceRuntime::interrupt`) and starts a new request from the
  word's mark, as any wake word start, once the speaker is quiet. The voice channel stays claimed
  between the two, and MQTT goes from `processing` or `responding` straight to `listening`. The new
  request resumes the conversation: the session keeps the `conversation_id` of `run-start`, so an
  answer stopped before `intent-end` still names it, and like a follow-up it ends quietly after
  `kFollowUpQuietMs` when nobody speaks.
- Turning the knob during an interaction changes neither brightness nor volume. Turning a pressed
  knob before activation cancels the pending hold.
- A long press is consumed: its release never becomes a click. Another request needs a fresh press.
- With another target than `ha`, the microphone is never captured for Voice. The local audio visualisation is a
  separate feature and cannot switch Voice on.

The answer is an alert and plays at the alert volume, as MP3 (MPEG-1, 2 or 2.5 Layer III, 8 to
48 kHz; Home Assistant Cloud sends 24 kHz mono) or PCM16 WAV (mono or stereo, 16, 22.05, 24, 32,
44.1 or 48 kHz). A station that was playing comes back afterwards, and so does app music, from its
start; `Tc002AudioSink` holds both back while Voice owns the speaker. Effects that Voice interrupted
do not come back. The panel returns to the app when the speaker has actually finished, not at Home
Assistant's `run-end`. After an interaction that ended well, the house leaves the panel to the app at
once, and the eyes close while the app fades back in (`VoiceOverlay::kClosingMs`, 800 ms); the knob
and the wake word work meanwhile. A failed interaction briefly shows the house with crossed eyes and
an orange exclamation mark, or crossed eyes that shake and fade back to the app, and is never
replayed.

`VoiceOverlay` draws the native 52 x 16 panel without I/O or allocations, in one of two looks. The
`look` setting chooses it; `VoiceRuntime` hands it to the overlay when it loads the settings and
whenever they change (`VoiceOverlay::setLook`), and it counts from the next frame.

- `house` (the default): the house from the Home Assistant logo in columns 0 to 14, the phase in
  columns 17 to 51. The listening bars follow the DC-rejected RMS envelope of validated microphone
  blocks, with fast attack, gentle decay and slow motion during silence; loud input lifts the house
  by one pixel. Processing shows a thought cloud with bouncing dots; during the spoken answer the
  mouth moves and arcs travel from blue to grey, both on a fixed rhythm rather than the answer's
  level. The house has no closing: it leaves the frame as the app drew it.
- `eyes`: two rounded eyes at columns 17 and 35 in warm colours of their own (light `#ffe3b8` over
  `#ff7a3d`, cheeks and errors `#ff2f6d`), anti-aliased in a float frame. Listening eyes grow with the
  same envelope, and arcs come in from both sides. Processing turns the eyes into dim rings with a
  light running round each. During the spoken answer the eyes smile, bob and send arcs out with the
  loudness of the answer as it is heard (`VoiceSpeaker::level`, the speaker's analysis of what it
  plays); a speaker that cannot tell gets a fixed rhythm. When the clock listens again after an
  answer, the eyes open again for the next question.

The overlay keeps scalar levels, eleven of them for the house's bars, not PCM. Brightness follows the
normal panel setting.

## How it works

**Microphone path.** `McuStream` runs one stream transaction inside `McuService`, the only UART
owner. It validates epoch, DMA part order, alternating halves, sample counts and MCU timing, and
sends control only inside matching receive windows. The MCU lease, the consumer lease and the stop
deadline are independent safeguards. `MicrophoneStream` carries owned PCM16 blocks (16 kHz, mono)
with epoch, sample position and the host's monotonic timestamp; a block holds at most 480 samples
(30 ms). The daemon queues eight events plus one reserved slot for the terminal event. A runtime
exit or restart revokes its capture, and callbacks never cross runtime generations. In the runtime,
Voice reaches the stream through the [microphone hub](microphone.md#microphone-hub), which shares
it with the wake word and the voice module. While Voice starts, the runtime holds the hub, so Voice's capture joins the
wake word's stream instead of waiting for a new one.

**Runtime.** `KnobGesture` arbitrates the knob before the settings panel or Voice sees it.
`AssistSession` is a state machine on the render thread with injected transport, capture and
playback ports. Its capture goes through `MicrophoneClient`
([microphone hub](microphone.md#microphone-hub)): it only asks whether the stream exists while it
connects, starts without another probe at `stt-start`, and fails its pipeline on a gap or an end
nobody asked for. `WebSocket` (`WebSocket.cpp`) is a WebSocket client on plain sockets and OpenSSL,
with DNS, TCP, TLS and socket I/O on its own worker thread; TLS peers are checked against the
runtime's CA store (`--ca-file`, `tls/TlsTrust`), the store every HTTPS client uses.
`net::FileDownload` (`platform/linux/net`) fetches the answer on another worker, at most 2 MiB
within 15 s and without redirects; cancelling uses a duplicated socket descriptor and never waits
for an HTTP client lock. MP3s played from a URL use the same downloader.

**Answer while it loads.** With `earlyAnswer` on (the default), an MP3 answer plays while it loads.
`FileDownload::progress()` hands out the file and how much of it is written; `LoadingMp3Source` reads
it and plays as the sink's system one-shot. It starts once about 400 ms of audio is there, waits for
1 s more after it runs dry (the mixer plays silence meanwhile) and ends once the download is done and
every frame has played. A download that fails or stalls ends the sound as failed, and the session
reports `playbackFailed`. When Home Assistant streams its speech (`tts_output.stream_response` at
`run-start`, then `tts_start_streaming` in `intent-progress`), the session starts the answer from the
`run-start` URL while it is still `Processing`; a `tts-end` with the same URL does not start it again.
Home Assistant starts that speech once the agent has written more than 60 characters, or before a
tool call, and the speech goes quiet while the tool runs. So the download of such an answer may stay
quiet for 30 s, as long as the session waits for an answer, and take 60 s in all
(`VoiceRuntime::waitFor`); any other answer keeps 5 s and 15 s. The overlay shows the answer
only once it can be heard. While it plays, the API's `state` is `speaking` and MQTT says `responding`, also
before `tts-end` (`AssistSession::shownState`). Other formats and `earlyAnswer: false` load the whole
file first.

**Confirming with a tone.** `confirm` decides what confirms a command Home Assistant carried out
itself: `speech` (the default) plays its answer, `tone` plays a short tone instead, and `areas` plays
the tone only for commands in the chosen `confirmAreas`. At `intent-end`,
`AssistSession::confirmsOnly` reads `processed_locally` and `intent_output.response`: the tone is due
only when `processed_locally` is `true`, `response_type` is `action_done`, `data.failed` is an empty
array, `data.success` names at least one target of type `entity`, each with an ID, and the
conversation does not continue. `processed_locally` tells Home Assistant's own answer from the
conversation agent's: when the agent switches something with Home Assistant's intent tools, Home
Assistant passes the result of the agent's last action on in the agent's answer, `success` list
included. Without `processed_locally` the answer is spoken. A query answer, an error, an answer that
asks something back and every answer of the conversation agent are always spoken. With `areas`, every
`entity` in `success` must lie in the chosen areas. After
`auth/ok` the session sends `config/area_registry/list` and keeps the areas as `[{"id","name"}]` for
the status (`areas`, up to 100); a failure leaves `[]` and names Home Assistant's error code in
`areasError`. At each `begin` it sends `extract_from_target` with the chosen `area_id`s, before
`assist_pipeline/run`, and keeps the sorted `referenced_entities`, which include the entities of the
devices in those areas. Until one of those look-ups has answered on the connection, every answer is
spoken, and a failed look-up keeps what an earlier one found. At `tts-end` the session asks the
`chime` port first; `VoiceRuntime::chime` writes the tone once as `confirm-tone-1.wav` (two notes,
G5 and C6, 0.37 s, 22050 Hz mono) into the voice folder and plays it like an answer, so the request
ends the same way. If the tone cannot play, the answer does. An answer that already plays while it
loads is not replaced. Home Assistant has already written the answer and started its speech by then,
so the tone saves the time it takes to play, not that work.

**Reporting exchanges.** With `reportExchanges` on, each question and its answer go to
`<prefix>/state/voice/exchange` as `{"question","answer","conversation_id","local"}`, not retained
(`VoiceMqtt::exchangeJson`). The setting is off by default. The question reaches Home Assistant
either way, but every client of the broker could read the report. `AssistSession` keeps
`stt_output.text` from `stt-end` and clears it when a run starts. At `intent-end` it records an
`AssistSession::Exchange`: that text, the plain speech, the conversation ID and `processed_locally`,
with a count that goes up by one. A stopped run records nothing, because its late events are ignored.
`LinuxRuntime::tickNetwork` publishes next to `state/voice` when `ExchangeReport::due` says so: once
per new count while the setting is on and the broker is connected. While the setting is off, every
count is marked as seen, so switching it on sends nothing from before. While the broker is away,
only the latest exchange waits.

**Timing.** The microphone starts only after Home Assistant's `stt-start`, with a 5 s deadline for
Home Assistant and 1.5 s for the stream's start. A short press while Home Assistant is preparing
cancels at once; a late readiness cannot start a recording. The daemon's boot-relative
timestamp is converted into the runtime's clock by its transport age, and blocks older than 250 ms
are refused. Congestion, stale data or missing samples abort the pipeline rather than drop speech
and run a partial command. A clean microphone end is required before EOF is sent to Home Assistant.

| Limit | Value |
|---|---|
| capture length | 60 s |
| consumer keepalive / consumer lease | 150 ms / 2 s |
| stop deadline | 1.5 s |
| Home Assistant processing | 30 s |
| TTS answer | 2 MiB, same-origin `/api/tts_proxy/` URLs only, no redirects |

Network reconnects never replay audio.

## Credentials and configuration API

The configuration and token are stored in `voice-private/voice.json` beside the application data
directory (`/data/awtrix-ng/voice-private/`), a private 0700 directory with a 0600 file. The token
is left out of normal settings, backups, status and logs. Changing the Home Assistant address
requires entering the token again, so a kept token never moves to another server. A full factory
reset erases the private configuration. TTS temporary files live in a private directory under
`/tmp`, away from flash and the release, and are removed after completion or cancellation.
Voice never writes microphone audio to a file. The recordings of the
[voice module](voice-module.md) are clips in RAM.

`GET /api/v1/voice` returns the redacted configuration (`config`), `state`, the codes `error` and
`lastError`, `wakeWordAvailable` (the runtime loaded a wake word; the web UI shows the Wake word rows
only then), `wakeListening` (`AssistantRouter::listening`, the condition that subscribes the listener,
while `AssistantRouter::wakeProblem` names nothing), `assistantApps` and the bounded list of Home
Assistant `pipelines`. `assistantApps`
names the installed scripts whose `@needs` names `voice`, whose source holds `on_assistant` and that
are neither modules nor headless, switched on or off; the web UI offers them under **Assistant**. With
an app as the target, `state` is
`ready` or `error`, and `error` comes from `AssistantRouter::appProblem`: `appMissing`, `appOff` or
`appBroken`. Otherwise `state` is the session's. `AssistSession` keeps two reasons apart, by whether
the session was busy when it failed. `error` is what blocks the assistant: `connectionLost` (also no
answer while connecting), `tokenRejected`, `haError`, `pipelineIncomplete`, `microphoneUpdate` (the MCU
does not offer the stream yet) or `configUnavailable`. It survives `connecting`, so a retry does not
hide it, and goes with `Ready`. When none of these applies, `error` is `AssistantRouter::wakeProblem`:
the wake word is wanted but has no stream ([Wake word](wake-word.md#how-it-listens)). `lastError` is
why the last request failed, one of the session's codes including `nothingUnderstood`,
`audioTooSlow`, `timeout`, `microphoneFailed` and `playbackFailed`. The reconnect after a failed
request keeps it. It goes with the next `begin`, after
`AssistSession::kLastErrorMs` (five minutes) or with `cancel`. The web UI has a label and a fix for
every code. `POST /api/v1/voice` saves the supplied
fields (`assistant`, `url`, `token`, `pipeline`, `device`, `enabled`, `wakeWord`, `wakeSensitivity`,
`wakeCutoff`, `wakeInterrupts`, `earlyAnswer`, `reportExchanges`, `listenAfterAgent`, `look`,
`confirm`, `confirmAreas`) and reconnects, unless only `wakeWord`, `wakeSensitivity`, `wakeCutoff`,
`wakeInterrupts`, `earlyAnswer`, `reportExchanges`, `listenAfterAgent` or `look` changed: that leaves
the connection and a running request alone. The session keeps the settings it connected with, so
`VoiceRuntime::updateConfig` hands `listenAfterAgent` to it (`AssistSession::setListenAfterAgent`).
It counts from the next answer. The look goes to the overlay the same way and counts at once.

`assistant` names who answers the knob, the wake word, MQTT and the API: `off` (the default), `ha` or
`app:<name>`. It is the only stored state. `enabled` is not written to the file. Reading, it is true for
`ha`. Writing `false` sets `off` and `true` sets `ha`, whatever the target was; `assistant` wins when a
request has both. `ConfigStore::load` reads files of older versions: `enabled: false` with `ha` or
without `assistant` is `off`, `enabled: true` without `assistant` is `ha`, and an app target stays. The name must be a valid app name: 1 to 32 of `A-Z`,
`a-z`, `0-9`, `_` and `-`, and not `active`, `next`, `previous` or `order`. Anything else answers
`422` with the field `assistant`. With an app, Voice keeps no connection to Home Assistant, and every
trigger opens the app. A change of `assistant` drops a running connection like any other change.

A non-empty `device` is sent as `device_id` with every `assist_pipeline/run`; Home Assistant takes
the area of that device as the room for area-aware sentences and ignores an unknown ID. An omitted
token is kept; `clearToken: true` removes it. The body is limited to 8192 bytes and needs a
matching `Origin`/`Host` pair and `X-Awtrix-Voice: 1`, in addition to the usual administration
guards (`403 forbiddenOrigin` otherwise). A rejected field answers `422 validationFailed` with the
`field` named. A successful save confirms that the settings were stored, not that Home Assistant
accepted the token; the next GET reports that. The user reference is
[`/api/v1/voice`](../../reference/http.md#apiv1voice).

### Start from the API

`POST /api/v1/voice/start` is the API trigger: it starts the assistant the settings name, as the
knob's hold does, and an app gets `on_assistant('api')`. It takes no body and follows the header
rule of `POST /api/v1/voice`: `X-Awtrix-Voice: 1` and a matching `Origin`/`Host` pair. It answers with
`Cache-Control: no-store`:

| Status | Answer |
|---|---|
| 200 | `{"ok":true}`: Voice started a request, or the app opened |
| 403 | `forbiddenOrigin`: the header or the origin does not match |
| 405 | `methodNotAllowed`, `allowed: POST`: another method |
| 409 | `voiceUnavailable`, `assistant not ready`: nothing started. The assistant is off, Voice is not connected or busy, a script records or plays, the app cannot start ([A trigger](voice-module.md#a-trigger), step 1), or the boot intro, an update or setup mode runs |

The user reference is
[`POST /api/v1/voice/start`](../../reference/http.md#post-apiv1voicestart).

## Tests

Regression suites cover MCU framing and failure deadlines, supervisor serialisation, the exact
knob hold threshold, overlay activation, Assist ordering, EOF, voice activity detection and
cancellation, delayed STT start, cross-process clock conversion, credential origin binding and
reset, real WebSocket binary transport and TLS rejection, WAV decoding and exclusive speaker
ownership (`tests/tc002/runtime/test_assist_session.cpp` and neighbours,
`tests/tc002/daemon/test_mcustream.cpp`). Runtime integration tests also cover an exhausted
eight-block queue with its reserved terminal slot, and callbacks from an exited runtime whose epoch
is reused by its replacement. `test_voice_on_hub.cpp` runs a session on the microphone hub against a
fake daemon: joining a stream that a second consumer keeps, the end of a capture, cancelling,
starting while the hub stops its stream, and an upstream failure that ends both consumers.
`test_assist_session.cpp` also covers the `assistant` setting, `enabled` in both directions, every
older file shape and which reason a failure leaves, for how long, and an answer stopped by the knob or
the wake word: the `unsubscribe_events`, the ignored rest of the run and the resumed conversation.
It also checks the exchange each answer records and the `reportExchanges` setting, and the
`listenAfterAgent` setting: which answers start a recording with it, the quiet end, the limit, the
knob, and that the session follows a change without connecting again, and the `look` setting.
`test_voice_runtime.cpp` checks that `POST /api/v1/voice` keeps the connection for both and hands them
to the session and the overlay. `test_voice_overlay.cpp` draws both looks: every frame of a few
conversations hashes as before the choice existed, the house as before there were eyes and the eyes as
before the choice, and the house leaves the frame alone while the conversation closes.
`test_voice_mqtt.cpp` checks the exchange's JSON and when `ExchangeReport` sends it.
`test_assistant_router.cpp` checks when the wake word stays through a request and stops the answer. `webui/test/voice-card.test.js` checks the setup from scratch, every state, the assistant choice and that every error code the firmware reports has a label and a fix in the
web UI.

Changes to the stream require [hardware qualification](audio-gate.md#qualification-before-changing-the-stream-path). An end-to-end check
needs a clock with the MCU extension and a Home Assistant instance with a working Assist pipeline.

## Related

- [TC002 developer guide](index.md)
- [Voice module](voice-module.md), [Wake word](wake-word.md)
- [Microphone](microphone.md), [Audio gate](audio-gate.md), [MCU updates](mcu-update.md)
- User docs: [Home Assistant Voice](../../guides/voice.md)
- Protocol references: [Assist pipelines](https://developers.home-assistant.io/docs/voice/pipelines/)
  and [WebSocket API](https://developers.home-assistant.io/docs/api/websocket/)
