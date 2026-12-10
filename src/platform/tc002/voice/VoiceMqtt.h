#pragma once
#include <functional>
#include <string>

#include "core/mqtt/HaDiscovery.h"
#include "platform/tc002/voice/AssistSession.h"

namespace awtrix::tc002::voice {
// Starts a voice request like holding the knob; Home Assistant shows it as a button.
inline constexpr char kStartTopic[] = "cmd/voice/start";
inline constexpr ha::Entity kStartButton{
    "assist",
    R"J("p":"button","name":"Assist","ic":"mdi:microphone","cmd_t":"~/cmd/voice/start","pl_prs":"{}")J"};

// What the voice assistant is doing, retained, so an automation can quiet the room while the
// clock listens and answers, and bring it back once the conversation is over.
inline constexpr char kStateTopic[] = "state/voice";
inline constexpr ha::Entity kStateSensor{
    "voice",
    R"J("p":"sensor","name":"Assist state","ic":"mdi:account-voice","stat_t":"~/state/voice","dev_cla":"enum","ops":["idle","listening","processing","responding","error"])J"};

// Answers kStartTopic with its MQTT result, false for any other topic. start says whether a
// request began.
bool handleMqtt(const std::string& topic, const std::function<bool()>& start, std::string& result);

// The state kStateTopic carries. starting covers the wake word until the request runs; busy
// without a running request is the error shown on the screen.
const char* assistState(bool starting, AssistSession::State state, bool busy);

// Says when to publish a state: once per change, and again after the connection came back.
class StateReport {
 public:
  // online is false while the broker cannot be reached; the next state after it counts as new.
  bool due(const char* state, bool online);

 private:
  std::string published_;
};

// Each question and answer while reportExchanges is on, for an automation that keeps a log. Not
// retained: a restarted broker or a new subscriber never replays what someone asked.
inline constexpr char kExchangeTopic[] = "state/voice/exchange";

// The exchange as kExchangeTopic carries it: {"question","answer","conversation_id","local"}.
std::string exchangeJson(const AssistSession::Exchange& exchange);

// Says when to publish an exchange: once per new count, while the setting is on.
class ExchangeReport {
 public:
  // Exchanges while the setting is off count as seen, so switching it on sends none from before.
  // Offline, only the latest exchange waits: the clock keeps no backlog of what someone asked.
  bool due(unsigned count, bool enabled, bool online);

 private:
  unsigned seen_ = 0;
};
}  // namespace awtrix::tc002::voice
