---
only: [tc002]
---

# Voice assistant

This page lets you talk to the clock: hold the knob for a moment or say "Hey AWTRIX", then speak.
Home Assistant's Assist, or an app such as [Lumen Assistant](#lumen-assistant), understands the
request and answers through the clock's speaker.

## How it behaves

With Home Assistant as the assistant, the clock keeps a connection to it. Holding the knob starts a
request, and so does the wake word "Hey AWTRIX" once you switch it on: the clock records what you
say and sends it to your voice assistant in Home Assistant. Home Assistant
carries out the request and sends back a spoken answer, which the clock plays through its speaker.
The clock asks Home Assistant to filter noise out of the recording and to even out its volume, which
helps when you speak from across the room.
When the answer asks you something, the clock listens again without the wake word, so you can simply
reply. A question in the middle of the answer counts too, whether a conversation agent such as an AI
model in Home Assistant asks it or Home Assistant itself. Other answers end the conversation, so a
television in the room is not sent along. If you say nothing for five seconds, it stops. After ten
replies in a row, it waits for the knob or the wake word again. With
[Keep listening after AI answers](#keep-listening-after-ai-answers) on, the clock also listens after
every answer of an AI.
After a failure, the clock connects again by itself, at most every ten seconds. An app on the clock
can answer instead of Home Assistant.

## Choose the assistant

The assistant answers the knob, the wake word, the **Assist** button in Home Assistant, and the
start commands over [MQTT](../reference/mqtt.md#voicestart) and
[HTTP](../reference/http.md#post-apiv1voicestart). It is Home Assistant, or an installed app that can
listen and answer. A new clock starts with **Off**.

1. Open the web UI and go to **System → Voice assistant**.
2. Under **Assistant**, pick **Home Assistant** or one of your apps. The list shows the installed
   apps that can answer. The choice is saved at once.

**Status** below it shows at a glance whether the assistant is ready, and what to do if it is not.

With an app, holding the knob, saying "Hey AWTRIX" or pressing **Assist** opens that app on the
display, and the app answers. The clock then keeps no connection to Home Assistant, and the Home
Assistant settings are hidden. The wake word works for both. An app that is switched off on the **Apps** tab does not answer, and
**Status** says so.

If the display was off, it comes on for the app. It stays on while the app is open and while the
clock speaks, and goes off again after that. An app that stays in the rotation counts as open until
ten seconds after its last recording, playback or request. A radio station waits until then. While the
clock speaks, or while the app still records, plays, sends or fetches, a new start does nothing. A running
`http` request does not count.

To talk to an AI service, use [Lumen Assistant](#lumen-assistant). To write such an app yourself,
see [Voice in scripts](voice-scripts.md).

## What you need for Home Assistant

- Home Assistant reachable from the clock's network.
- A **voice assistant** in Home Assistant with speech-to-text and text-to-speech, for example Whisper
  and Piper, or Home Assistant Cloud. Set one up under **Settings → Voice assistants** in Home Assistant.
- A **long-lived access token**: in Home Assistant, open your user profile, go to **Security** and
  create one under *Long-lived access tokens*. Copy it right away. Home Assistant shows it only
  once.

## Set it up

1. Open the web UI and go to **System → Voice assistant**.
2. Under **Assistant**, pick **Home Assistant**. **Status** shows *Not set up*.
3. Enter the Home Assistant **Address**, for example `http://homeassistant.local:8123`.
4. Paste the access token into **Token**.
5. Press **Connect**.

**Status** shows *Connecting…*, then *Ready*, and the settings fold away under **Home Assistant
settings**. If it cannot connect, **Status** says why and the settings stay open. See
[When it does not work](#when-it-does-not-work).

The token is kept on the clock and never shown again. To keep it, leave the field empty. When you
change the address, the field asks for the token again. **Remove** next to the token deletes it and
closes the connection.

## Choose a voice assistant of Home Assistant

The clock uses Home Assistant's default voice assistant. To use another one:

1. Open **Home Assistant settings** while **Status** shows *Ready*.
2. Pick it under **HA assistant**. The list shows those with speech-to-text and text-to-speech. The
   choice is saved at once.

## Switch it off

Under **Assistant**, pick **Off**. It takes effect at once. The clock closes its connection to Home
Assistant and does not listen for the wake word. Holding the knob and pressing **Assist** do nothing.
Its settings stay saved, so picking **Home Assistant** again is enough.

## Talk to it

1. **Hold** the knob for half a second. The Home Assistant house appears on the display. You can let
   go now.
2. Speak once the house opens its mouth wide. The bars beside it move with your voice.
3. Stop talking. Home Assistant hears that you have finished and answers through the speaker.

While Home Assistant works on it, the house thinks in a cloud. While it answers, it talks, and arcs
leave its mouth. Afterwards the clock comes back.

**Look** under **System → Voice assistant** decides what the display shows meanwhile. It takes
effect at once:

- **Home Assistant house** (the default): the house of the Home Assistant logo wakes up into a face,
  as described above.
- **Eyes**: two warm eyes open on the display. Speak once they stand open. While Home Assistant works
  on it, the eyes turn into rings with a light running round them. While it answers, they smile and
  move with the voice. Afterwards they close and the clock comes back.

The answer plays at the alert volume, `alertVolume`, as a share of the master volume. A radio
station that was playing comes back afterwards. See [Volume](sounds.md#volume).

With **Play the answer while it loads** on (the default), the clock starts to speak once the beginning
of the answer has arrived and loads the rest while it speaks. With an AI agent behind Home Assistant
it can start before the agent has finished writing. If the answer stutters, switch it off under
**System → Voice assistant**: the clock then loads the whole answer before it speaks. This works for
MP3 answers. Others always load in full first.

**Confirm commands** decides what you hear when Home Assistant carries out a command itself, such as
"turn off the kitchen light":

- **Spoken answer** (the default): Home Assistant's answer, such as "Turned off the light".
- **Tone**: a short rising tone instead of the answer.
- **Tone in chosen areas**: the tone only when everything the command switched lies in the areas you
  tick. Anything else is spoken. The clock lists Home Assistant's areas once it is connected.

Questions, answers that ask something back, answers from an AI agent, commands that failed and errors
are always spoken. Home Assistant still writes its answer, so the tone saves the time the answer takes
to play, not the work Home Assistant does. If Home Assistant cannot list its areas or tell the clock
what lies in them, the hint under the areas says so, and every answer is spoken.

Home Assistant listens for about 15 seconds at most. To finish sooner, press the knob briefly. A
short press before you can speak cancels the request. While Home Assistant works on the answer or
speaks it, a short press stops it, and the clock does not listen again.

Turning the knob still opens the bars for brightness and volume, and a short press switches
between them while the bars are shown, as described in
[Buttons, knob & clock](device-controls.md#the-knob).

## Start it with "Hey AWTRIX"

Instead of holding the knob, you can say "Hey AWTRIX". This is experimental: the clock may not hear
every call, and it can start by mistake now and then.

1. In the web UI, go to **System → Voice assistant** and switch on **Wake word**. It takes effect at
   once. The switch appears once an assistant is chosen and set up.
2. Say "Hey AWTRIX". The display shows that the clock listens.
3. Ask straight away. With Home Assistant, what you say right after the word goes along: the clock
   sends it from the moment it heard the word.

The wake word works while **Status** shows *Ready*. With an app as the assistant, it opens the
app instead and works while the app is installed and switched on. The clock does not react to it
while it answers or handles another request, except to stop an answer of Home Assistant, as described
below. If nothing appears, say "Hey AWTRIX" again, a little closer to the clock. When the clock cannot
listen right now, **Wake word** says *Waits until the assistant is ready*, and **Status** says why.

With Home Assistant as the assistant, the wake word also stops an answer. Say it while Home Assistant
works on the answer or speaks it: the answer stops, the clock listens again, and you can ask something new.
Home Assistant knows what was said before, as with a question back. If you say nothing after the word,
the clock stops listening after five seconds. The clock hears its own voice too, so an answer that sounds like
the wake word may stop by itself. Then switch off **Stop the answer with the wake word** under
**System → Voice assistant**. The switch appears while the wake word is on.

**Sensitivity** appears while the wake word is on and sets how easily the clock hears the word. It is
saved at once. **Low** starts by
mistake less often and needs a clearer word. **High** hears you more easily and starts by mistake more
often. **Normal** suits most rooms.

For a finer step than the three levels, choose **Custom** and enter a **Cutoff** from 0.30 to 0.99.
It is saved when you leave the field or press Enter. A lower value hears you from further away and
starts by mistake more often. Choosing a level again replaces it.

## Your own wake word

The clock can listen for a word of your own instead of "Hey AWTRIX". It needs a
[microWakeWord](https://github.com/kahrendt/microWakeWord) model for that: a small `.tflite` file and
the `.json` file that belongs to it. The ready-made models of ESPHome fit, and so do models you
train yourself with the microWakeWord tools.

1. Get the model and its settings, for example `hey_jarvis.tflite` and `hey_jarvis.json`.
2. In the web UI, go to **System → Voice assistant**. With **Wake word** on, **Word** shows the word
   the clock listens for.
3. Press **Upload** and choose both files together.

The clock checks the model and listens for the new word within a second. **Word** and the help under
**Wake word** show its name. The clock keeps the word across restarts and updates. **Use built-in**
goes back to "Hey AWTRIX". A factory reset removes your word.

The clock takes a streaming microWakeWord model of at most 512 KB for features every 10 ms, as
ESPHome uses them, with settings that name `probability_cutoff` and `sliding_window_size`, at the
top or under `micro` as in ESPHome's files. **Sensitivity** and **Cutoff** work with your word too:
**Normal** uses the cutoff from its settings.

If the clock refuses a word, it says why, and the word in use stays. If the files of your word are
damaged, for example by a power cut while saving, **Word** says *Your upload is not used* and why,
and the clock listens for "Hey AWTRIX" until you upload the word again.

For scripts and tools: [`/api/v1/voice/wake-word`](../reference/http.md#get-apiv1voicewake-word).

## Commands for the clock's room

Assist can take "turn on the lights" to mean the lights in the room the clock stands in. For that,
tell the clock which room it is in:

1. In Home Assistant, open **Settings → Devices & services → Devices** and pick a device in the
   clock's room. This can be the clock itself or anything else in that room. It needs an
   **Area**.
2. Copy the address of that device page from the browser, for example
   `http://homeassistant.local:8123/config/devices/device/0123456789abcdef0123456789abcdef`.
3. In the web UI, go to **System → Voice assistant** and open **Home Assistant settings**. Paste the
   address into **Room device** and leave the field. It is saved at once, and the clock keeps only
   the device ID at the end. The field appears once the clock is connected.

Requests then use that device's area. If you move the device to another area in Home Assistant,
the next request follows. Empty the field to switch this off.

## Start it from Home Assistant

You can also start the assistant without touching the clock, for example from a dashboard button or an
automation.

1. Connect the clock to Home Assistant over MQTT and switch on discovery, as described in
   [Home Assistant](home-assistant.md).
2. In Home Assistant, open the clock's device page. It has a button called **Assist**.
3. Press it. The clock starts listening, just as if you had held the knob.

The button works only while **Status** shows *Ready*. With an app as the assistant, it opens
the app instead. Without discovery, publish an empty message to
[`<prefix>/cmd/voice/start`](../reference/mqtt.md#voicestart).

### Quiet the room while the clock listens

A television in the room ends up in the recording: the speech recognition writes down its voices as
well as yours, and the clock keeps listening while the TV talks. The device page has a sensor called
**Assist state** for this. It reads `idle`, `listening`, `processing`, `responding` or `error`, from
[`<prefix>/state/voice`](../reference/mqtt.md#statevoice). An automation can pause the TV when the
state leaves `idle` and play it again once the clock has been idle for a moment. The entity IDs
depend on the names in your Home Assistant:

```yaml
alias: Pause the TV while the clock listens
mode: single
triggers:
  - trigger: state
    entity_id: sensor.awtrix_assist_state
    from: idle
conditions:
  - condition: state
    entity_id: media_player.living_room
    state: playing
actions:
  - action: media_player.media_pause
    target:
      entity_id: media_player.living_room
  - wait_for_trigger:
      - trigger: state
        entity_id: sensor.awtrix_assist_state
        to: idle
        for: "00:00:02"
    timeout: "00:05:00"
  - action: media_player.media_play
    target:
      entity_id: media_player.living_room
```

The two seconds keep the TV paused between a question back and your answer.

### Keep listening after AI answers

After an answer that asks nothing, the clock waits for the knob or the wake word. If you ask an AI
agent in Home Assistant one thing after another, for example for one joke after the next, the clock
can listen after each of its answers as well:

1. Open **System → Voice assistant** in the web UI.
2. Switch on **Keep listening after AI answers**.

After every answer of the AI agent, the clock then listens for five seconds, also when the answer
asks nothing. You simply reply in the same conversation, as after a question. After ten replies in a
row, the clock waits for the knob or the wake word again. Commands Home Assistant carries out itself,
such as "turn off the light", still end the conversation unless the answer asks something.

This is off by default, because talk in the room or a television then reaches the AI agent. It works
best with the automation above, which pauses the room's media while the clock listens. Switch it off
if the agent answers things nobody asked it.

### Keep a log of questions and answers

The clock can send each question and Home Assistant's answer to your MQTT broker, for example for a
log of the day in Home Assistant. This is off by default, because anyone who can read the broker
sees what was asked.

1. Open **System → Voice assistant** in the web UI.
2. Switch on **Report questions and answers over MQTT**.

After each answer, the clock sends one message to
[`<prefix>/state/voice/exchange`](../reference/mqtt.md#statevoiceexchange). It holds what Home
Assistant heard, its answer as text, the conversation and whether Home Assistant answered by itself:

```json
{"question":"What's the weather tomorrow?","answer":"Sunny, up to 12 degrees.","conversation_id":"01JX4N0Q8M2V","local":false}
```

An automation can write each exchange into a to-do list, for example one of the Local To-do
integration. Replace `awtrixNG` with your clock's prefix. The entity ID depends on the name of
your list:

```yaml
alias: Log what the clock was asked
mode: queued
triggers:
  - trigger: mqtt
    topic: awtrixNG/state/voice/exchange
actions:
  - action: todo.add_item
    target:
      entity_id: todo.voice_log
    data:
      item: "{{ now().strftime('%H:%M') }} {{ trigger.payload_json.question }}"
      description: "{{ trigger.payload_json.answer }}"
```

The messages are not retained, so the broker keeps none of them.

## Ask an AI with Lumen Assistant {#lumen-assistant}

Lumen Assistant answers your question with an AI service and needs no Home Assistant. It sends what
you say to a speech service, the text to a chat service, and reads the reply aloud. OpenAI works with
the settings as they are. Any service with the same interface works too, also one on a computer in
your own network.

1. Install [Lumen Assistant](https://awtrix.de/script/BPaUPcm3uFwb) from the [AWTRIX Hub](hub.md), and accept the `ai` module it asks for.
2. In the web UI, go to **System → Voice assistant**, open the **Assistant** list and pick
   **LumenAssistant**.
3. Go to **Apps** and press **⚙** on the app's row. Under **API keys**, paste the key of your service
   into its field, for example **OpenAI key**, and press **Save**. See
   [API keys](../getting-started/web-ui.md#api-keys). A local service needs no key.
4. Hold the knob, or say "Hey AWTRIX" with **Wake word** on, and ask.

You can also ask it for the time and the date, to change the brightness or the volume, and to turn
the display on or off.

A wave on the display shows what the app is doing. It is blue and follows your voice while the app
listens, purple while it thinks, and orange and follows the voice while it answers. After the answer
it listens again, so you can simply ask a follow-up. If you say nothing for five seconds, it closes.
The app remembers the conversation until it closes.

A press on the knob or on select ends your question early. While the app thinks or answers, a press
stops it, and it listens again. Holding select closes it.

### Its settings

The settings are under **Apps → ⚙**.

| Setting | Key | Default | Meaning |
|---|---|---|---|
| **Chat address** | `chat_url` | `https://api.openai.com/v1/chat/completions` | the service that answers your questions |
| **Chat model** | `chat_model` | `gpt-5.4-nano` | its model |
| **Speech address** | `hear_url` | `https://api.openai.com/v1/audio/transcriptions` | the service that turns your speech into text |
| **Speech model** | `hear_model` | `gpt-4o-mini-transcribe` | its model |
| **Reply address** | `say_url` | empty | the service that reads the answer aloud. Empty: the clock's own voice |
| **Reply model** | `say_model` | empty | its model |
| **Voice** | `say_voice` | empty | its voice |
| **Language** | `language` | empty | the language you speak as a short code, for example `de` or `en`. Empty: the service detects it |
| **Instruction** | `system` | answer briefly, in the language of the question | what the model is told before every question |
| **Follow-up questions** | `followup` | on | listen again after an answer |
| **Waiting time** | `wait` | 5 s | how long it waits for you to start talking, 1 to 15 s |
| **Speech pause** | `pause` | 800 ms | after a pause this long your question counts as finished, 300 to 3000 ms |
| **OpenAI key**, **Groq key**, **OpenRouter key**, **Mistral key** | `openai_key`, `groq_key`, `openrouter_key`, `mistral_key` | empty | one key per service, see below |

For OpenAI's voice, set **Reply address** to `https://api.openai.com/v1/audio/speech`, **Reply model**
to `gpt-4o-mini-tts` and **Voice** to `alloy`. The clock's own voice starts sooner, because a voice from
a service has to arrive first.

### Other services and local ones

Change the addresses and models. Use one service for speech and chat, or a different one for each.

To run everything on your own computer, with no account and no key, use
[awtrix-local-ai](https://github.com/Blueforcer/awtrix-local-ai). It offers speech recognition and a
chat model in your network and sets up the app on the clock.

| Service | Speech to text | Chat | Model, for example |
|---|---|---|---|
| Groq | `https://api.groq.com/openai/v1/audio/transcriptions` | `https://api.groq.com/openai/v1/chat/completions` | `whisper-large-v3`, `llama-3.3-70b-versatile` |
| OpenRouter | | `https://openrouter.ai/api/v1/chat/completions` | the name OpenRouter shows |
| Mistral | | `https://api.mistral.ai/v1/chat/completions` | the name Mistral shows |
| Ollama on your computer | | `http://192.168.1.20:11434/v1/chat/completions` | `llama3.2` |
| LM Studio on your computer | | `http://192.168.1.20:1234/v1/chat/completions` | the model you loaded |
| Your own Whisper server | `http://192.168.1.20:8000/v1/audio/transcriptions` | | what the server offers |

Replace `192.168.1.20` with your computer's address. The service has to accept connections from your
network, not only from its own computer.

### Keys for each service

The app has one key per service. Each key goes only to the host of its service, the server name in the
address:

| Field | Goes only to |
|---|---|
| **OpenAI key** | `api.openai.com` |
| **Groq key** | `api.groq.com` |
| **OpenRouter key** | `openrouter.ai` |
| **Mistral key** | `api.mistral.ai` |

For each address, the app picks the key that may go there, so you can mix services. Fill in only the
keys of the services you use. A local service needs no key.

The app sends no key to a host that is not in this table. To use a key with another host, edit the
app's code: on the **Scripts** tab, open **LumenAssistant**, change `hosts=` in the `@secret` line of that
key to your host and save. The clock erases a key when its `hosts=` changes, so enter the key again.

A key goes over `https://`, and over `http://` only to an address in your own network that its line
lists. See [Where a key may go](scripting/network.md#where-a-key-may-go). The app sends no key to any
other address, and `http://` works there without one.

### Messages of the app

| The display shows | What to do |
|---|---|
| **MICROPHONE BUSY** | Something else is using the microphone, or it stopped. Try again in a moment. |
| **NO CONNECTION** | The service did not answer. Check its address, and that it can be reached from the clock. |
| **CHECK SETTINGS** | The address in the settings is not valid, or the voice service answered with something other than sound. Check the address. |
| **KEY MISSING** | The service wants a key, and the app has none for this address. Enter it under **Apps → ⚙**, or see [Keys for each service](#keys-for-each-service). |
| **WRONG KEY** | The service refused the key. Check it, and enter it again. |
| **WRONG ADDRESS OR MODEL** | The service does not know this address or model. Check both in the settings. |
| **CHECK ACCOUNT OR LIMIT** | The service refused because of your account. Check its credit and limits. |
| **SERVICE ERROR** | The service has a problem. Try again later. |
| **EMPTY ANSWER** | The service answered, but not in the expected format. Check the address. |
| **TOO MANY STEPS** | The model did not finish its answer. Ask again. |
| **OUT OF MEMORY** | The clock is short of memory. Try again in a moment. If it happens again, restart the clock. |
| **RECORDING LOST** | The recording was gone before it could be sent. Ask again. |
| **NO VOICE** | The clock's own voice could not start. Try again in a moment. |
| **ERROR** and a number | The service's own answer, or a status from the clock. |

## When it does not work

**Status** says what stops the assistant:

| Status shows | What to do |
|---|---|
| Not set up | Enter the address and the token and press **Connect**. |
| No connection | Check the address and that Home Assistant runs. The clock keeps trying. |
| Token refused | Create a new long-lived access token, paste it into **Token** and press **Connect**. |
| Speech not set up | The voice assistant needs speech-to-text and text-to-speech. Add them in Home Assistant, or pick another one under **HA assistant**. |
| Home Assistant error | Home Assistant reported a problem. Its log says which. |
| Microphone error | The wake word lost the microphone. The clock tries again by itself. Switching **Wake word** off and on tries at once. If the message stays, restart the clock. |
| Microphone update pending | Keep the clock on USB power. The update installs by itself within a few minutes. If the message stays, restart the clock on USB power. If it still stays after three restarts, see [Microphone controller updates](updating.md#mcu-updates). |
| Settings unreadable | The saved settings cannot be read. Choose the assistant and set it up again. |
| App not available | The app is not installed or cannot answer. Install it again or pick another assistant. |
| App switched off | Switch it on in the **Apps** tab. |
| App has an error | Open it in the **Scripts** tab. The editor shows the error. |

When a request fails, the clock stays ready. For five minutes, or until the next request, **Status**
shows the reason behind *Last try*:

| Last try | What to do |
|---|---|
| Not understood | Speak right after the clock starts listening, without long pauses. |
| Wi-Fi too slow | Move the clock closer to the router. |
| Home Assistant too slow | Use a faster speech-to-text or text-to-speech. |
| Microphone error | The microphone stopped while you spoke. Try again. If it happens again, restart the clock. |
| Playback error | The answer could not be played. The text-to-speech has to answer in MP3 or WAV. |
| No connection | The connection dropped during the request. Try again. |
| Home Assistant error | Home Assistant reported a problem. Its log says which. |

## Privacy

The clock records only from the start of a request until Home Assistant hears you finish, you press
the knob, or a minute has passed. After the wake word, the request starts where the clock heard the
word. After an answer with a question in it, after every answer of an AI agent with **Keep listening
after AI answers** on, or when the wake word stopped an answer, the clock records again until you
finish, or for five seconds if you say nothing. The recording goes straight to your Home Assistant, and is not
stored on the clock. With **Assistant** on **Off**, the microphone is not used for the assistant at
all.

With **Wake word** on, the microphone listens all the time while the assistant is ready, and while
an app answers. With **Stop the answer with the wake word** on, it also listens while Home Assistant
handles a request. The clock itself listens for its wake word. While it listens, it keeps at most the
last second of sound in memory and stores nothing. Only the request after the wake word goes to
Home Assistant.

With **Report questions and answers over MQTT** on, the clock also sends each question and Home
Assistant's answer as text to your MQTT broker. Anyone who can read the broker sees them.

With an app as the assistant, the app records what you say and decides where it goes, for example
to a speech service on the internet. Any app that uses voice can record while it is shown, also
when it is not the assistant. Its recordings stay in the clock's memory only while the app uses
them.

Lumen Assistant sends each question and the earlier questions and answers of the conversation to the
services in its settings. What those services do with them is up to them. With local services, nothing leaves
your network.

Without a [web login](../reference/http.md#authentication), any web page opened in a browser on the
same network can change scripts and app settings on the clock, and with that reach API keys and the
microphone. Set a login.

## Related

- [Home Assistant](home-assistant.md): entities and notifications over MQTT
- [Voice in scripts](voice-scripts.md): write an app that listens and answers
- [Install on TC002](../getting-started/tc002.md)
- [`/api/v1/voice`](../reference/http.md#apiv1voice): the same settings over HTTP, and
  [`POST /api/v1/voice/start`](../reference/http.md#post-apiv1voicestart) to start the assistant
