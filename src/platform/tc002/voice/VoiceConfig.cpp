#include "core/StrCase.h"
#include "platform/tc002/voice/VoiceConfig.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>

#include "core/api/ApiRouter.h"
#include "core/api/JsonReader.h"
#include "core/api/JsonWriter.h"
#include "core/net/Url.h"
#include "platform/posix/Files.h"

namespace awtrix::tc002::voice {
namespace {
bool namesApp(const std::string& assistant) {
  return assistant.compare(0, kAssistantAppPrefix.size(), kAssistantAppPrefix) == 0;
}
bool validAssistant(const std::string& assistant) {
  return assistant == kAssistantOff || assistant == kHomeAssistant ||
         (namesApp(assistant) && api::isValidAppName(assistant.substr(kAssistantAppPrefix.size())));
}
bool safe(std::string_view text) {
  return std::all_of(text.begin(), text.end(), [](unsigned char c) {
    return c > 32 && c < 127 && c != '\\';
  });
}
bool stringField(const api::JsonReader& r, const char* name, std::string& value,
                 std::size_t limit) {
  const auto member = api::memberValue(r, name);
  if (!api::present(member)) return true;
  std::string next;
  if (!member.appendString(next) || next.size() > limit) return false;
  value = std::move(next);
  return true;
}
bool boolField(const api::JsonReader& r, const char* name, bool& value) {
  const auto member = api::memberValue(r, name);
  return !api::present(member) || member.asBool(value);
}
bool cutoffField(const api::JsonReader& r, std::optional<double>& value) {
  const auto member = api::memberValue(r, "wakeCutoff");
  if (!api::present(member)) return true;
  if (member.isNull()) {
    value.reset();
    return true;
  }
  double cutoff = 0;
  if (!member.asDouble(cutoff) || !(cutoff >= 0.3 && cutoff <= 0.99)) return false;
  value = cutoff;
  return true;
}
// Home Assistant's area ids: short and plain, kept in their order without repeats. Present, the list
// replaces the one before; an empty list chooses no area.
bool areasField(const api::JsonReader& r, std::vector<std::string>& areas) {
  auto entries = api::memberValue(r, "confirmAreas");
  if (!api::present(entries)) return true;
  if (!entries.isArray() || !entries.enterArray()) return false;
  std::vector<std::string> next;
  while (entries.nextElement()) {
    std::string id;
    if (!entries.isString() || !entries.appendString(id) || id.empty() || id.size() > kMaxAreaIdBytes ||
        !safe(id) || id.find('"') != id.npos)
      return false;
    if (std::find(next.begin(), next.end(), id) == next.end()) next.push_back(std::move(id));
    if (next.size() > kMaxConfirmAreas || !entries.skipValue()) return false;
  }
  areas = std::move(next);
  return true;
}
bool enabledField(const api::JsonReader& r, std::string& assistant) {
  const auto member = api::memberValue(r, "enabled");
  bool enabled = false;
  if (!api::present(member)) return true;
  if (!member.asBool(enabled)) return false;
  assistant = enabled ? kHomeAssistant : kAssistantOff;
  return true;
}
bool switchedOff(std::string_view json) {
  bool enabled = true;
  return api::memberValue(api::JsonReader(json), "enabled").asBool(enabled) && !enabled;
}
std::string serialize(const Config& c, bool secret) {
  std::string out;
  api::JsonWriter w(out);
  w.beginObject();
  if (!secret) w.member("enabled", c.assistant == kHomeAssistant);
  w.member("wakeWord", c.wakeWord).member("wakeSensitivity", wake::wakeSensitivityName(c.wakeSensitivity));
  if (c.wakeCutoff) w.member("wakeCutoff", *c.wakeCutoff);
  else w.memberNull("wakeCutoff");
  w.member("wakeInterrupts", c.wakeInterrupts).member("earlyAnswer", c.earlyAnswer);
  w.member("reportExchanges", c.reportExchanges).member("listenAfterAgent", c.listenAfterAgent);
  w.member("look", lookName(c.look));
  w.member("confirm", confirmName(c.confirm)).key("confirmAreas").beginArray();
  for (const std::string& area : c.confirmAreas) w.value(area);
  w.endArray();
  w.member("assistant", c.assistant)
      .member("url", c.url)
      .member("pipeline", c.pipeline)
      .member("device", c.device)
      .member("tokenSet", !c.token.empty());
  if (secret) w.member("token", c.token);
  w.endObject();
  return out;
}
// Returns the offending field, "" for the body as a whole, or nullptr when valid.
const char* applyConfig(std::string_view json, Config& c) {
  if (json.size() > 8192 || !api::isWellFormed(json)) return "";
  api::JsonReader r(json);
  if (!r.isObject()) return "";
  if (!enabledField(r, c.assistant)) return "enabled";
  if (!boolField(r, "wakeWord", c.wakeWord)) return "wakeWord";
  std::string sensitivity{wake::wakeSensitivityName(c.wakeSensitivity)};
  if (!stringField(r, "wakeSensitivity", sensitivity, 8) || !wake::parseWakeSensitivity(sensitivity, c.wakeSensitivity))
    return "wakeSensitivity";
  if (!cutoffField(r, c.wakeCutoff)) return "wakeCutoff";
  if (!boolField(r, "wakeInterrupts", c.wakeInterrupts)) return "wakeInterrupts";
  if (!boolField(r, "earlyAnswer", c.earlyAnswer)) return "earlyAnswer";
  if (!boolField(r, "reportExchanges", c.reportExchanges)) return "reportExchanges";
  if (!boolField(r, "listenAfterAgent", c.listenAfterAgent)) return "listenAfterAgent";
  std::string look{lookName(c.look)};
  if (!stringField(r, "look", look, 8) || !parseLook(look, c.look)) return "look";
  std::string confirm{confirmName(c.confirm)};
  if (!stringField(r, "confirm", confirm, 8) || !parseConfirm(confirm, c.confirm)) return "confirm";
  if (!areasField(r, c.confirmAreas)) return "confirmAreas";
  if (!stringField(r, "assistant", c.assistant, 68) || !validAssistant(c.assistant)) return "assistant";
  if (!stringField(r, "url", c.url, 512)) return "url";
  if (!stringField(r, "token", c.token, 4096)) return "token";
  if (!stringField(r, "pipeline", c.pipeline, 128)) return "pipeline";
  if (!stringField(r, "device", c.device, 64) ||
      !std::all_of(c.device.begin(), c.device.end(),
                   [](unsigned char ch) { return std::isalnum(ch); }))
    return "device";
  bool clear = false;
  if (!boolField(r, "clearToken", clear)) return "clearToken";
  if (clear) c.token.clear();
  while (!c.url.empty() && c.url.back() == '/') c.url.pop_back();
  WebSocket::Endpoint endpoint;
  if (!c.url.empty() && !parseOrigin(c.url, endpoint)) return "url";
  if (!c.token.empty() && !safe(c.token)) return "token";
  if (!c.pipeline.empty() && !safe(c.pipeline)) return "pipeline";
  return nullptr;
}
}  // namespace
const char* confirmName(Confirm confirm) {
  switch (confirm) {
    case Confirm::Tone:
      return "tone";
    case Confirm::Areas:
      return "areas";
    case Confirm::Speech:
      break;
  }
  return "speech";
}
bool parseConfirm(std::string_view text, Confirm& out) {
  for (Confirm confirm : {Confirm::Speech, Confirm::Tone, Confirm::Areas}) {
    if (text == confirmName(confirm)) {
      out = confirm;
      return true;
    }
  }
  return false;
}
const char* lookName(Look look) {
  switch (look) {
    case Look::Eyes:
      return "eyes";
    case Look::House:
      break;
  }
  return "house";
}
bool parseLook(std::string_view text, Look& out) {
  for (Look look : {Look::House, Look::Eyes}) {
    if (text == lookName(look)) {
      out = look;
      return true;
    }
  }
  return false;
}
bool parseOrigin(std::string_view url, WebSocket::Endpoint& out) {
  const auto parsed = net::parseUrl(url);
  if (!parsed || url.size() > 512 || !safe(url) || parsed->userinfo || !parsed->originOnly())
    return false;
  WebSocket::Endpoint e;
  e.tls = parsed->tls();
  auto host = parsed->host;
  if (host.front() == '[') host = host.substr(1, host.size() - 2);
  else if (host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") !=
           host.npos) return false;
  e.port = std::to_string(parsed->effectivePort);
  e.host = strcase::toLower(std::string(host));
  e.target = "/api/websocket";
  out = std::move(e);
  return true;
}
bool ttsTarget(const Config& config, std::string_view url,
               std::string& target) {
  if (url.empty() || url.size() > 4096 || !safe(url) ||
      url.find('#') != url.npos)
    return false;
  if (url.front() != '/') {
    const auto expected = net::parseUrl(config.url);
    const auto actual = net::parseUrl(url);
    if (!expected || !actual || expected->userinfo || actual->userinfo ||
        expected->effectivePort != actual->effectivePort || expected->scheme != actual->scheme)
      return false;
    if (!strcase::equalsIgnoreCase(expected->host, actual->host)) return false;
    url = actual->target;
  }
  // Only HA's TTS proxy; never fetch arbitrary administration paths with the
  // token.
  if (url.substr(0, 15) != "/api/tts_proxy/") return false;
  target.assign(url);
  return true;
}
bool onlyWakeChanged(const Config& before, const Config& after) {
  Config others = after;
  others.wakeWord = before.wakeWord;
  others.wakeSensitivity = before.wakeSensitivity;
  others.wakeCutoff = before.wakeCutoff;
  others.wakeInterrupts = before.wakeInterrupts;
  others.earlyAnswer = before.earlyAnswer;
  others.reportExchanges = before.reportExchanges;
  others.listenAfterAgent = before.listenAfterAgent;
  others.look = before.look;
  const std::string saved = serialize(before, true);
  return saved == serialize(others, true) && saved != serialize(after, true);
}
ConfigStore::ConfigStore(std::string directory)
    : directory_(std::move(directory)) {}
void ConfigStore::replace(Config next) {
  config_ = std::move(next);
  assistantApp_ = namesApp(config_.assistant) ? config_.assistant.substr(kAssistantAppPrefix.size()) : std::string();
}
bool ConfigStore::load() {
  if (!posix::ensurePrivateDirectory(directory_)) return false;
  const std::string path = directory_ + "/voice.json";
  struct stat st {};
  if (::lstat(path.c_str(), &st) != 0) return errno == ENOENT;
  if (!S_ISREG(st.st_mode) || st.st_uid != ::geteuid() || (st.st_mode & 0077))
    return false;
  std::string json;
  Config next;
  if (!posix::readText(path, json, 8192) || applyConfig(json, next))
    return false;
  if (next.assistant == kHomeAssistant && switchedOff(json)) next.assistant = kAssistantOff;
  replace(std::move(next));
  return true;
}
bool ConfigStore::update(std::string_view json, Rejection& rejection) {
  Config next = config_;
  if (const char* field = applyConfig(json, next)) {
    rejection.field = field;
    rejection.message = *field == '\0' ? "expected an object"
                        : std::string_view(field) == "url"
                            ? "address only, no path"
                            : "invalid value";
    return false;
  }
  if (!config_.token.empty() &&
      !api::present(api::memberValue(api::JsonReader(json), "token")) &&
      !next.token.empty()) {
    WebSocket::Endpoint before, after;
    if (!parseOrigin(config_.url, before) || !parseOrigin(next.url, after) ||
        before.host != after.host || before.port != after.port ||
        before.tls != after.tls) {
      rejection.field = "token";
      rejection.message = "new address needs the token";
      return false;
    }
  }
  if (!posix::ensurePrivateDirectory(directory_) ||
      !posix::replaceText(directory_ + "/voice.json", serialize(next, true))) {
    rejection.stored = false;
    rejection.message = "could not save";
    return false;
  }
  replace(std::move(next));
  return true;
}
std::string ConfigStore::publicJson() const {
  return serialize(config_, false);
}
bool ConfigStore::erase() {
  if (!posix::ensurePrivateDirectory(directory_)) return false;
  if (::unlink((directory_ + "/voice.json").c_str()) != 0 && errno != ENOENT)
    return false;
  replace({});
  return posix::fsyncDirectory(directory_);
}
}  // namespace awtrix::tc002::voice
