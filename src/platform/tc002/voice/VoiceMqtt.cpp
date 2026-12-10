#include "platform/tc002/voice/VoiceMqtt.h"

#include "core/api/ApiRouter.h"
#include "core/api/JsonWriter.h"

namespace awtrix::tc002::voice {
bool handleMqtt(const std::string& topic, const std::function<bool()>& start, std::string& result) {
  if (topic != kStartTopic) return false;
  DispatchDetail detail;
  detail.message = "voice not ready";
  result = api::mqttResult(start() ? DispatchResult::Ok : DispatchResult::Unavailable, detail);
  return true;
}

const char* assistState(bool starting, AssistSession::State state, bool busy) {
  if (starting) return "listening";
  switch (state) {
    case AssistSession::State::Starting:
    case AssistSession::State::Listening:
      return "listening";
    case AssistSession::State::Processing:
      return "processing";
    case AssistSession::State::Speaking:
      return "responding";
    default:
      return busy ? "error" : "idle";
  }
}

bool StateReport::due(const char* state, bool online) {
  if (!online) {
    published_.clear();
    return false;
  }
  if (published_ == state) return false;
  published_ = state;
  return true;
}

std::string exchangeJson(const AssistSession::Exchange& exchange) {
  std::string out;
  api::JsonWriter w(out);
  w.beginObject()
      .member("question", exchange.question)
      .member("answer", exchange.answer)
      .member("conversation_id", exchange.conversation)
      .member("local", exchange.local)
      .endObject();
  return out;
}

bool ExchangeReport::due(unsigned count, bool enabled, bool online) {
  if (!enabled) {
    seen_ = count;
    return false;
  }
  if (!online || count == seen_) return false;
  seen_ = count;
  return true;
}
}  // namespace awtrix::tc002::voice
