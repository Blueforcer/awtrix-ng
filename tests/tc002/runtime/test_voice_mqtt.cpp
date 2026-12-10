#include "../../support.h"
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/api/JsonReader.h"
#include "core/mqtt/ByteSink.h"
#include "platform/tc002/voice/VoiceMqtt.h"

using namespace awtrix;
namespace voice = awtrix::tc002::voice;

constexpr auto check = awtrix::test::require;

std::string text(api::JsonReader r, const char* key) {
  std::string out;
  api::memberValue(r, key).appendString(out);
  return out;
}

int main() {
  int starts = 0;
  std::string result = "untouched";
  check(!voice::handleMqtt("cmd/apps/next", [&] { return ++starts > 0; }, result) &&
            result == "untouched" && starts == 0,
        "another topic is not ours");
  check(!voice::handleMqtt("cmd/voice/start/result", [&] { return ++starts > 0; }, result) &&
            starts == 0,
        "our own reply is no command");

  check(voice::handleMqtt("cmd/voice/start", [&] { return ++starts > 0; }, result) &&
            starts == 1 && result == "{\"ok\":true}",
        "a started request answers ok");
  check(voice::handleMqtt("cmd/voice/start", [&] { ++starts; return false; }, result) && starts == 2,
        "a refused request is answered");
  const api::JsonReader refused{std::string_view(result)};
  bool ok = true;
  check(api::memberValue(refused, "ok").asBool(ok) && !ok, "refusal is not ok");
  const api::JsonReader error = api::memberValue(refused, "error");
  check(text(error, "code") == "unavailable" && text(error, "message") == "voice not ready",
        "refusal says why");

  ha::DiscoveryContext ctx;
  ctx.prefix = "awtrix_1";
  ctx.uid = "uid1";
  ctx.platformEntities = &voice::kStartButton;
  ctx.platformEntityCount = 1;
  ha::StringSink sink;
  ha::emit(ctx, sink);
  const api::JsonReader button =
      api::memberValue(api::memberValue(api::JsonReader{std::string_view(sink.str)}, "cmps"), "assist");
  check(text(button, "p") == "button", "Home Assistant shows a button");
  check(text(button, "cmd_t") == std::string("~/") + voice::kStartTopic, "the button sends the start command");
  check(text(button, "uniq_id") == "uid1_assist", "the button has its own id");

  using State = voice::AssistSession::State;
  check(std::string(voice::assistState(true, State::Ready, true)) == "listening",
        "the wake word counts as listening before the request runs");
  check(std::string(voice::assistState(false, State::Starting, true)) == "listening" &&
            std::string(voice::assistState(false, State::Listening, true)) == "listening",
        "starting and recording are listening");
  check(std::string(voice::assistState(false, State::Processing, true)) == "processing", "thinking is processing");
  check(std::string(voice::assistState(false, State::Speaking, true)) == "responding", "the answer is responding");
  check(std::string(voice::assistState(false, State::Ready, true)) == "error",
        "busy without a request is the error on screen");
  check(std::string(voice::assistState(false, State::Ready, false)) == "idle" &&
            std::string(voice::assistState(false, State::Error, false)) == "idle" &&
            std::string(voice::assistState(false, State::Offline, false)) == "idle" &&
            std::string(voice::assistState(false, State::Connecting, false)) == "idle",
        "a clock that waits, failed earlier or has no connection is idle");

  voice::StateReport report;
  check(!report.due("idle", false), "nothing is published while offline");
  check(report.due("idle", true), "the first state after connecting is published");
  check(!report.due("idle", true), "an unchanged state is not published again");
  check(report.due("listening", true) && report.due("idle", true), "every change is published");
  check(!report.due("idle", false) && report.due("idle", true), "a reconnect publishes the state again");

  const ha::Entity both[] = {voice::kStartButton, voice::kStateSensor};
  ctx.platformEntities = both;
  ctx.platformEntityCount = 2;
  ha::StringSink twoSink;
  ha::emit(ctx, twoSink);
  const api::JsonReader cmps = api::memberValue(api::JsonReader{std::string_view(twoSink.str)}, "cmps");
  const api::JsonReader sensor = api::memberValue(cmps, "voice");
  check(text(sensor, "p") == "sensor" && text(sensor, "dev_cla") == "enum", "Home Assistant shows an enum sensor");
  check(text(sensor, "stat_t") == std::string("~/") + voice::kStateTopic, "the sensor reads the state topic");
  check(text(sensor, "uniq_id") == "uid1_voice", "the sensor has its own id");
  check(twoSink.str.find("\"ops\":[\"idle\",\"listening\",\"processing\",\"responding\",\"error\"]") !=
            std::string::npos,
        "the sensor lists every state");
  check(text(api::memberValue(cmps, "assist"), "p") == "button", "the button stays next to it");

  // An exchange goes out as it was said: quotes, backslashes and line breaks escaped, any other text
  // as it is, so the log in Home Assistant reads what was asked.
  voice::AssistSession::Exchange said;
  said.question = "What time is it in \"Paris\"?\nAnd in C:\\Rome?";
  said.answer = "In Paris it is “a quarter past ten”, as here. À bientôt!";
  said.conversation = "01JXYZ";
  said.local = true;
  said.count = 4;
  const std::string json = voice::exchangeJson(said);
  check(json == R"({"question":"What time is it in \"Paris\"?\nAnd in C:\\Rome?",)"
                R"("answer":"In Paris it is “a quarter past ten”, as here. À bientôt!",)"
                R"("conversation_id":"01JXYZ","local":true})",
        "the exchange as JSON: " + json);
  const api::JsonReader back{std::string_view(json)};
  bool local = false;
  check(text(back, "question") == said.question && text(back, "answer") == said.answer &&
            text(back, "conversation_id") == said.conversation && api::memberValue(back, "local").asBool(local) &&
            local,
        "and it reads back as it was");
  said.local = false;
  check(voice::exchangeJson(said).find(R"("local":false)") != std::string::npos, "an answer of the agent says so");

  voice::ExchangeReport exchanges;
  check(!exchanges.due(0, true, true), "nothing before the first exchange");
  check(!exchanges.due(1, false, true) && !exchanges.due(2, false, true), "nothing while the setting is off");
  check(!exchanges.due(2, true, true), "and switching it on sends nothing from before");
  check(exchanges.due(3, true, true) && !exchanges.due(3, true, true), "each new exchange once");
  check(!exchanges.due(4, true, false) && !exchanges.due(5, true, false),
        "nothing while the broker cannot be reached");
  check(exchanges.due(5, true, true) && !exchanges.due(5, true, true), "then only the latest exchange");
  check(!exchanges.due(6, true, false) && !exchanges.due(6, false, false) && !exchanges.due(6, true, true),
        "switching it off drops the exchange that waits for the broker");

  std::puts("voice mqtt: start command, refusal, foreign topics, the Home Assistant button, the assist state and "
            "the exchanges passed");
}
