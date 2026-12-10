#include "platform/tc002/voice/VoiceMqtt.h"

#include "core/api/ApiRouter.h"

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
}  // namespace awtrix::tc002::voice
