#include "VoiceErrors.h"
#include "platform/tc002/voice/AssistSession.h"

#include <algorithm>
#include <climits>

#include "core/api/JsonReader.h"
#include "core/api/JsonWriter.h"

namespace awtrix::tc002::voice {
namespace {
long long number(const api::JsonReader& r, const char* key) {
  long long out = -1;
  api::memberValue(r, key).asLong(out);
  return out;
}
bool succeeded(const api::JsonReader& r) {
  bool success = false;
  api::memberValue(r, "success").asBool(success);
  return success;
}
// The settings page lists at most this many areas; a name longer than kMaxAreaNameBytes shows the id.
constexpr std::size_t kMaxListedAreas = 100, kMaxAreaNameBytes = 200;
// Home Assistant's error code, when it is a plain one, for the settings page.
std::string errorCode(const api::JsonReader& r) {
  std::string code = api::memberText(api::memberValue(r, "error"), "code");
  const bool plain = !code.empty() && code.size() <= 40 && std::all_of(code.begin(), code.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
  return plain ? code : "failed";
}
}  // namespace
const char* AssistSession::name(State state) {
  switch (state) {
    case State::Offline:
      return "offline";
    case State::Connecting:
      return "connecting";
    case State::Ready:
      return "ready";
    case State::Starting:
      return "starting";
    case State::Listening:
      return "listening";
    case State::Processing:
      return "processing";
    case State::Speaking:
      return "speaking";
    case State::Error:
      return "error";
  }
  return "error";
}
bool AssistSession::busy() const {
  return state_ == State::Starting || state_ == State::Listening ||
         state_ == State::Processing || state_ == State::Speaking;
}
bool AssistSession::send(std::string json) {
  return ports_.send(std::move(json), false);
}
void AssistSession::connecting(const Config& config, int64_t now) {
  drop();
  config_ = config;
  state_ = State::Connecting;
  deadline_ = now + kConnectMs;
  supported_ = false;
  // What lies in the chosen areas is looked up anew on this connection; the areas listed before
  // stay on the settings page until Home Assistant lists them again.
  areasList_ = lookup_ = 0;
  areaEntities_.clear();
  areaEntitiesKnown_ = false;
  areasError_.clear();
  probeAt_ = now;
  microphone_.probe();
}
void AssistSession::drop() {
  microphone_.cancel();
  ports_.stopSpeaker();
  ports_.disconnect();
  state_ = State::Offline;
  early_ = false;
}
void AssistSession::cancel() {
  drop();
  error_.clear();
  lastError_.clear();
}
void AssistSession::fail(const char* code, int64_t now) {
  if (busy()) {
    lastError_ = code;
    lastErrorUntil_ = now + kLastErrorMs;
  } else {
    error_ = code;
  }
  drop();
  state_ = State::Error;
  deadline_ = now + kRetryMs;
}
void AssistSession::lost(int64_t now) {
  fail(errors::connectionLost, now);
}
bool AssistSession::begin(int64_t now, bool resume) {
  if (!ready()) return false;
  if (!resume) conversation_.clear();
  // A request that resumes a conversation ends quietly when nobody speaks, as a question back does.
  followUp_ = resume;
  followUps_ = 0;
  lookUpAreas();
  return startRun(now);
}
// With the tone for chosen areas, every request asks Home Assistant anew what lies in them: a device
// moved since still counts right. The answer comes while the question is still spoken.
void AssistSession::lookUpAreas() {
  if (config_.confirm != Confirm::Areas || config_.confirmAreas.empty() || request_ > INT_MAX - 4) return;
  lookup_ = ++request_;
  std::string json;
  api::JsonWriter w(json);
  w.beginObject()
      .member("id", lookup_)
      .member("type", "extract_from_target")
      .key("target")
      .beginObject()
      .key("area_id")
      .beginArray();
  for (const std::string& area : config_.confirmAreas) w.value(area);
  w.endArray().endObject().endObject();
  // When it cannot go out, the request that follows fails the same way.
  send(std::move(json));
}
void AssistSession::areasLookedUp(const api::JsonReader& r) {
  auto entities = api::memberValue(api::memberValue(r, "result"), "referenced_entities");
  if (!succeeded(r) || !entities.isArray() || !entities.enterArray()) {
    // The entities of an earlier look-up on this connection still count.
    areasError_ = errorCode(r);
    return;
  }
  std::vector<std::string> found;
  while (entities.nextElement()) {
    std::string id;
    if (entities.isString() && entities.appendString(id) && !id.empty()) found.push_back(std::move(id));
    if (!entities.skipValue()) break;
  }
  std::sort(found.begin(), found.end());
  areaEntities_ = std::move(found);
  areaEntitiesKnown_ = true;
  areasError_.clear();
}
void AssistSession::areasListed(const api::JsonReader& r) {
  auto entries = api::memberValue(r, "result");
  if (!succeeded(r) || !entries.isArray() || !entries.enterArray()) {
    areas_ = "[]";
    areasError_ = errorCode(r);
    return;
  }
  std::string list;
  api::JsonWriter w(list);
  w.beginArray();
  std::size_t listed = 0;
  while (listed < kMaxListedAreas && entries.nextElement()) {
    const std::string id = api::memberText(entries, "area_id");
    std::string name = api::memberText(entries, "name");
    if (name.empty() || name.size() > kMaxAreaNameBytes) name = id;
    if (!id.empty() && id.size() <= kMaxAreaIdBytes) {
      w.beginObject().member("id", id).member("name", name).endObject();
      ++listed;
    }
    if (!entries.skipValue()) break;
  }
  w.endArray();
  areas_ = std::move(list);
}
// Whether the answer only confirms a command Home Assistant carried out itself (processed_locally),
// on entities only, all in the chosen areas if set, so the tone may play; all else is spoken.
bool AssistSession::confirmsOnly(bool local, const api::JsonReader& output) const {
  if (config_.confirm == Confirm::Speech || continues_ || !local) return false;
  const bool areas = config_.confirm == Confirm::Areas;
  if (areas && !areaEntitiesKnown_) return false;
  const auto response = api::memberValue(output, "response");
  if (api::memberText(response, "response_type") != "action_done") return false;
  const auto data = api::memberValue(response, "data");
  auto failed = api::memberValue(data, "failed");
  if (!failed.isArray() || !failed.enterArray() || failed.nextElement()) return false;
  auto success = api::memberValue(data, "success");
  if (!success.isArray() || !success.enterArray()) return false;
  bool switched = false;
  while (success.nextElement()) {
    // Home Assistant names an area or a floor it was asked for next to the entities it switched there.
    if (api::memberText(success, "type") == "entity") {
      const std::string id = api::memberText(success, "id");
      if (id.empty() || (areas && !std::binary_search(areaEntities_.begin(), areaEntities_.end(), id)))
        return false;
      switched = true;
    }
    if (!success.skipValue()) return false;
  }
  return switched;
}
bool AssistSession::startRun(int64_t now) {
  if (request_ > INT_MAX - 2) {
    fail(errors::connectionLost, now);
    return false;
  }
  lastError_.clear();
  handler_ = -1;
  stt_ = recognitionEnded_ = runEnded_ = playbackEnded_ = false;
  continues_ = spoke_ = early_ = confirmOnly_ = false;
  streamed_ = {};
  // A run that ends without an answer leaves nothing to pair with the next run's answer.
  question_.clear();
  questionEnded_ = -1;
  microphone_.cancel();
  run_ = ++request_;
  std::string json;
  api::JsonWriter w(json);
  w.beginObject()
      .member("id", run_)
      .member("type", "assist_pipeline/run")
      .member("start_stage", "stt")
      .member("end_stage", "tts");
  if (!config_.pipeline.empty()) w.member("pipeline", config_.pipeline);
  if (!config_.device.empty()) w.member("device_id", config_.device);
  if (followUp_ && !conversation_.empty()) w.member("conversation_id", conversation_);
  w.key("input")
      .beginObject()
      .member("sample_rate", 16000)
      .member("noise_suppression_level", kNoiseSuppressionLevel)
      .member("auto_gain_dbfs", kAutoGainDbfs)
      .endObject()
      .endObject();
  state_ = State::Starting;
  deadline_ = now + kStartMs;
  began_ = now;
  if (!send(std::move(json))) {
    fail(errors::haError, now);
    return false;
  }
  return true;
}
void AssistSession::stopCapture(int64_t now) {
  if (!microphone_.capturing()) return;
  if (questionEnded_ < 0) questionEnded_ = now;
  microphone_.stop(now);
  deadline_ = now + kCaptureEndMs;
}
void AssistSession::endInput(int64_t now) {
  if (state_ == State::Starting || state_ == State::Listening) {
    if (!microphone_.capturing()) {
      cancel();
      return;
    }
    stopCapture(now);
    state_ = State::Processing;
  }
}
bool AssistSession::stop() {
  if (state_ != State::Processing && state_ != State::Speaking) return false;
  // Unsubscribing ends the run in Home Assistant, and what it still sends has the old id and is
  // ignored; when the message cannot go out, the clock stops anyway and the run ends by itself.
  if (request_ < INT_MAX) {
    std::string json;
    api::JsonWriter(json)
        .beginObject()
        .member("id", ++request_)
        .member("type", "unsubscribe_events")
        .member("subscription", run_)
        .endObject();
    send(std::move(json));
  }
  microphone_.cancel();
  ports_.stopSpeaker();
  early_ = continues_ = followUp_ = false;
  becomeReady();
  return true;
}
void AssistSession::press(int64_t now) {
  if (!stop()) endInput(now);
}
bool AssistSession::audio(const StreamEvent& e, int64_t now) {
  if (!e.fromHistory && (now < e.hostAtMs || now - e.hostAtMs > 250)) return false;
  std::string bytes(1, static_cast<char>(handler_));
  bytes.reserve(1 + e.samples.size() * 2);
  for (int16_t sample : e.samples) {
    const uint16_t value = static_cast<uint16_t>(sample);
    bytes.push_back(static_cast<char>(value & 255));
    bytes.push_back(static_cast<char>(value >> 8));
  }
  return ports_.send(std::move(bytes), true);
}
void AssistSession::eof(int64_t now) {
  if (recognitionEnded_) return;
  if (!ports_.send(std::string(1, static_cast<char>(handler_)), true)) {
    fail(errors::audioTooSlow, now);
    return;
  }
  state_ = State::Processing;
  deadline_ = now + kAnswerMs;
}
void AssistSession::apply(MicrophoneClient::Report report, int64_t now) {
  using Report = MicrophoneClient::Report;
  switch (report) {
    case Report::None:
    case Report::Audio:
      return;
    case Report::Available:
      supported_ = true;
      return;
    case Report::Unavailable:
      supported_ = false;
      return;
    case Report::Started:
      state_ = State::Listening;
      deadline_ = began_ + kListenMs;
      quietUntil_ = now + kFollowUpQuietMs;
      return;
    case Report::Gap:
    case Report::Ended:
      fail(errors::microphoneFailed, now);
      return;
    case Report::Stopped:
      if (microphone_.started() && microphone_.error().empty())
        eof(now);
      else
        fail(errors::microphoneFailed, now);
      return;
  }
}
void AssistSession::receive(const StreamEvent& e, int64_t now) {
  const MicrophoneClient::Report report = microphone_.receive(e, now);
  apply(report, now);
  if (report != MicrophoneClient::Report::Audio) return;
  if (!e.error.empty())
    fail(errors::microphoneFailed, now);
  else if (!audio(e, now))
    fail(errors::audioTooSlow, now);
}
void AssistSession::becomeReady() {
  state_ = State::Ready;
  deadline_ = 0;
}
void AssistSession::finish(int64_t now) {
  if (continues_ && !conversation_.empty() && followUps_ < kMaxFollowUps) {
    // The answer asked something back, or came from the conversation agent with listenAfterAgent
    // on: listen again in the same conversation, without the wake word.
    ++followUps_;
    followUp_ = true;
    startRun(now);
    return;
  }
  followUp_ = false;
  becomeReady();
}
bool AssistSession::authenticate(const std::string& type, int64_t now) {
  if (state_ == State::Connecting && type == "auth_required") {
    std::string auth;
    api::JsonWriter(auth)
        .beginObject()
        .member("type", "auth")
        .member("access_token", config_.token)
        .endObject();
    if (!send(std::move(auth))) fail(errors::connectionLost, now);
    return true;
  }
  if (type == "auth_invalid") {
    fail(errors::tokenRejected, now);
    return true;
  }
  if (state_ == State::Connecting && type == "auth_ok") {
    request_ = 0;
    list_ = ++request_;
    std::string query;
    api::JsonWriter(query)
        .beginObject()
        .member("id", list_)
        .member("type", "assist_pipeline/pipeline/list")
        .endObject();
    if (!send(std::move(query))) {
      fail(errors::haError, now);
      return true;
    }
    if (config_.confirm == Confirm::Areas) {
      // The areas to choose from, for the settings page; the clock answers also without them.
      areasList_ = ++request_;
      std::string areas;
      api::JsonWriter(areas)
          .beginObject()
          .member("id", areasList_)
          .member("type", "config/area_registry/list")
          .endObject();
      send(std::move(areas));
    }
    return true;
  }
  return false;
}
void AssistSession::pipelinesListed(const api::JsonReader& r, int64_t now) {
  if (!succeeded(r)) {
    fail(errors::haError, now);
    return;
  }
  const auto result = api::memberValue(r, "result");
  const auto pipelines = api::memberValue(result, "pipelines");
  if (!pipelines.isArray()) {
    fail(errors::haError, now);
    return;
  }
  pipelines_ = std::string(pipelines.valueText());
  auto entries = pipelines;
  entries.enterArray();
  bool usable = false;
  const std::string wanted = config_.pipeline.empty()
                                 ? api::memberText(result, "preferred_pipeline")
                                 : config_.pipeline;
  while (entries.nextElement()) {
    if (api::memberText(entries, "id") == wanted &&
        !api::memberText(entries, "stt_engine").empty() &&
        !api::memberText(entries, "tts_engine").empty())
      usable = true;
    if (!entries.skipValue()) break;
  }
  if (!usable) {
    fail(errors::pipelineIncomplete, now);
    return;
  }
  error_.clear();
  becomeReady();
}
void AssistSession::text(std::string_view json, int64_t now) {
  if (json.size() > 65536 || !api::isWellFormed(json)) {
    fail(errors::haError, now);
    return;
  }
  api::JsonReader r(json);
  const std::string type = api::memberText(r, "type");
  if (authenticate(type, now)) return;
  const auto id = number(r, "id");
  if (type == "result" && id == list_ && state_ == State::Connecting) {
    pipelinesListed(r, now);
    return;
  }
  if (type == "result" && areasList_ > 0 && id == areasList_) {
    areasList_ = 0;
    areasListed(r);
    return;
  }
  if (type == "result" && lookup_ > 0 && id == lookup_) {
    lookup_ = 0;
    areasLookedUp(r);
    return;
  }
  if (!busy() || id != run_) return;
  if (type == "result") {
    if (!succeeded(r)) fail(errors::haError, now);
    return;
  }
  if (type == "event") runEvent(r, now);
}
void AssistSession::runEvent(const api::JsonReader& r, int64_t now) {
  const auto event = api::memberValue(r, "event");
  const auto data = api::memberValue(event, "data");
  const std::string stage = api::memberText(event, "type");
  if (stage == "error") {
    const auto code = api::memberText(data, "code");
    if (followUp_ && !spoke_ && code == "stt-no-text-recognized") {
      // Nobody answered the question back: the conversation ends without a complaint.
      microphone_.cancel();
      followUp_ = false;
      becomeReady();
      return;
    }
    fail(code == "stt-provider-missing" ||
                 code == "stt-provider-unsupported-metadata"
             ? errors::pipelineIncomplete
         : code == "stt-no-text-recognized" ? errors::nothingUnderstood
                                            : errors::haError,
         now);
    return;
  }
  if (stage == "run-start") {
    const auto handler =
        number(api::memberValue(data, "runner_data"), "stt_binary_handler_id");
    if (handler < 1 || handler > 255 || handler_ >= 0) {
      fail(errors::haError, now);
      return;
    }
    handler_ = static_cast<int>(handler);
    // Home Assistant names the conversation from the start, so an answer stopped before its end
    // still belongs to it.
    if (std::string id = api::memberText(data, "conversation_id"); !id.empty()) conversation_ = std::move(id);
    // A text-to-speech that speaks while the agent writes serves the answer here from the start.
    const auto output = api::memberValue(data, "tts_output");
    bool streams = false;
    api::memberValue(output, "stream_response").asBool(streams);
    streamed_ = {};
    if (streams && ttsTarget(config_, api::memberText(output, "url"), streamed_.target)) {
      streamed_.mime = api::memberText(output, "mime_type");
      streamed_.early = true;
    } else {
      streamed_.target.clear();
    }
  } else if (stage == "stt-start") {
    if (handler_ < 0 || stt_) {
      fail(errors::haError, now);
      return;
    }
    stt_ = true;
    began_ = now;
    deadline_ = now + kCaptureStartMs;
    microphone_.start(now);
  } else if (stage == "stt-vad-start") {
    spoke_ = true;
  } else if (stage == "stt-vad-end") {
    if (questionEnded_ < 0) questionEnded_ = now;
  } else if (stage == "stt-end") {
    if (questionEnded_ < 0) questionEnded_ = now;
    question_ = api::memberText(api::memberValue(data, "stt_output"), "text");
    recognitionEnded_ = true;
    stopCapture(now);
    state_ = State::Processing;
    deadline_ = now + kAnswerMs;
  } else if (stage == "intent-progress") {
    // Home Assistant began to speak the answer while the agent still writes it: it may play from
    // here on, as far as the clock's setting and the answer's type allow.
    bool speaking = false;
    if (state_ == State::Processing && !early_ && !streamed_.target.empty() &&
        api::memberValue(data, "tts_start_streaming").asBool(speaking) && speaking && ports_.speak(streamed_)) {
      early_ = true;
      deadline_ = now + kSpeakMs;
    }
  } else if (stage == "intent-end") {
    const auto output = api::memberValue(data, "intent_output");
    bool more = false;
    api::memberValue(output, "continue_conversation").asBool(more);
    const auto speech = api::memberValue(api::memberValue(output, "response"), "speech");
    const std::string said = api::memberText(api::memberValue(speech, "plain"), "speech");
    bool local = false;
    // The conversation agent answered: processed_locally is there, and false.
    const bool agent = api::memberValue(data, "processed_locally").asBool(local) && !local;
    // Home Assistant flags a question back only at the end, so any '?' continues, also in a local
    // answer, and with listenAfterAgent any agent answer with words. Others end the conversation.
    continues_ = more || said.find('?') != std::string::npos ||
                 (config_.listenAfterAgent && agent && !said.empty());
    confirmOnly_ = confirmsOnly(local, output);
    if (std::string id = api::memberText(output, "conversation_id"); !id.empty()) conversation_ = std::move(id);
    // Recorded here rather than when the answer plays: an answer stopped before it plays, or
    // confirmed by the tone instead, was still given.
    exchange_ = {question_, said, conversation_, local, exchange_.count + 1};
  } else if (stage == "tts-end") {
    const auto output = api::memberValue(data, "tts_output");
    Answer answer{"", api::memberText(output, "mime_type"), false};
    if (state_ == State::Speaking || !ttsTarget(config_, api::memberText(output, "url"), answer.target)) {
      fail(errors::playbackFailed, now);
      return;
    }
    if (early_ && answer.target != streamed_.target) {
      // Not the answer that already plays: this one counts.
      ports_.stopSpeaker();
      early_ = playbackEnded_ = false;
    }
    // An early answer plays on, as it is the same one. A local command may get the tone instead of
    // its answer, which plays when the tone cannot.
    const bool toned = !early_ && confirmOnly_ && ports_.chime && ports_.chime();
    if (!early_ && !toned && !ports_.speak(answer)) {
      fail(errors::playbackFailed, now);
      return;
    }
    state_ = State::Speaking;
    deadline_ = now + kSpeakMs;
  } else if (stage == "run-end") {
    runEnded_ = true;
    if (state_ != State::Speaking) {
      fail(errors::haError, now);
      return;
    }
    if (playbackEnded_) finish(now);
  }
}
void AssistSession::playbackDone(bool success, int64_t now) {
  if (!answering()) return;
  if (!success) {
    fail(errors::playbackFailed, now);
    return;
  }
  playbackEnded_ = true;
  if (runEnded_) finish(now);
}
void AssistSession::tick(int64_t now) {
  if (!lastError_.empty() && now >= lastErrorUntil_) lastError_.clear();
  if (state_ == State::Ready && !supported_ && now - probeAt_ >= kStreamAnswerMs) {
    probeAt_ = now;
    microphone_.probeAgain();
  }
  if (state_ == State::Error || state_ == State::Offline ||
      state_ == State::Ready)
    return;
  if (deadline_ && now >= deadline_) {
    fail(state_ == State::Connecting ? errors::connectionLost : errors::timeout, now);
    return;
  }
  if (followUp_ && state_ == State::Listening && !spoke_ && now >= quietUntil_) endInput(now);
  apply(microphone_.tick(now), now);
}
}  // namespace awtrix::tc002::voice
