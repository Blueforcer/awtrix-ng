#include "../../support.h"
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "platform/tc002/voice/AssistSession.h"
#include "platform/tc002/voice/StreamClock.h"
using namespace awtrix::tc002;
using namespace awtrix::tc002::voice;
constexpr auto check = awtrix::test::require;
struct Rig {
  std::vector<std::pair<std::string, bool>> sent;
  std::vector<StreamControl> controls;
  bool disconnected = false;
  std::string tts;
  // The answers the session asked to play; an early one is declined unless takesEarly. stops counts
  // the times it stopped the speaker.
  std::vector<AssistSession::Answer> spoken;
  bool takesEarly = true;
  int stops = 0;
  // The tones the session played in place of an answer; with chimes off the tone cannot play.
  int tones = 0;
  bool chimes = true;
  // What the clock connects with besides the address, the token, the pipeline and the device.
  Config settings;
  AssistSession session{{[&](std::string s, bool b) {
                           sent.emplace_back(s, b);
                           return true;
                         },
                         [&] { disconnected = true; },
                         [&](StreamControl c) {
                           controls.push_back(c);
                           return true;
                         },
                         [&](const AssistSession::Answer& a) {
                           if (a.early && !takesEarly) return false;
                           tts = a.target;
                           spoken.push_back(a);
                           return true;
                         },
                         [&] { ++stops; },
                         [&] {
                           if (!chimes) return false;
                           ++tones;
                           return true;
                         }}};
  explicit Rig(std::string device = "", Config with = {}) : settings(std::move(with)) {
    connect(0, device);
    check(session.ready(), "pipeline validated");
    disconnected = false;
    stops = 0;
  }
  void connect(int64_t now, const std::string& device = "") {
    Config config = settings;
    config.url = "http://ha:8123";
    config.token = "secret";
    config.pipeline.clear();
    config.device = device;
    session.connecting(config, now);
    answer(now);
  }
  void answer(int64_t now) {
    session.receive({session.captureEpoch(), StreamEvent::Kind::Support, 0, 0, now, true, {}, {}}, now);
    session.text(R"({"type":"auth_required"})", now + 1);
    check(sent.back().first.find("secret") != std::string::npos,
          "authenticate on challenge");
    session.text(R"({"type":"auth_ok"})", now + 2);
    session.text(
        R"({"id":1,"type":"result","success":true,"result":{"preferred_pipeline":"p","pipelines":[{"id":"p","stt_engine":"stt","tts_engine":"tts"}]}})",
        now + 3);
  }
  void begin() { check(session.begin(100), "begin"); }
  void stt(bool acknowledge = true, int64_t now = 110) {
    session.text(
        R"({"id":2,"type":"event","event":{"type":"run-start","data":{"runner_data":{"stt_binary_handler_id":7}}}})",
        now);
    session.text(
        R"({"id":2,"type":"event","event":{"type":"stt-start","data":{}}})",
        now + 1);
    if (acknowledge)
      session.receive(
          {2, StreamEvent::Kind::Started, 0, 0, now + 2, false, {}, {}},
          now + 2);
  }
};
void assistantSetting() {
  char folder[] = "/tmp/voice-config-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  {
    ConfigStore store(folder);
    check(store.load() && store.get().assistant == "off" && store.assistantApp().empty(),
          "nothing answers on a fresh clock");
    check(store.publicJson().find("\"enabled\":false") != std::string::npos, "and enabled says so");
    ConfigStore::Rejection rejection;
    check(store.update(R"({"assistant":"app:Chat"})", rejection) && store.get().assistant == "app:Chat" &&
              store.assistantApp() == "Chat",
          "an app can answer");
    check(store.publicJson().find("\"assistant\":\"app:Chat\"") != std::string::npos, "the setting is public");
    for (const char* bad : {R"({"assistant":"app:"})", R"({"assistant":"app:a/b"})", R"({"assistant":"hass"})",
                            R"({"assistant":"app:next"})", R"({"assistant":1})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "assistant", std::string("refused: ") + bad);
    }
    Config off;
    Config chosen = store.get();
    chosen.wakeWord = !off.wakeWord;
    check(!onlyWakeChanged(off, chosen), "a change of the assistant is a change of the connection");
  }
  ConfigStore again(folder);
  check(again.load() && again.get().assistant == "app:Chat" && again.assistantApp() == "Chat",
        "the setting survives a restart");
  check(again.erase() && again.assistantApp().empty() && again.get().assistant == "off",
        "erasing the settings leaves no assistant");
  ::unlink((std::string(folder) + "/voice.json").c_str());
  ::rmdir(folder);
}
void wakeCutoffSetting() {
  char folder[] = "/tmp/voice-cutoff-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  {
    ConfigStore store(folder);
    ConfigStore::Rejection rejection;
    const auto shows = [&store](const std::string& text) {
      return store.publicJson().find("\"wakeCutoff\":" + text) != std::string::npos;
    };
    check(store.load() && !store.get().wakeCutoff && shows("null"), "no cutoff of its own on a fresh clock");
    check(store.update(R"({"wakeCutoff":0.6})", rejection) && store.get().wakeCutoff == 0.6 && shows("0.6"),
          "a cutoff is taken and shown");
    for (const char* edge : {R"({"wakeCutoff":0.3})", R"({"wakeCutoff":0.99})"}) {
      rejection = {};
      check(store.update(edge, rejection), std::string("the range ends are taken: ") + edge);
    }
    check(store.update(R"({"wakeCutoff":0.55})", rejection), "back to 0.55");
    for (const char* bad : {R"({"wakeCutoff":0.29})", R"({"wakeCutoff":0.995})", R"({"wakeCutoff":1})",
                            R"({"wakeCutoff":-0.5})", R"({"wakeCutoff":"0.6"})", R"({"wakeCutoff":true})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "wakeCutoff" && rejection.message == "invalid value" &&
                store.get().wakeCutoff == 0.55,
            std::string("refused: ") + bad);
    }
    check(store.update(R"({"wakeWord":true})", rejection) && store.get().wakeCutoff == 0.55,
          "a request without it keeps it");
    Config cutoff = store.get();
    cutoff.wakeCutoff = 0.7;
    check(onlyWakeChanged(store.get(), cutoff), "the cutoff is no connection setting");
  }
  {
    ConfigStore saved(folder);
    ConfigStore::Rejection rejection;
    check(saved.load() && saved.get().wakeCutoff == 0.55, "the cutoff survives a restart");
    check(saved.update(R"({"wakeCutoff":null})", rejection) && !saved.get().wakeCutoff &&
              saved.publicJson().find("\"wakeCutoff\":null") != std::string::npos,
          "null removes it");
  }
  ConfigStore cleared(folder);
  check(cleared.load() && !cleared.get().wakeCutoff, "and it stays removed after a restart");
  check(cleared.erase(), "erase");
  ::rmdir(folder);
}
// Whether the answer plays while it loads: on unless switched off, kept across a restart, and no
// reason to connect again.
void earlyAnswerSetting() {
  char folder[] = "/tmp/voice-early-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  const std::string path = std::string(folder) + "/voice.json";
  {
    ConfigStore store(folder);
    ConfigStore::Rejection rejection;
    check(store.load() && store.get().earlyAnswer &&
              store.publicJson().find(R"("earlyAnswer":true)") != std::string::npos,
          "a fresh clock plays the answer while it loads, and says so");
    check(store.update(R"({"earlyAnswer":false})", rejection) && !store.get().earlyAnswer &&
              store.publicJson().find(R"("earlyAnswer":false)") != std::string::npos,
          "switched off and shown");
    for (const char* bad : {R"({"earlyAnswer":"no"})", R"({"earlyAnswer":0})", R"({"earlyAnswer":null})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "earlyAnswer" && !store.get().earlyAnswer,
            std::string("refused: ") + bad);
    }
    check(store.update(R"({"wakeWord":true})", rejection) && !store.get().earlyAnswer, "a request without it keeps it");
    Config on = store.get();
    on.earlyAnswer = true;
    check(onlyWakeChanged(store.get(), on), "it is no connection setting");
  }
  {
    ConfigStore saved(folder);
    check(saved.load() && !saved.get().earlyAnswer, "it stays off after a restart");
  }
  std::ofstream(path, std::ios::trunc) << R"({"enabled":true,"url":"http://ha:8123","token":"t"})";
  ::chmod(path.c_str(), 0600);
  ConfigStore older(folder);
  check(older.load() && older.get().earlyAnswer, "a file from before the setting plays the answer while it loads");
  check(older.erase(), "erase");
  ::rmdir(folder);
}

// Whether the wake word stops Home Assistant's answer: on unless switched off, kept across a restart,
// and no reason to connect again.
void wakeInterruptsSetting() {
  char folder[] = "/tmp/voice-interrupts-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  const std::string path = std::string(folder) + "/voice.json";
  {
    ConfigStore store(folder);
    ConfigStore::Rejection rejection;
    check(store.load() && store.get().wakeInterrupts &&
              store.publicJson().find(R"("wakeInterrupts":true)") != std::string::npos,
          "on a fresh clock the wake word stops the answer, and the settings say so");
    check(store.update(R"({"wakeInterrupts":false})", rejection) && !store.get().wakeInterrupts &&
              store.publicJson().find(R"("wakeInterrupts":false)") != std::string::npos,
          "switched off and shown");
    for (const char* bad : {R"({"wakeInterrupts":"no"})", R"({"wakeInterrupts":0})", R"({"wakeInterrupts":null})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "wakeInterrupts" && !store.get().wakeInterrupts,
            std::string("refused: ") + bad);
    }
    check(store.update(R"({"wakeWord":true})", rejection) && !store.get().wakeInterrupts,
          "a request without it keeps it");
    Config on = store.get();
    on.wakeInterrupts = true;
    check(onlyWakeChanged(store.get(), on), "it is no connection setting");
  }
  {
    ConfigStore saved(folder);
    check(saved.load() && !saved.get().wakeInterrupts, "it stays off after a restart");
  }
  std::ofstream(path, std::ios::trunc) << R"({"enabled":true,"url":"http://ha:8123","token":"t"})";
  ::chmod(path.c_str(), 0600);
  ConfigStore older(folder);
  check(older.load() && older.get().wakeInterrupts, "a file from before the setting lets the wake word stop the answer");
  check(older.erase(), "erase");
  ::rmdir(folder);
}

// reportExchanges is off unless switched on, as anyone who reads the broker would see what someone
// asked; it is kept across a restart and needs no new connection.
void reportExchangesSetting() {
  char folder[] = "/tmp/voice-report-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  const std::string path = std::string(folder) + "/voice.json";
  {
    ConfigStore store(folder);
    ConfigStore::Rejection rejection;
    check(store.load() && !store.get().reportExchanges &&
              store.publicJson().find(R"("reportExchanges":false)") != std::string::npos,
          "a fresh clock reports nothing of what was asked, and says so");
    check(store.update(R"({"reportExchanges":true})", rejection) && store.get().reportExchanges &&
              store.publicJson().find(R"("reportExchanges":true)") != std::string::npos,
          "switched on and shown");
    for (const char* bad :
         {R"({"reportExchanges":"yes"})", R"({"reportExchanges":1})", R"({"reportExchanges":null})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "reportExchanges" && store.get().reportExchanges,
            std::string("refused: ") + bad);
    }
    check(store.update(R"({"wakeWord":true})", rejection) && store.get().reportExchanges,
          "a request without it keeps it");
    Config off = store.get();
    off.reportExchanges = false;
    check(onlyWakeChanged(store.get(), off), "it is no connection setting");
  }
  {
    ConfigStore saved(folder);
    ConfigStore::Rejection rejection;
    check(saved.load() && saved.get().reportExchanges, "it stays on after a restart");
    check(saved.update(R"({"reportExchanges":false})", rejection) && !saved.get().reportExchanges &&
              saved.publicJson().find(R"("reportExchanges":false)") != std::string::npos,
          "and switches off again");
  }
  {
    ConfigStore saved(folder);
    check(saved.load() && !saved.get().reportExchanges, "off stays off after a restart");
  }
  std::ofstream(path, std::ios::trunc) << R"({"enabled":true,"url":"http://ha:8123","token":"t"})";
  ::chmod(path.c_str(), 0600);
  ConfigStore older(folder);
  check(older.load() && !older.get().reportExchanges, "a file from before the setting reports nothing");
  check(older.erase(), "erase");
  ::rmdir(folder);
}

// listenAfterAgent is off unless switched on, as talk in the room would reach the agent; it is kept
// across a restart and needs no new connection.
void listenAfterAgentSetting() {
  char folder[] = "/tmp/voice-listen-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  const std::string path = std::string(folder) + "/voice.json";
  {
    ConfigStore store(folder);
    ConfigStore::Rejection rejection;
    check(store.load() && !store.get().listenAfterAgent &&
              store.publicJson().find(R"("listenAfterAgent":false)") != std::string::npos,
          "a fresh clock listens again only when an answer asks, and says so");
    check(store.update(R"({"listenAfterAgent":true})", rejection) && store.get().listenAfterAgent &&
              store.publicJson().find(R"("listenAfterAgent":true)") != std::string::npos,
          "switched on and shown");
    for (const char* bad :
         {R"({"listenAfterAgent":"yes"})", R"({"listenAfterAgent":1})", R"({"listenAfterAgent":null})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "listenAfterAgent" && store.get().listenAfterAgent,
            std::string("refused: ") + bad);
    }
    check(store.update(R"({"wakeWord":true})", rejection) && store.get().listenAfterAgent,
          "a request without it keeps it");
    Config off = store.get();
    off.listenAfterAgent = false;
    check(onlyWakeChanged(store.get(), off), "it is no connection setting");
  }
  {
    ConfigStore saved(folder);
    ConfigStore::Rejection rejection;
    check(saved.load() && saved.get().listenAfterAgent, "it stays on after a restart");
    check(saved.update(R"({"listenAfterAgent":false})", rejection) && !saved.get().listenAfterAgent &&
              saved.publicJson().find(R"("listenAfterAgent":false)") != std::string::npos,
          "and switches off again");
  }
  {
    ConfigStore saved(folder);
    check(saved.load() && !saved.get().listenAfterAgent, "off stays off after a restart");
  }
  std::ofstream(path, std::ios::trunc) << R"({"enabled":true,"url":"http://ha:8123","token":"t"})";
  ::chmod(path.c_str(), 0600);
  ConfigStore older(folder);
  check(older.load() && !older.get().listenAfterAgent,
        "a file from before the setting listens again only when an answer asks");
  check(older.erase(), "erase");
  ::rmdir(folder);
}

// The look of the overlay: the Home Assistant house by default, or the eyes.
void lookSetting() {
  char folder[] = "/tmp/voice-look-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  const std::string path = std::string(folder) + "/voice.json";
  {
    ConfigStore store(folder);
    ConfigStore::Rejection rejection;
    check(store.load() && store.get().look == Look::House &&
              store.publicJson().find(R"("look":"house")") != std::string::npos,
          "a fresh clock shows the Home Assistant house, and says so");
    check(store.update(R"({"look":"eyes"})", rejection) && store.get().look == Look::Eyes &&
              store.publicJson().find(R"("look":"eyes")") != std::string::npos,
          "the eyes are chosen and shown");
    for (const char* bad : {R"({"look":"blue"})", R"({"look":"House"})", R"({"look":""})", R"({"look":5})",
                            R"({"look":true})", R"({"look":null})", R"({"look":["eyes"]})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "look" && store.get().look == Look::Eyes,
            std::string("refused: ") + bad);
    }
    check(store.update(R"({"wakeWord":true})", rejection) && store.get().look == Look::Eyes,
          "a request without it keeps it");
    Config house = store.get();
    house.look = Look::House;
    check(onlyWakeChanged(store.get(), house), "it is no connection setting");
  }
  {
    ConfigStore saved(folder);
    ConfigStore::Rejection rejection;
    check(saved.load() && saved.get().look == Look::Eyes, "the eyes stay after a restart");
    check(saved.update(R"({"look":"house"})", rejection) && saved.get().look == Look::House &&
              saved.publicJson().find(R"("look":"house")") != std::string::npos,
          "and the house comes back");
  }
  {
    ConfigStore saved(folder);
    check(saved.load() && saved.get().look == Look::House, "the house stays after a restart too");
  }
  std::ofstream(path, std::ios::trunc) << R"({"enabled":true,"url":"http://ha:8123","token":"t"})";
  ::chmod(path.c_str(), 0600);
  ConfigStore older(folder);
  check(older.load() && older.get().look == Look::House, "a file from before the setting shows the house");
  check(older.erase(), "erase");
  ::rmdir(folder);
}

void savedFilesKeepTheirMeaning() {
  struct Shape {
    const char* file;
    const char* assistant;
  };
  const Shape shapes[] = {
      {R"({"enabled":false})", "off"},
      {R"({"enabled":true,"url":"http://ha:8123","token":"t"})", "ha"},
      {R"({"enabled":false,"assistant":"ha","url":"http://ha:8123","token":"t"})", "off"},
      {R"({"enabled":true,"assistant":"ha","url":"http://ha:8123","token":"t"})", "ha"},
      {R"({"enabled":false,"assistant":"app:Chat"})", "app:Chat"},
      {R"({"enabled":true,"assistant":"app:Chat"})", "app:Chat"},
      {R"({"assistant":"ha"})", "ha"},
      {R"({"assistant":"off"})", "off"},
      {R"({"url":"http://ha:8123"})", "off"},
  };
  char folder[] = "/tmp/voice-config-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  const std::string path = std::string(folder) + "/voice.json";
  for (const Shape& shape : shapes) {
    std::ofstream(path, std::ios::trunc) << shape.file;
    ::chmod(path.c_str(), 0600);
    ConfigStore store(folder);
    check(store.load() && store.get().assistant == shape.assistant, std::string("loaded: ") + shape.file);
  }
  std::ofstream(path, std::ios::trunc) << R"({"enabled":false,"assistant":"ha","url":"http://ha:8123","token":"t"})";
  ConfigStore store(folder);
  ConfigStore::Rejection rejection;
  check(store.load() && store.get().url == "http://ha:8123" && store.get().token == "t",
        "an assistant switched off keeps its address and token");
  check(store.update(R"({"pipeline":"p"})", rejection), "saving rewrites the file");
  std::string saved;
  std::getline(std::ifstream(path), saved);
  check(saved.find("enabled") == std::string::npos && saved.find("\"assistant\":\"off\"") != std::string::npos,
        "one stored field only: " + saved);
  ConfigStore again(folder);
  check(again.load() && again.get().assistant == "off", "and it reads back the same");
  ::unlink(path.c_str());
  ::rmdir(folder);
}
void enabledFollowsTheAssistant() {
  char folder[] = "/tmp/voice-config-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  ConfigStore store(folder);
  ConfigStore::Rejection rejection;
  const auto write = [&](const char* json) {
    rejection = {};
    return store.update(json, rejection);
  };
  const auto reads = [&](bool enabled) {
    return store.publicJson().find(enabled ? "\"enabled\":true" : "\"enabled\":false") != std::string::npos;
  };
  check(store.load() && write(R"({"url":"http://ha:8123","token":"t"})") && store.get().assistant == "off" && reads(false),
        "an address and a token switch nothing on");
  check(write(R"({"enabled":true})") && store.get().assistant == "ha" && reads(true), "enabled true picks Home Assistant");
  check(write(R"({"enabled":false})") && store.get().assistant == "off" && reads(false), "enabled false picks off");
  check(store.get().url == "http://ha:8123" && store.get().token == "t", "off keeps address and token");
  check(write(R"({"assistant":"app:Chat"})") && reads(false), "with an app as the target enabled reads false");
  check(write(R"({"enabled":true})") && store.get().assistant == "ha" && store.assistantApp().empty(),
        "enabled true replaces the app");
  check(write(R"({"assistant":"app:Chat"})") && write(R"({"enabled":false})") && store.get().assistant == "off",
        "enabled false replaces the app");
  check(write(R"({"enabled":true,"assistant":"off"})") && store.get().assistant == "off", "assistant wins over true");
  check(write(R"({"enabled":false,"assistant":"ha"})") && store.get().assistant == "ha", "assistant wins over false");
  check(write(R"({"enabled":false,"assistant":"app:Chat"})") && store.get().assistant == "app:Chat",
        "assistant wins for an app");
  check(!write(R"({"enabled":"yes"})") && rejection.field == "enabled", "enabled is true or false");
  check(write(R"({"assistant":"ha","clearToken":true})") && store.get().assistant == "ha" && store.get().token.empty(),
        "removing the token changes no target");
  check(write(R"({"enabled":true})") && store.get().assistant == "ha", "the target needs no token");
  check(write(R"({"assistant":"off"})") && store.get().assistant == "off", "off is a valid target");
  ::unlink((std::string(folder) + "/voice.json").c_str());
  ::rmdir(folder);
}
void aBlockingReasonOutlivesTheRetry() {
  const Config config{false, "http://ha:8123", "secret", "", ""};
  {
    Rig r;
    r.session.lost(5);
    check(r.session.error() == "connectionLost" && r.session.lastError().empty(), "a lost idle connection blocks");
    r.session.connecting(config, 6);
    check(r.session.state() == AssistSession::State::Connecting && r.session.error() == "connectionLost",
          "the reason stays while the clock tries again");
    r.answer(7);
    check(r.session.ready() && r.session.error().empty(), "and goes once it is connected");
  }
  {
    Rig r;
    r.session.connecting(config, 10);
    r.session.text(R"({"type":"auth_invalid"})", 11);
    check(r.session.state() == AssistSession::State::Error && r.session.error() == "tokenRejected", "a refused token");
    r.session.connecting(config, 10011);
    check(r.session.error() == "tokenRejected", "stays named between two tries");
    r.session.cancel();
    check(r.session.error().empty(), "a new setting starts clean");
  }
  {
    Rig r;
    r.session.connecting(config, 1000);
    r.session.tick(11000);
    check(r.session.error() == "connectionLost" && r.session.lastError().empty(),
          "no answer while connecting is no connection, not a slow request");
  }
}
void aFailedRequestLeavesTheClockReady() {
  {
    Rig r;
    r.begin();
    r.stt();
    r.session.receive({2, StreamEvent::Kind::Audio, 24, 0, 120, false, std::vector<int16_t>(24), {}}, 120);
    check(r.session.state() == AssistSession::State::Error && r.session.error().empty() &&
              r.session.lastError() == "microphoneFailed",
          "a request that fails names itself without blocking the assistant");
    r.connect(200);
    check(r.session.ready() && r.session.error().empty() && r.session.lastError() == "microphoneFailed",
          "connected again, the reason of the last try stays");
    check(r.session.begin(300) && r.session.lastError().empty(), "until the next request");
  }
  {
    Rig r;
    r.begin();
    r.session.tick(5100);
    check(r.session.lastError() == "timeout" && r.session.error().empty(), "a slow request is a timeout");
    r.connect(5200);
    r.session.tick(305099);
    check(r.session.lastError() == "timeout", "the reason stays for five minutes");
    r.session.tick(305100);
    check(r.session.lastError().empty(), "and then goes");
  }
  {
    Rig r;
    r.begin();
    r.stt();
    r.session.text(R"({"id":2,"type":"event","event":{"type":"error","data":{"code":"stt-no-text-recognized"}}})", 120);
    check(r.session.lastError() == "nothingUnderstood", "nothing understood is the last try's reason");
    r.session.cancel();
    check(r.session.lastError().empty(), "a new setting forgets it");
  }
}
std::string runEvent(int id, const std::string& type, const std::string& data = "{}") {
  return "{\"id\":" + std::to_string(id) + R"(,"type":"event","event":{"type":")" + type + R"(","data":)" + data +
         "}}";
}
// Plays run id up to the end of the spoken answer said (left out when empty), which asks back when
// asks is set. locally is processed_locally: 1 Home Assistant, 0 the agent, -1 left out.
void answer(Rig& r, int id, int64_t at, bool asks, int locally = -1, const std::string& said = "") {
  r.session.text(runEvent(id, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), at);
  r.session.text(runEvent(id, "stt-start"), at + 1);
  r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Started, 0, 0, at + 2, false, {}, {}}, at + 2);
  r.session.text(runEvent(id, "stt-vad-start"), at + 3);
  r.session.endInput(at + 4);
  r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Ended, 0, 0, at + 5, false, {}, {}}, at + 5);
  r.session.text(runEvent(id, "stt-end", R"({"stt_output":{"text":"What time is it?"}})"), at + 6);
  std::string intent = R"({"intent_output":{"conversation_id":"c1",)";
  if (!said.empty()) intent += R"("response":{"speech":{"plain":{"speech":")" + said + R"("}}},)";
  intent += std::string(R"("continue_conversation":)") + (asks ? "true" : "false") + "}";
  if (locally >= 0) intent += std::string(R"(,"processed_locally":)") + (locally ? "true" : "false");
  r.session.text(runEvent(id, "intent-end", intent + "}"), at + 7);
  r.session.text(runEvent(id, "tts-end", R"({"tts_output":{"url":"/api/tts_proxy/answer.wav"}})"), at + 8);
  r.session.text(runEvent(id, "run-end"), at + 9);
  r.session.playbackDone(true, at + 10);
}

void asksBackAndListensAgain() {
  Rig r;
  r.begin();
  answer(r, 2, 110, false);
  check(r.session.ready(), "an answer without a question ends the request");
  check(r.session.begin(200), "the next request");
  check(r.sent.back().first.find("conversation_id") == std::string::npos, "starts a new conversation");
  answer(r, 3, 210, true);
  const std::string next = r.sent.back().first;
  check(r.session.state() == AssistSession::State::Starting && !r.disconnected && !r.sent.back().second,
        "an answer that asks back starts the next recording at once");
  check(next.find(R"("id":4)") != std::string::npos && next.find(R"("start_stage":"stt")") != std::string::npos &&
            next.find(R"("conversation_id":"c1")") != std::string::npos,
        "in the same conversation, without the wake word: " + next);
  r.session.text(runEvent(4, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), 300);
  r.session.text(runEvent(4, "stt-start"), 301);
  const int epoch = r.session.captureEpoch();
  r.session.receive({epoch, StreamEvent::Kind::Started, 0, 0, 302, false, {}, {}}, 302);
  check(r.session.state() == AssistSession::State::Listening, "the clock listens for the reply");
  r.session.tick(302 + 4999);
  check(r.session.state() == AssistSession::State::Listening &&
            r.controls.back().operation != StreamControl::Stop,
        "for five seconds of silence");
  r.session.tick(302 + 5000);
  check(r.controls.back().operation == StreamControl::Stop, "then it stops recording");
  r.session.receive({epoch, StreamEvent::Kind::Ended, 0, 0, 5310, false, {}, {}}, 5310);
  check(r.sent.back().second && r.sent.back().first == std::string(1, 7), "Home Assistant gets the end of the audio");
  r.session.text(runEvent(4, "error", R"({"code":"stt-no-text-recognized"})"), 5320);
  check(r.session.ready() && r.session.error().empty() && r.session.lastError().empty() && !r.disconnected,
        "no reply ends the conversation without a complaint, and the connection stays");
  r.session.text(runEvent(4, "run-end"), 5321);
  check(r.session.ready(), "the end of that run changes nothing");
}

void aReplyIsARequest() {
  Rig r;
  r.begin();
  answer(r, 2, 110, true);
  r.session.text(runEvent(3, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), 200);
  r.session.text(runEvent(3, "stt-start"), 201);
  r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Started, 0, 0, 202, false, {}, {}}, 202);
  r.session.text(runEvent(3, "stt-vad-start"), 3000);
  r.session.tick(202 + 5000);
  check(r.session.state() == AssistSession::State::Listening, "who started to speak is not cut off");
  r.session.text(runEvent(3, "error", R"({"code":"stt-no-text-recognized"})"), 5300);
  check(r.session.lastError() == "nothingUnderstood", "words Home Assistant could not read are reported as before");
  r.connect(5400);
  check(r.session.begin(5500), "a new request");
  r.session.text(runEvent(2, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), 5510);
  r.session.text(runEvent(2, "stt-start"), 5511);
  r.session.text(runEvent(2, "error", R"({"code":"stt-no-text-recognized"})"), 5520);
  check(r.session.lastError() == "nothingUnderstood", "and after the wake word, silence is still worth a word");
}

void asksBackAtMostTenTimes() {
  Rig r;
  r.begin();
  int64_t at = 110;
  answer(r, 2, at, true);
  for (int id = 3; id <= 12; ++id) {
    check(r.session.state() == AssistSession::State::Starting, "follow-up " + std::to_string(id - 2));
    at += 100;
    answer(r, id, at, true);
  }
  check(r.session.ready() && r.sent.back().first.find(R"("id":13)") == std::string::npos,
        "after ten in a row the clock waits for the wake word again");
}

void anAgentQuestionKeepsTheConversation() {
  Rig r;
  r.begin();
  answer(r, 2, 110, false, 0, "Which light? Two are on.");
  const std::string next = r.sent.back().first;
  check(r.session.state() == AssistSession::State::Starting &&
            next.find(R"("conversation_id":"c1")") != std::string::npos,
        "an answer of the conversation agent that asks in the middle listens again in the same conversation");
  answer(r, 3, 210, false, 0, "It is ten o'clock.");
  check(r.session.ready(), "an answer of the agent that asks nothing ends the conversation");
  check(r.session.begin(300), "the next request");
  answer(r, 4, 310, false, 0);
  check(r.session.ready(), "and so does an answer of the agent without words");
  check(r.session.begin(400), "another request");
  answer(r, 5, 410, false, 1, "The light is off.");
  check(r.session.ready(), "a command Home Assistant handled itself ends the conversation");
  check(r.session.begin(500), "one more request");
  answer(r, 6, 510, true, 1);
  check(r.session.state() == AssistSession::State::Starting, "a question back is answered whoever asks it");
}

// A sentence trigger of Home Assistant answers by itself: it may ask back in the middle, or pass on
// what the agent asks. A question mark is enough to listen again, as for the agent.
void aLocalAnswerWithAQuestionListensAgain() {
  Rig r;
  r.begin();
  answer(r, 2, 110, false, 1, "How long should it run? Say ten minutes, for example.");
  const std::string next = r.sent.back().first;
  check(r.session.state() == AssistSession::State::Starting &&
            next.find(R"("conversation_id":"c1")") != std::string::npos,
        "an answer Home Assistant handled itself listens again when it asks something: " + next);
  answer(r, 3, 210, false, 1, "Shall I set a timer for you?");
  check(r.session.state() == AssistSession::State::Starting, "also when it passes on the agent's question");
  answer(r, 4, 310, false, 1, "The timer is running.");
  check(r.session.ready(), "an answer Home Assistant handled itself without a question ends the conversation");
}

void asksHomeAssistantToCleanTheAudio() {
  Rig r;
  r.begin();
  const std::string run = r.sent.back().first;
  check(run.find(R"("type":"assist_pipeline/run")") != std::string::npos &&
            run.find(R"("noise_suppression_level":2)") != std::string::npos &&
            run.find(R"("auto_gain_dbfs":31)") != std::string::npos,
        "the run asks Home Assistant to suppress noise and to level the voice: " + run);
  answer(r, 2, 110, true);
  const std::string next = r.sent.back().first;
  check(next.find(R"("noise_suppression_level":2)") != std::string::npos &&
            next.find(R"("auto_gain_dbfs":31)") != std::string::npos,
        "and so does every recording after it: " + next);
}

void sendsWhatTheHubHeldBack() {
  Rig r;
  r.begin();
  r.stt();
  const std::vector<int16_t> pcm(24, 5);
  StreamEvent held{2, StreamEvent::Kind::Audio, 0, 0, 0, false, pcm, {}};
  held.fromHistory = true;
  r.session.receive(held, 5000);
  check(r.session.state() == AssistSession::State::Listening && r.sent.back().second &&
            r.sent.back().first.size() == 49,
        "audio the hub replays from before the start goes to HA, though its capture time is gone");
  r.session.receive({2, StreamEvent::Kind::Audio, 24, 0, 0, false, pcm, {}}, 5001);
  check(r.session.lastError() == "audioTooSlow", "live audio still has to be fresh");
}

// A run of the conversation agent up to its first words: Home Assistant heard the question end at
// at + 4. stream says whether run-start offers the answer while it is spoken.
void agentAnswerBegins(Rig& r, int id, int64_t at, bool stream = true) {
  std::string start = R"({"runner_data":{"stt_binary_handler_id":7})";
  if (stream)
    start += R"(,"tts_output":{"token":"t.mp3","url":"/api/tts_proxy/t.mp3","mime_type":"audio/mpeg",)"
             R"("stream_response":true})";
  r.session.text(runEvent(id, "run-start", start + "}"), at);
  r.session.text(runEvent(id, "stt-start"), at + 1);
  const int epoch = r.session.captureEpoch();
  r.session.receive({epoch, StreamEvent::Kind::Started, 0, 0, at + 2, false, {}, {}}, at + 2);
  r.session.text(runEvent(id, "stt-vad-start"), at + 3);
  r.session.text(runEvent(id, "stt-vad-end"), at + 4);
  r.session.text(runEvent(id, "stt-end", R"({"stt_output":{"text":"What will the weather be tomorrow?"}})"), at + 10);
  r.session.receive({epoch, StreamEvent::Kind::Ended, 0, 0, at + 11, false, {}, {}}, at + 11);
  r.session.text(runEvent(id, "intent-start"), at + 12);
  r.session.text(runEvent(id, "intent-progress", R"({"chat_log_delta":{"role":"assistant"}})"), at + 13);
  r.session.text(runEvent(id, "intent-progress", R"({"chat_log_delta":{"content":"Tomorrow it will be"}})"), at + 14);
}
const std::string kStreaming = R"({"tts_start_streaming":true})";
const std::string kAgentSaid =
    R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":"Tomorrow it will be )"
    R"(sunny. Anything else?"}}},"continue_conversation":false},"processed_locally":false})";
const std::string kSameAnswer =
    R"({"tts_output":{"media_id":"m","token":"t.mp3","url":"/api/tts_proxy/t.mp3","mime_type":"audio/mpeg"}})";

// Home Assistant begins to speak the agent's answer while the agent still writes it: the answer plays
// from there on, and tts-end only confirms it.
void anEarlyAnswerPlaysOnce() {
  Rig r;
  r.begin();
  agentAnswerBegins(r, 2, 110);
  check(r.session.questionEndedAt() == 114, "the question ended where Home Assistant heard its end");
  check(r.spoken.empty() && r.session.state() == AssistSession::State::Processing && !r.session.answering() &&
            r.session.shownState() == AssistSession::State::Processing,
        "the agent's first words start nothing");
  r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
  check(r.spoken.size() == 1 && r.spoken[0].early && r.spoken[0].target == "/api/tts_proxy/t.mp3" &&
            r.spoken[0].mime == "audio/mpeg",
        "the answer plays from where Home Assistant begins to speak it");
  check(r.session.state() == AssistSession::State::Processing && r.session.answering(),
        "while Home Assistant still processes");
  check(r.session.shownState() == AssistSession::State::Speaking,
        "and the clock reports that it speaks, in its API and over MQTT");
  r.session.text(runEvent(2, "intent-progress", kStreaming), 201);
  check(r.spoken.size() == 1, "once");
  r.session.tick(120 + 30000);
  check(r.session.answering() && r.session.lastError().empty(), "the time for an answer does not cut it off");
  r.session.text(runEvent(2, "intent-end", kAgentSaid), 30200);
  r.session.text(runEvent(2, "tts-start"), 30201);
  r.session.text(runEvent(2, "tts-end", kSameAnswer), 30202);
  check(r.spoken.size() == 1 && r.stops == 0 && r.session.state() == AssistSession::State::Speaking,
        "tts-end names the answer that plays: it plays on and is not loaded again");
  r.session.text(runEvent(2, "run-end"), 30203);
  check(r.session.state() == AssistSession::State::Speaking, "it plays to its end");
  r.session.playbackDone(true, 30300);
  check(r.session.state() == AssistSession::State::Starting &&
            r.sent.back().first.find(R"("conversation_id":"c1")") != std::string::npos,
        "an answer with a question in it still listens again");
  check(r.session.questionEndedAt() == -1, "a new question has not ended yet");
}

void anEarlyAnswerMayEndFirst() {
  Rig r;
  r.begin();
  agentAnswerBegins(r, 2, 110);
  r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
  r.session.playbackDone(true, 5000);
  check(r.session.state() == AssistSession::State::Processing && r.session.lastError().empty(),
        "a short answer may be over before Home Assistant is done");
  r.session.text(runEvent(2, "intent-end",
                          R"({"intent_output":{"conversation_id":"c1"},"processed_locally":false})"),
                 5100);
  r.session.text(runEvent(2, "tts-end", kSameAnswer), 5101);
  check(r.spoken.size() == 1 && r.session.state() == AssistSession::State::Speaking, "tts-end plays nothing again");
  r.session.text(runEvent(2, "run-end"), 5102);
  check(r.session.ready(), "and the end of the run ends the request");
}

void anEarlyAnswerOnlyWhenItCan() {
  {
    Rig r;
    r.takesEarly = false;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    check(r.spoken.empty() && r.session.state() == AssistSession::State::Processing && !r.session.answering() &&
              r.session.lastError().empty(),
          "a clock that declines it waits, without an error");
    r.session.tick(120 + 30000 - 1);
    r.session.text(runEvent(2, "intent-end", kAgentSaid), 30000);
    r.session.text(runEvent(2, "tts-end", kSameAnswer), 30001);
    check(r.spoken.size() == 1 && !r.spoken[0].early && r.spoken[0].mime == "audio/mpeg" &&
              r.session.state() == AssistSession::State::Speaking,
          "and plays the answer with tts-end, as before");
  }
  {
    Rig r;
    r.takesEarly = false;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    r.session.tick(120 + 30000);
    check(r.session.lastError() == "timeout", "declined, the time for an answer counts as before");
  }
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110, false);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    check(r.spoken.empty(), "an answer Home Assistant does not stream does not start early");
  }
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    r.session.text(runEvent(2, "intent-end", kAgentSaid), 300);
    r.session.text(runEvent(2, "tts-end", R"({"tts_output":{"url":"/api/tts_proxy/other.mp3"}})"), 301);
    check(r.stops == 1 && r.spoken.size() == 2 && r.spoken[1].target == "/api/tts_proxy/other.mp3" &&
              !r.spoken[1].early && r.spoken[1].mime.empty() && r.session.state() == AssistSession::State::Speaking,
          "another answer at tts-end replaces the one that began");
  }
}

void anEarlyAnswerStopsLikeAnyOther() {
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    r.session.playbackDone(false, 300);
    check(r.session.lastError() == "playbackFailed" && !r.session.answering() && r.stops == 1,
          "an answer that cannot play ends the request and stops the speaker");
    r.session.text(runEvent(2, "tts-end", kSameAnswer), 301);
    check(r.spoken.size() == 1, "and nothing of that run plays any more");
  }
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    r.session.cancel();
    check(r.stops == 1 && !r.session.answering(), "stopping the assistant stops the answer and its download");
  }
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    r.session.text(runEvent(2, "error", R"({"code":"tts-failed"})"), 300);
    check(r.stops == 1 && r.session.lastError() == "haError", "an error of Home Assistant stops it too");
  }
  {
    Rig r;
    r.begin();
    answer(r, 2, 110, false);
    check(r.session.questionEndedAt() == 114, "a recording the clock ends ends the question");
  }
}

// The knob's short press: it ends the question while the clock listens, and stops the answer while
// Home Assistant thinks or speaks, without a complaint and without dropping the connection.
void aPressStopsTheAnswer() {
  const std::string unsubscribe = R"({"id":3,"type":"unsubscribe_events","subscription":2})";
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.press(300);
    check(r.session.ready() && r.session.error().empty() && r.session.lastError().empty() && !r.disconnected,
          "a press while Home Assistant thinks ends the request without a complaint, and the connection stays");
    check(r.sent.back().first == unsubscribe && !r.sent.back().second,
          "Home Assistant is told to end the run: " + r.sent.back().first);
    check(r.stops == 1 && r.session.shownState() == AssistSession::State::Ready,
          "nothing may play any more, and the clock reports it is idle");
    r.session.text(runEvent(2, "intent-progress", kStreaming), 301);
    r.session.text(runEvent(2, "intent-end", kAgentSaid), 302);
    r.session.text(runEvent(2, "tts-end", kSameAnswer), 303);
    r.session.text(runEvent(2, "run-end"), 304);
    r.session.text(R"({"id":3,"type":"result","success":true,"result":null})", 305);
    check(r.spoken.empty() && r.session.ready() && r.session.lastError().empty(),
          "whatever Home Assistant still sends for that run plays nothing");
    check(r.session.begin(400) && r.sent.back().first.find(R"("id":4)") != std::string::npos &&
              r.sent.back().first.find("conversation_id") == std::string::npos,
          "the next request starts a new conversation: " + r.sent.back().first);
  }
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    check(r.session.answering(), "the answer plays while Home Assistant still processes");
    r.session.press(300);
    check(r.session.ready() && !r.session.answering() && r.stops == 1 && r.sent.back().first == unsubscribe,
          "a press while the answer plays early stops it");
  }
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-end", kAgentSaid), 200);
    r.session.text(runEvent(2, "tts-end", kSameAnswer), 201);
    check(r.session.state() == AssistSession::State::Speaking, "the answer plays");
    r.session.press(300);
    check(r.session.ready() && r.stops == 1 && r.sent.back().first == unsubscribe && !r.disconnected,
          "a press after tts-end stops it too");
    r.session.playbackDone(true, 301);
    check(r.session.ready() && r.sent.back().first == unsubscribe,
          "and the clock does not listen again, though the answer asked something");
  }
  {
    Rig r;
    r.begin();
    r.stt();
    const auto sent = r.sent.size();
    r.session.press(150);
    check(r.session.state() == AssistSession::State::Processing &&
              r.controls.back().operation == StreamControl::Stop && r.sent.size() == sent,
          "a press while the clock listens ends the question, as before");
    r.session.press(160);
    check(r.session.ready() && r.sent.back().first == unsubscribe, "a second press stops the request");
    r.session.receive({2, StreamEvent::Kind::Ended, 0, 0, 170, false, {}, {}}, 170);
    check(r.session.ready() && r.sent.back().first == unsubscribe, "and the end of the recording goes nowhere");
  }
  {
    Rig r;
    r.session.press(100);
    check(r.session.ready() && r.sent.size() == 2 && !r.disconnected, "a press with nothing to stop does nothing");
    check(!r.session.stop(), "and there is nothing to stop");
  }
}

// The wake word stops the answer and asks anew, in the same conversation. When only the word was
// said, the new request ends quietly, as a question back does.
void aStoppedAnswerResumesTheConversation() {
  {
    Rig r;
    r.begin();
    r.session.text(runEvent(2, "run-start", R"({"conversation_id":"c7","runner_data":{"stt_binary_handler_id":7}})"),
                   110);
    r.session.text(runEvent(2, "stt-start"), 111);
    r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Started, 0, 0, 112, false, {}, {}}, 112);
    check(!r.session.stop(), "while the clock listens there is no answer to stop");
    r.session.endInput(120);
    check(r.session.stop() && r.session.ready(), "the answer stops while Home Assistant thinks");
    check(r.session.begin(200, true), "a new request");
    const std::string run = r.sent.back().first;
    check(run.find(R"("id":4)") != std::string::npos && run.find(R"("conversation_id":"c7")") != std::string::npos,
          "continues the conversation Home Assistant named at the start: " + run);
    r.session.text(runEvent(4, "run-start", R"({"conversation_id":"c7","runner_data":{"stt_binary_handler_id":7}})"),
                   210);
    r.session.text(runEvent(4, "stt-start"), 211);
    const int epoch = r.session.captureEpoch();
    r.session.receive({epoch, StreamEvent::Kind::Started, 0, 0, 212, false, {}, {}}, 212);
    r.session.tick(212 + 4999);
    check(r.session.state() == AssistSession::State::Listening, "it listens for five seconds of silence");
    r.session.tick(212 + 5000);
    r.session.receive({epoch, StreamEvent::Kind::Ended, 0, 0, 5220, false, {}, {}}, 5220);
    check(r.sent.back().second && r.sent.back().first == std::string(1, 7),
          "then Home Assistant gets the end of the audio");
    r.session.text(runEvent(4, "error", R"({"code":"stt-no-text-recognized"})"), 5230);
    check(r.session.ready() && r.session.error().empty() && r.session.lastError().empty() && !r.disconnected,
          "the wake word alone ends without a complaint");
    check(r.session.begin(5300) && r.sent.back().first.find("conversation_id") == std::string::npos,
          "the next request starts a new conversation");
  }
  {
    Rig r;
    r.begin();
    answer(r, 2, 110, true);
    agentAnswerBegins(r, 3, 200);
    r.session.text(runEvent(3, "intent-progress", kStreaming), 300);
    check(r.session.stop() && r.session.begin(400, true) &&
              r.sent.back().first.find(R"("conversation_id":"c1")") != std::string::npos,
          "an answer to a question back keeps the conversation the clock already knows: " + r.sent.back().first);
  }
  {
    Rig r;
    r.begin();
    agentAnswerBegins(r, 2, 110);
    check(r.session.stop() && r.session.begin(200, true) &&
              r.sent.back().first.find("conversation_id") == std::string::npos,
          "without a conversation named by Home Assistant the new request starts one");
  }
}

// Each answer completes an exchange with what Home Assistant heard. The count tells a new exchange
// from the last one, also when both read the same.
void anAnswerCompletesTheExchange() {
  Rig r;
  check(r.session.exchange().count == 0, "nothing was asked on a fresh clock");
  r.begin();
  answer(r, 2, 110, false, 0, R"(It is called \"Felix\".)");
  {
    const AssistSession::Exchange& e = r.session.exchange();
    check(e.count == 1 && e.question == "What time is it?" && e.answer == "It is called \"Felix\"." &&
              e.conversation == "c1" && !e.local,
          "the question, the answer as text, the conversation, and that the agent answered");
  }
  check(r.session.begin(200), "the next request");
  answer(r, 3, 210, false, 1, R"(It is called \"Felix\".)");
  check(r.session.exchange().count == 2 && r.session.exchange().local,
        "the same exchange again counts again, and Home Assistant answered it by itself");
  check(r.session.begin(300), "a request that is stopped");
  r.session.text(runEvent(4, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), 310);
  r.session.text(runEvent(4, "stt-start"), 311);
  r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Started, 0, 0, 312, false, {}, {}}, 312);
  r.session.text(runEvent(4, "stt-end", R"({"stt_output":{"text":"Turn on the light"}})"), 313);
  check(r.session.stop(), "stopped while Home Assistant thinks");
  r.session.text(runEvent(4, "intent-end", R"({"intent_output":{"conversation_id":"c1"}})"), 314);
  check(r.session.exchange().count == 2, "what Home Assistant still answers for it is no exchange");
  check(r.session.begin(400), "the next request");
  r.session.text(runEvent(6, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), 410);
  r.session.text(runEvent(6, "stt-start"), 411);
  r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Started, 0, 0, 412, false, {}, {}}, 412);
  r.session.text(runEvent(6, "intent-end", R"({"intent_output":{"conversation_id":"c2"}})"), 413);
  check(r.session.exchange().count == 3 && r.session.exchange().question.empty() &&
            r.session.exchange().conversation == "c2",
        "an answer without what Home Assistant heard has no question, never the one of the run before");
}

// With listenAfterAgent every agent answer with words brings a follow-up within the limits of a
// question back; local answers, empty ones and those that do not say who gave them still end it.
void theAgentIsHeardAgainWhenChosen() {
  const std::string joke = "Time flies like an arrow. Fruit flies like a banana.";
  Config on;
  on.listenAfterAgent = true;
  {
    Rig r;
    r.begin();
    answer(r, 2, 110, false, 0, joke);
    check(r.session.ready(), "without the setting, an answer of the agent that asks nothing ends the conversation");
  }
  {
    Rig r("", on);
    r.begin();
    answer(r, 2, 110, false, 0, joke);
    const std::string next = r.sent.back().first;
    check(r.session.state() == AssistSession::State::Starting && !r.disconnected && !r.sent.back().second,
          "with it, the same answer starts the next recording at once");
    check(next.find(R"("id":3)") != std::string::npos && next.find(R"("start_stage":"stt")") != std::string::npos &&
              next.find(R"("conversation_id":"c1")") != std::string::npos,
          "in the same conversation, without the wake word: " + next);
    r.session.text(runEvent(3, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), 200);
    r.session.text(runEvent(3, "stt-start"), 201);
    const int epoch = r.session.captureEpoch();
    r.session.receive({epoch, StreamEvent::Kind::Started, 0, 0, 202, false, {}, {}}, 202);
    r.session.tick(202 + 4999);
    check(r.session.state() == AssistSession::State::Listening &&
              r.controls.back().operation != StreamControl::Stop,
          "the clock listens for five seconds of silence");
    r.session.tick(202 + 5000);
    check(r.controls.back().operation == StreamControl::Stop, "then it stops recording");
    r.session.receive({epoch, StreamEvent::Kind::Ended, 0, 0, 5210, false, {}, {}}, 5210);
    r.session.text(runEvent(3, "error", R"({"code":"stt-no-text-recognized"})"), 5220);
    check(r.session.ready() && r.session.error().empty() && r.session.lastError().empty() && !r.disconnected,
          "nobody speaking ends the conversation without a complaint, and the connection stays");
    check(r.session.begin(5300), "the next request");
    answer(r, 4, 5310, false, 0);
    check(r.session.ready(), "an answer of the agent without words ends the conversation");
    check(r.session.begin(5400), "another request");
    answer(r, 5, 5410, false, 1, "The light is off.");
    check(r.session.ready(), "so does a command Home Assistant handled itself");
    check(r.session.begin(5500), "one more request");
    answer(r, 6, 5510, false, -1, joke);
    check(r.session.ready(), "and an answer that does not say who gave it");
  }
  {
    Rig r("", on);
    r.begin();
    int64_t at = 110;
    answer(r, 2, at, false, 0, joke);
    for (int id = 3; id <= 12; ++id) {
      check(r.session.state() == AssistSession::State::Starting, "agent follow-up " + std::to_string(id - 2));
      at += 100;
      answer(r, id, at, false, 0, joke);
    }
    check(r.session.ready() && r.sent.back().first.find(R"("id":13)") == std::string::npos,
          "after ten in a row the clock waits for the wake word again");
  }
  {
    Rig r("", on);
    r.begin();
    answer(r, 2, 110, false, 0, joke);
    r.session.text(runEvent(3, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), 200);
    r.session.text(runEvent(3, "stt-start"), 201);
    r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Started, 0, 0, 202, false, {}, {}}, 202);
    r.session.press(1000);
    check(r.session.state() == AssistSession::State::Processing &&
              r.controls.back().operation == StreamControl::Stop,
          "a press ends that recording, as after a question back");
  }
  {
    Rig r("", on);
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-end",
                            R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":")" +
                                joke + R"("}}},"continue_conversation":false},"processed_locally":false})"),
                   200);
    r.session.text(runEvent(2, "tts-end", kSameAnswer), 201);
    r.session.text(runEvent(2, "run-end"), 202);
    check(r.session.state() == AssistSession::State::Speaking, "the agent's answer plays");
    r.session.press(300);
    r.session.playbackDone(true, 301);
    check(r.session.ready() && !r.disconnected &&
              r.sent.back().first == R"({"id":3,"type":"unsubscribe_events","subscription":2})",
          "a press stops it, and the clock does not listen again: " + r.sent.back().first);
  }
}

// The setting keeps the connection: the session takes a change of it while connected, from the next
// answer on.
void theSessionFollowsListenAfterAgent() {
  const std::string joke = "Time flies like an arrow. Fruit flies like a banana.";
  Rig r;
  check(!r.session.listenAfterAgent(), "off as connected");
  r.session.setListenAfterAgent(true);
  check(r.session.listenAfterAgent(), "switched on while connected");
  check(r.session.ready() && !r.disconnected, "and the connection stays");
  r.begin();
  answer(r, 2, 110, false, 0, joke);
  check(r.session.state() == AssistSession::State::Starting, "and the next answer of the agent listens again");
  r.session.setListenAfterAgent(false);
  answer(r, 3, 200, false, 0, joke);
  check(r.session.ready() && !r.disconnected, "switched off during the conversation, the next answer ends it");
}

// How a command is confirmed: Home Assistant's spoken answer unless chosen otherwise, kept across a
// restart, and a reason to connect again.
void confirmSetting() {
  char folder[] = "/tmp/voice-confirm-XXXXXX";
  check(::mkdtemp(folder) != nullptr, "a private folder");
  {
    ConfigStore store(folder);
    ConfigStore::Rejection rejection;
    check(store.load() && store.get().confirm == Confirm::Speech && store.get().confirmAreas.empty() &&
              store.publicJson().find(R"("confirm":"speech","confirmAreas":[])") != std::string::npos,
          "a fresh clock speaks Home Assistant's answer, and the settings say so: " + store.publicJson());
    check(store.update(R"({"confirm":"areas","confirmAreas":["living_room","kitchen","living_room"]})", rejection) &&
              store.get().confirm == Confirm::Areas &&
              store.get().confirmAreas == std::vector<std::string>{"living_room", "kitchen"} &&
              store.publicJson().find(R"("confirm":"areas","confirmAreas":["living_room","kitchen"])") != std::string::npos,
          "areas are chosen in their order, each once: " + store.publicJson());
    for (const char* bad : {R"({"confirm":"beep"})", R"({"confirm":1})", R"({"confirm":null})", R"({"confirm":""})"}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "confirm" && store.get().confirm == Confirm::Areas,
            std::string("refused: ") + bad);
    }
    std::string many = R"({"confirmAreas":[)";
    for (int i = 0; i <= 32; ++i) many += std::string(i ? ",\"a" : "\"a") + std::to_string(i) + "\"";
    many += "]}";
    for (const std::string& bad :
         {std::string(R"({"confirmAreas":"kitchen"})"), std::string(R"({"confirmAreas":[1]})"),
          std::string(R"({"confirmAreas":[""]})"), std::string(R"({"confirmAreas":["a b"]})"),
          std::string(R"({"confirmAreas":["a\"b"]})"), std::string(R"({"confirmAreas":null})"),
          "{\"confirmAreas\":[\"" + std::string(65, 'a') + "\"]}", many}) {
      rejection = {};
      check(!store.update(bad, rejection) && rejection.field == "confirmAreas" && store.get().confirmAreas.size() == 2,
            "refused: " + bad);
    }
    check(store.update(R"({"wakeWord":true})", rejection) && store.get().confirmAreas.size() == 2,
          "a request without them keeps them");
    Config changed = store.get();
    changed.confirm = Confirm::Tone;
    check(!onlyWakeChanged(store.get(), changed), "the confirmation is a connection setting");
    changed = store.get();
    changed.confirmAreas.pop_back();
    check(!onlyWakeChanged(store.get(), changed), "and so are the areas");
  }
  {
    ConfigStore saved(folder);
    ConfigStore::Rejection rejection;
    check(saved.load() && saved.get().confirm == Confirm::Areas &&
              saved.get().confirmAreas == std::vector<std::string>{"living_room", "kitchen"},
          "the choice survives a restart");
    check(saved.update(R"({"confirm":"tone","confirmAreas":[]})", rejection) && saved.get().confirm == Confirm::Tone &&
              saved.get().confirmAreas.empty(),
          "an empty list chooses no area");
  }
  ConfigStore again(folder);
  check(again.load() && again.get().confirm == Confirm::Tone, "and the tone everywhere survives as well");
  check(again.erase(), "erase");
  ::rmdir(folder);
}
// Home Assistant's intent-end for a command it carried out itself: what it switched, what failed, and
// what it would say.
std::string done(const std::string& success, const std::string& failed = "[]", const std::string& said = "Done",
                 const std::string& type = "action_done") {
  return R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":")" + said +
         R"("}},"response_type":")" + type + R"(","data":{"targets":[],"success":)" + success + R"(,"failed":)" +
         failed + R"(}},"continue_conversation":false},"processed_locally":true})";
}
const std::string kDiningTable = R"({"name":"Dining table","type":"entity","id":"light.dining_table"})",
                  kHall = R"({"name":"Hall","type":"entity","id":"light.hall"})";
// Plays run id up to its end with Home Assistant's intent-end; the answer, or the tone, then plays.
void command(Rig& r, int id, int64_t at, const std::string& intent) {
  r.session.text(runEvent(id, "run-start", R"({"runner_data":{"stt_binary_handler_id":7}})"), at);
  r.session.text(runEvent(id, "stt-start"), at + 1);
  r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Started, 0, 0, at + 2, false, {}, {}}, at + 2);
  r.session.text(runEvent(id, "stt-vad-start"), at + 3);
  r.session.endInput(at + 4);
  r.session.receive({r.session.captureEpoch(), StreamEvent::Kind::Ended, 0, 0, at + 5, false, {}, {}}, at + 5);
  r.session.text(runEvent(id, "stt-end", R"({"stt_output":{"text":"Dining table off"}})"), at + 6);
  r.session.text(runEvent(id, "intent-end", intent), at + 7);
  r.session.text(
      runEvent(id, "tts-end", R"({"tts_output":{"url":"/api/tts_proxy/answer.mp3","mime_type":"audio/mpeg"}})"),
      at + 8);
  r.session.text(runEvent(id, "run-end"), at + 9);
}
void aToneConfirmsACommand() {
  {
    Rig r;
    r.begin();
    command(r, 2, 110, done("[" + kDiningTable + "]"));
    check(r.spoken.size() == 1 && r.tones == 0, "by default Home Assistant's answer plays");
  }
  Config tone;
  tone.confirm = Confirm::Tone;
  {
    Rig r("", tone);
    check(r.sent.size() == 2, "with the tone everywhere the clock asks Home Assistant for no areas");
    r.begin();
    command(r, 2, 110, done("[" + kDiningTable + "," + kHall + "]"));
    check(r.tones == 1 && r.spoken.empty() && r.session.state() == AssistSession::State::Speaking,
          "a command Home Assistant carried out itself plays the tone instead of the answer");
    r.session.playbackDone(true, 130);
    check(r.session.ready() && r.session.error().empty() && r.session.lastError().empty(),
          "and the tone ends the request as an answer does");
    check(r.session.begin(200) && r.sent.back().first.find("conversation_id") == std::string::npos,
          "the next request starts a new conversation");
  }
  struct Spoken {
    std::string intent;
    const char* why;
  };
  const Spoken spoken[] = {
      {done("[" + kDiningTable + "]", "[" + kHall + "]"), "something failed"},
      {done("[]"), "nothing was switched, as when a sentence trigger answers"},
      {done(R"([{"name":"Living room","type":"area","id":"living_room"}])"), "only an area is named"},
      {done(R"([{"name":"Dining table","type":"entity","id":""}])"), "an entity without an id"},
      {done("[" + kDiningTable + "]", "[]", "Done. Anything else?"), "the answer asks something"},
      {done("[" + kDiningTable + "]", "[]", "The light is on.", "query_answer"), "it answers a question"},
      {R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":"Okay."}},)"
       R"("response_type":"action_done","data":{"targets":[],"success":[],"failed":[]}},)"
       R"("continue_conversation":false},"processed_locally":false})",
       "the conversation agent did it"},
      // Seen on 2026-12-09: the agent switched a light through Home Assistant's tools, and Home
      // Assistant passed the result of that last action on in the agent's answer.
      {R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":"The )"
       R"(dining table is off. Good night!"}},"response_type":"action_done","data":{"targets":[],"success":[)" +
           kDiningTable + R"(],"failed":[]}},"continue_conversation":false},"processed_locally":false})",
       "the conversation agent switched something itself"},
      {R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":"Done"}},)"
       R"("response_type":"action_done","data":{"targets":[],"success":[)" + kDiningTable + R"(],"failed":[]}},)"
       R"("continue_conversation":false}})",
       "Home Assistant does not say who answered"},
      {R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":"Sorry, I did not understand"}},)"
       R"("response_type":"error","data":{"code":"no_intent_match"}},"continue_conversation":false},)"
       R"("processed_locally":true})",
       "Home Assistant did not understand"},
      {R"({"intent_output":{"conversation_id":"c1","response":{"speech":{"plain":{"speech":"Done"}},)"
       R"("response_type":"action_done","data":{"targets":[],"success":[)" + kDiningTable + R"(]}},)"
       R"("continue_conversation":false},"processed_locally":true})",
       "Home Assistant leaves out what failed"},
  };
  for (const Spoken& s : spoken) {
    Rig r("", tone);
    r.begin();
    command(r, 2, 110, s.intent);
    check(r.tones == 0 && r.spoken.size() == 1, std::string("the answer plays when ") + s.why);
  }
  {
    Rig r("", tone);
    r.chimes = false;
    r.begin();
    command(r, 2, 110, done("[" + kDiningTable + "]"));
    check(r.tones == 0 && r.spoken.size() == 1 && r.session.state() == AssistSession::State::Speaking,
          "when the tone cannot play, the answer does");
  }
  {
    Rig r("", tone);
    r.begin();
    agentAnswerBegins(r, 2, 110);
    r.session.text(runEvent(2, "intent-progress", kStreaming), 200);
    check(r.spoken.size() == 1 && r.spoken[0].early, "an answer that plays while it loads");
    r.session.text(runEvent(2, "intent-end", done("[" + kDiningTable + "]")), 300);
    r.session.text(runEvent(2, "tts-end", kSameAnswer), 301);
    check(r.tones == 0 && r.spoken.size() == 1 && r.stops == 0 && r.session.state() == AssistSession::State::Speaking,
          "plays on: the tone does not replace it");
  }
}
void aToneInChosenAreas() {
  Config chosen;
  chosen.confirm = Confirm::Areas;
  chosen.confirmAreas = {"living_room", "kitchen"};
  {
    Rig r("", chosen);
    check(r.sent.size() == 3 && r.sent.back().first == R"({"id":2,"type":"config/area_registry/list"})",
          "with chosen areas the clock asks Home Assistant for its areas: " + r.sent.back().first);
    check(r.session.ready() && r.session.areas() == "[]", "and answers before they come");
    r.session.text(
        R"({"id":2,"type":"result","success":true,"result":[{"area_id":"kitchen","name":"Kitchen","icon":null,)"
        R"("aliases":["Cooking"]},{"area_id":"living_room","name":"Living room"},{"area_id":"","name":"Empty"},)"
        R"({"area_id":"hall"}]})",
        5);
    check(r.session.areas() ==
              R"([{"id":"kitchen","name":"Kitchen"},{"id":"living_room","name":"Living room"},{"id":"hall","name":"hall"}])",
          "the areas for the settings page, by id and name: " + r.session.areas());
    r.begin();
    check(r.sent.size() == 5 &&
              r.sent[3].first == R"({"id":3,"type":"extract_from_target","target":{"area_id":["living_room","kitchen"]}})" &&
              r.sent[4].first.find(R"("id":4)") != std::string::npos,
          "each request first looks up what lies in the chosen areas: " + r.sent[3].first);
    command(r, 4, 110, done("[" + kDiningTable + "]"));
    check(r.tones == 0 && r.spoken.size() == 1, "before the look-up answers, the answer plays");
    r.session.playbackDone(true, 120);
    r.session.text(R"({"id":3,"type":"result","success":true,"result":{"referenced_entities":["media_player.kitchen",)"
                   R"("light.dining_table",7],"referenced_devices":["d1"],"referenced_areas":["living_room","kitchen"],)"
                   R"("missing_areas":[]}})",
                   125);
    check(r.session.ready() && r.session.areasError().empty(), "a late look-up changes nothing else");
    check(r.session.begin(200), "the next request");
    command(r, 6, 210, done("[" + kDiningTable + "]"));
    check(r.tones == 1 && r.spoken.size() == 1, "a light in a chosen area plays the tone");
    r.session.playbackDone(true, 230);
    check(r.session.begin(300), "another request");
    command(r, 8, 310, done("[" + kHall + "]"));
    check(r.tones == 1 && r.spoken.size() == 2, "a light elsewhere is spoken");
    r.session.playbackDone(true, 330);
    check(r.session.begin(400), "one more");
    command(r, 10, 410, done("[" + kDiningTable + "," + kHall + "]"));
    check(r.tones == 1 && r.spoken.size() == 3, "and so is a command that also switched something elsewhere");
    r.session.playbackDone(true, 430);
    check(r.session.begin(500), "and one more");
    r.session.text(R"({"id":11,"type":"result","success":false,"error":{"code":"unauthorized","message":"No"}})", 505);
    check(r.session.areasError() == "unauthorized", "a refused look-up is named for the settings page");
    command(r, 12, 510, done("[" + kDiningTable + "]"));
    check(r.tones == 2, "and what an earlier look-up on this connection found still counts");
    r.session.playbackDone(true, 530);
    r.connect(600);
    check(r.session.ready() && r.session.areasError().empty() && r.session.areas().find("kitchen") != std::string::npos,
          "connected again, the areas listed before stay until Home Assistant lists them again");
    check(r.session.begin(700), "a request on the new connection");
    r.session.text(R"({"id":3,"type":"result","success":false,"error":{"code":"unknown_command","message":"?"}})", 705);
    command(r, 4, 710, done("[" + kDiningTable + "]"));
    check(r.tones == 2 && r.spoken.size() == 4 && r.session.areasError() == "unknown_command",
          "without a look-up on this connection the answer plays");
    r.session.playbackDone(true, 730);
    r.session.text(R"({"id":2,"type":"result","success":false,"error":{"code":"unauthorized","message":"No"}})", 740);
    check(r.session.areas() == "[]" && r.session.areasError() == "unauthorized",
          "areas Home Assistant would not list are none");
  }
  {
    Config none = chosen;
    none.confirmAreas.clear();
    Rig r("", none);
    r.begin();
    check(r.sent.back().first.find("extract_from_target") == std::string::npos &&
              r.sent.back().first.find(R"("id":3)") != std::string::npos,
          "with no area chosen nothing is looked up");
    command(r, 3, 110, done("[" + kDiningTable + "]"));
    check(r.tones == 0 && r.spoken.size() == 1, "and every answer plays");
  }
}
int main() {
  {
    int64_t local = 0;
    check(localizeCaptureTime(90000000, 90000030, 1030, local) && local == 1000,
          "daemon boot clock maps into young runtime clock by transport age");
    check(localizeCaptureTime(90000000, 90000030, 500030, local) &&
              local == 500000,
          "clock mapping remains correct after runtime restart");
    check(!localizeCaptureTime(90000000, 90000251, 1030, local),
          "clock translation does not hide stale audio");
    check(!localizeCaptureTime(90000031, 90000030, 1030, local),
          "future host capture rejected");
  }
  {
    Rig r;
    check(r.session.begin(100), "start while MCU acknowledgement pending");
    r.stt(false);
    check(r.session.state() == AssistSession::State::Starting,
          "listening indicator waits for actual MCU capture");
    r.session.receive({2, StreamEvent::Kind::Started, 0, 0, 120, false, {}, {}},
                      120);
    check(r.session.state() == AssistSession::State::Listening,
          "listening indicator starts after both sides are ready");
  }
  {
    char directory[] = "/tmp/awtrix-voice-config-XXXXXX";
    check(::mkdtemp(directory) != nullptr, "private test directory");
    ConfigStore store(directory);
    ConfigStore::Rejection error;
    check(store.load(), "new private store");
    check(store.update(
              R"({"url":"http://ha:8123","token":"secret","enabled":true})",
              error),
          "save config");
    check(store.publicJson().find("secret") == std::string::npos,
          "token never returned");
    struct stat info {};
    check(
        ::stat((std::string(directory) + "/voice.json").c_str(), &info) == 0 &&
            (info.st_mode & 0777) == 0600,
        "token file private");
    check(!store.update(R"({"url":"http://attacker:8123"})", error) &&
              error.field == "token",
          "retained token cannot change origin");
    check(!store.update(R"({"url":"http://ha:8123/lovelace"})", error) &&
              error.field == "url",
          "an address with a path names the url field");
    check(store.update(R"({"pipeline":"p1"})", error) &&
              store.get().token == "secret",
          "ordinary edits retain token");
    check(store.update(R"({"device":"0123456789abcdef0123456789abcdef"})",
                       error) &&
              store.publicJson().find("0123456789abcdef") != std::string::npos,
          "device saved and shown");
    check(!store.update(R"({"device":"../x"})", error) &&
              error.field == "device",
          "device is a plain identifier");
    check(!store.get().wakeWord && store.update(R"({"wakeWord":true})", error) && store.get().wakeWord &&
              store.publicJson().find("\"wakeWord\":true") != std::string::npos,
          "the wake word is off until switched on");
    check(!store.update(R"({"wakeWord":"yes"})", error) && error.field == "wakeWord",
          "the wake word is true or false");
    Config other = store.get();
    other.wakeWord = !other.wakeWord;
    check(onlyWakeChanged(store.get(), other), "the wake word is no connection setting");
    check(!onlyWakeChanged(store.get(), store.get()), "saving the same again is no wake word change");
    {
      Config level = store.get();
      level.wakeSensitivity = wake::WakeSensitivity::High;
      check(onlyWakeChanged(store.get(), level), "the sensitivity is none either");
    }
    check(store.get().wakeSensitivity == wake::WakeSensitivity::Normal &&
              store.publicJson().find("\"wakeSensitivity\":\"normal\"") != std::string::npos,
          "the sensitivity starts on normal");
    check(store.update(R"({"wakeSensitivity":"high"})", error) &&
              store.get().wakeSensitivity == wake::WakeSensitivity::High &&
              store.publicJson().find("\"wakeSensitivity\":\"high\"") != std::string::npos,
          "high is taken");
    for (const char* bad : {R"({"wakeSensitivity":"loud"})", R"({"wakeSensitivity":1})", R"({"wakeSensitivity":""})"}) {
      error = {};
      check(!store.update(bad, error) && error.field == "wakeSensitivity", std::string("refused: ") + bad);
    }
    {
      ConfigStore saved(directory);
      check(saved.load() && saved.get().wakeSensitivity == wake::WakeSensitivity::High,
            "the sensitivity survives a restart");
    }
    for (auto change : {+[](Config& c) { c.assistant = "off"; }, +[](Config& c) { c.url += "x"; },
                        +[](Config& c) { c.token += "x"; }, +[](Config& c) { c.pipeline += "x"; },
                        +[](Config& c) { c.device += "x"; }, +[](Config& c) { c.confirm = Confirm::Tone; },
                        +[](Config& c) { c.confirmAreas.push_back("kitchen"); }}) {
      Config changed = other;
      change(changed);
      check(!onlyWakeChanged(store.get(), changed), "every other setting is one");
    }
    ConfigStore stored(directory);
    check(stored.load() && stored.get().wakeWord, "the wake word setting survives a restart");
    check(store.erase(), "factory reset removes secret");
    ConfigStore reloaded(directory);
    check(reloaded.load() && reloaded.get().assistant == "off" &&
              reloaded.get().token.empty(),
          "reset stays off after restart");
    ::rmdir(directory);
  }
  assistantSetting();
  wakeCutoffSetting();
  earlyAnswerSetting();
  wakeInterruptsSetting();
  reportExchangesSetting();
  listenAfterAgentSetting();
  lookSetting();
  confirmSetting();
  aToneConfirmsACommand();
  aToneInChosenAreas();
  savedFilesKeepTheirMeaning();
  enabledFollowsTheAssistant();
  aBlockingReasonOutlivesTheRetry();
  aFailedRequestLeavesTheClockReady();
  asksBackAndListensAgain();
  aReplyIsARequest();
  asksBackAtMostTenTimes();
  anAgentQuestionKeepsTheConversation();
  aLocalAnswerWithAQuestionListensAgain();
  aPressStopsTheAnswer();
  aStoppedAnswerResumesTheConversation();
  anAnswerCompletesTheExchange();
  theAgentIsHeardAgainWhenChosen();
  theSessionFollowsListenAfterAgent();
  asksHomeAssistantToCleanTheAudio();
  sendsWhatTheHubHeldBack();
  anEarlyAnswerPlaysOnce();
  anEarlyAnswerMayEndFirst();
  anEarlyAnswerOnlyWhenItCan();
  anEarlyAnswerStopsLikeAnyOther();
  {
    Rig r;
    r.begin();
    check(r.controls.back().operation == StreamControl::Probe,
          "prepare HA before opening microphone");
    r.session.tick(1500);
    check(
        !r.disconnected && r.session.state() == AssistSession::State::Starting,
        "slow cloud startup does not consume or overflow audio buffer");
    r.stt(true, 1600);
    check(r.controls.back().operation == StreamControl::Start,
          "HA readiness admits capture");
  }
  {
    Rig r;
    r.begin();
    r.session.endInput(150);
    check(r.disconnected && !r.session.busy(),
          "ending input during HA preparation cancels immediately");
    r.stt();
    check(r.controls.back().operation == StreamControl::Probe,
          "late HA readiness cannot capture after cancelling");
  }
  {
    Rig r;
    r.begin();
    r.stt();
    std::vector<int16_t> pcm(24, -1234);
    r.session.receive({2, StreamEvent::Kind::Audio, 0, 0, 115, false, pcm, {}},
                      115);
    check(r.sent.back().second && r.sent.back().first.size() == 49 &&
              r.sent.back().first[0] == 7,
          "handler plus exact PCM");
    check(static_cast<unsigned char>(r.sent.back().first[1]) == 46 &&
              static_cast<unsigned char>(r.sent.back().first[2]) == 251,
          "signed little endian");
    r.session.endInput(150);
    check(r.controls.back().operation == StreamControl::Stop,
          "ending input stops capture");
    r.session.receive({2, StreamEvent::Kind::Ended, 24, 0, 160, false, {}, {}},
                      160);
    check(r.sent.back().second && r.sent.back().first == std::string(1, 7),
          "clean terminal sends EOF");
    r.session.text(
        R"({"id":2,"type":"event","event":{"type":"tts-end","data":{"tts_output":{"url":"/api/tts_proxy/answer.wav"}}}})",
        200);
    check(r.tts == "/api/tts_proxy/answer.wav", "nested tts output");
    r.session.text(
        R"({"id":2,"type":"event","event":{"type":"run-end","data":{}}})", 201);
    check(!r.session.ready(), "wait for audible completion");
    r.session.playbackDone(true, 250);
    check(r.session.ready(), "ready after playback");
  }
  {
    Rig r;
    r.begin();
    r.stt();
    r.session.receive({2,
                       StreamEvent::Kind::Audio,
                       24,
                       0,
                       120,
                       false,
                       std::vector<int16_t>(24),
                       {}},
                      120);
    check(r.disconnected && r.session.state() == AssistSession::State::Error,
          "gap cancels pipeline without EOF");
    for (const auto& p : r.sent) check(!p.second, "broken capture never sent");
  }
  {
    Rig r;
    r.begin();
    r.stt();
    r.session.receive({2,
                       StreamEvent::Kind::Audio,
                       0,
                       0,
                       100,
                       false,
                       std::vector<int16_t>(24),
                       {}},
                      351);
    check(r.disconnected, "stale transported audio fails closed");
  }
  {
    Rig r;
    r.begin();
    r.stt();
    r.session.tick(270);
    check(r.controls.back().operation == StreamControl::Keepalive,
          "active capture lease renewed");
    r.session.cancel();
    check(r.controls.back().operation == StreamControl::Stop,
          "cancel revokes microphone");
  }
  {
    Rig r;
    r.begin();
    r.stt();
    r.session.text(
        R"({"id":2,"type":"event","event":{"type":"stt-end","data":{}}})", 130);
    const auto count = r.sent.size();
    r.session.receive({2,
                       StreamEvent::Kind::Audio,
                       0,
                       0,
                       131,
                       false,
                       std::vector<int16_t>(24),
                       {}},
                      131);
    r.session.receive({2, StreamEvent::Kind::Ended, 24, 0, 132, false, {}, {}},
                      132);
    check(r.sent.size() == count && !r.disconnected,
          "VAD closes handler; tail and EOF are not sent to a removed handler");
  }
  {
    Rig r;
    r.session.receive({1, StreamEvent::Kind::Support, 0, 0, 10, false, {}, {}},
                      10);
    check(!r.session.ready(), "unavailable microphone prevents PTT");
    r.session.tick(2100);
    check(r.controls.back().operation == StreamControl::Probe,
          "capability probe retried");
    r.session.receive({1, StreamEvent::Kind::Support, 0, 0, 2101, true, {}, {}},
                      2101);
    check(r.session.ready(),
          "late MCU discovery recovers without HA reconnect");
  }
  {
    Rig r;
    r.begin();
    check(r.sent.back().first.find("device_id") == std::string::npos,
          "no device, no device_id");
  }
  {
    Rig r("0123456789abcdef0123456789abcdef");
    r.begin();
    check(r.sent.back().first.find(
              R"("device_id":"0123456789abcdef0123456789abcdef")") !=
              std::string::npos,
          "run carries the device for its area");
  }
  WebSocket::Endpoint e;
  std::string path;
  check(parseOrigin("https://[::1]:8123", e) && e.tls && e.host == "::1",
        "IPv6 origin");
  for (const auto* bad : {"http://user@ha", "http://ha/path", "http://ha:0",
                          "http://ha?x", "http://ha\r\nX:bad", "file://ha", "http://ha:65536",
                          "http://ha:8123@evil", "http://@ha", "http://[1::2::3]", "http://ha#"})
    check(!parseOrigin(bad, e), "reject malformed origin");
  Config c{false, "http://ha:8123", "secret", "", ""};
  check(ttsTarget(c, "http://ha:8123/api/tts_proxy/a.wav", path),
        "same origin TTS");
  for (const auto* bad : {"//other/a", "http://evil/api/tts_proxy/a",
                          "/api/states", "https://ha:8123/api/tts_proxy/a",
                          "http://ha:8123@evil/api/tts_proxy/a", "http://@ha:8123/api/tts_proxy/a"})
    check(!ttsTarget(c, bad, path), "TTS cannot escape configured origin");
  std::puts(
      "Assist session: authentication, pipeline, PCM, EOF, playback, failure "
      "and URL boundaries passed");
}
