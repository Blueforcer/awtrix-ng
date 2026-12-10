#include "../../support.h"

#include <stdlib.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "platform/linux/host/vendor/httplib.h"
#include "platform/tc002/voice/VoiceApi.h"

using namespace awtrix;
using awtrix::test::check;
using awtrix::test::require;
using tc002::StreamControl;
using tc002::voice::VoiceApi;
using tc002::voice::VoiceRuntime;

namespace {
namespace fs = std::filesystem;

struct Speaker final : tc002::voice::VoiceSpeaker {
  // The files it was asked to play; with refuses set it plays nothing.
  std::vector<std::string> played;
  bool refuses = false;
  bool available() const override { return true; }
  posix::Hold claimVoiceChannel() override { return posix::Hold([] {}); }
  posix::Hold holdMusic() override { return posix::Hold([] {}); }
  bool quiet() const override { return true; }
  bool play(const std::string& path) override {
    if (refuses) return false;
    played.push_back(path);
    return true;
  }
  void stop() override {}
  bool finished() const override { return true; }
  bool heard() const override { return true; }
};

fs::path privateFolder(const fs::path& root) {
  fs::create_directories(root);
  return root / "voice-private";
}

struct Rig {
  const fs::path folder;
  Speaker speaker;
  std::vector<StreamControl> microphone;
  bool startable = true, listening = false;
  std::string appProblem, wakeProblem, wakeName;
  bool wakeUploaded = false;
  unsigned starts = 0;
  VoiceRuntime runtime;
  VoiceApi api;

  Rig(const fs::path& root, bool wakeWord)
      : folder(privateFolder(root)),
        runtime(folder.string(), speaker,
                [this](StreamControl control) {
                  microphone.push_back(control);
                  return true;
                }),
        api(runtime, wakeWord,
            VoiceApi::Hooks{[] { return std::vector<std::string>{"Chat", "Talk"}; },
                            [this] {
                              ++starts;
                              return startable;
                            },
                            [this] { return listening; },
                            [this] { return wakeProblem.c_str(); },
                            [this] { return appProblem.c_str(); },
                            [this] { return wakeName; },
                            [this] { return wakeUploaded; }}) {}

  httplib::Response call(const std::string& method, const std::string& path, const std::string& body = {},
                         bool trusted = true, const std::string& origin = "http://clock.local") {
    httplib::Request request;
    request.method = method;
    request.path = path;
    request.body = body;
    if (trusted) request.headers.emplace("X-Awtrix-Voice", "1");
    request.headers.emplace("Origin", origin);
    request.headers.emplace("Host", "clock.local");
    httplib::Response response;
    check(api.handle(request, response), "the API answers " + method + " " + path);
    check(response.get_header_value("Cache-Control") == "no-store", "never cached: " + path);
    return response;
  }
  unsigned probes() const {
    unsigned n = 0;
    for (const auto& control : microphone) n += control.operation == StreamControl::Probe;
    return n;
  }
};

int sent(const httplib::Response& response) { return response.status == -1 ? 200 : response.status; }

bool has(const httplib::Response& response, const std::string& text) {
  return response.body.find(text) != std::string::npos;
}

void startFromTheApi(const fs::path& root) {
  Rig rig(root, true);
  const std::string start = "/api/v1/voice/start";
  auto response = rig.call("GET", start);
  check(sent(response) == 405 && has(response, "methodNotAllowed") && has(response, "allowed: POST"),
        "only POST starts: " + response.body);
  response = rig.call("POST", start, {}, false);
  check(sent(response) == 403 && has(response, "forbiddenOrigin") && rig.starts == 0,
        "without X-Awtrix-Voice nothing starts");
  response = rig.call("POST", start, {}, true, "http://other.local");
  check(sent(response) == 403 && has(response, "forbiddenOrigin") && rig.starts == 0,
        "another origin starts nothing");
  rig.startable = false;
  response = rig.call("POST", start);
  check(sent(response) == 409 && has(response, "voiceUnavailable") && has(response, "assistant not ready") &&
            rig.starts == 1,
        "an assistant that does not start answers 409: " + response.body);
  rig.startable = true;
  response = rig.call("POST", start);
  check(sent(response) == 200 && response.body == R"({"ok":true})" && rig.starts == 2,
        "a started assistant answers 200: " + response.body);

  httplib::Request other;
  other.method = "GET";
  other.path = "/api/v1/voices";
  httplib::Response ignored;
  check(!rig.api.handle(other, ignored), "other paths are not the API's");
}

void settingsAnswer(const fs::path& root) {
  Rig rig(root, true);
  auto response = rig.call("GET", "/api/v1/voice");
  check(sent(response) == 200 && has(response, R"("wakeWordAvailable":true)") &&
            has(response, R"("assistantApps":["Chat","Talk"])") && has(response, R"("state":"offline")"),
        "the settings name the wake word and the apps that can answer: " + response.body);
  Rig bare(root / "bare", false);
  response = bare.call("GET", "/api/v1/voice");
  check(has(response, R"("wakeWordAvailable":false)"), "without a wake word: " + response.body);
  check(has(rig.call("GET", "/api/v1/voice"), R"("wakeListening":false)"), "it does not listen yet");
  rig.wakeName = "Hey Mycroft";
  rig.wakeUploaded = true;
  response = rig.call("GET", "/api/v1/voice");
  check(has(response, R"("wakeWordName":"Hey Mycroft","wakeWordUploaded":true)"),
        "the settings name the word and whether it was uploaded: " + response.body);
  VoiceApi hookless(rig.runtime, true, VoiceApi::Hooks{[] { return std::vector<std::string>{}; },
                                                        [] { return false; }, [] { return false; },
                                                        [] { return ""; }, [] { return ""; }, {}, {}});
  httplib::Request get;
  get.method = "GET";
  get.path = "/api/v1/voice";
  httplib::Response plain;
  hookless.handle(get, plain);
  check(has(plain, R"("wakeWordName":"","wakeWordUploaded":false)"), "without a name to tell: " + plain.body);
  rig.listening = true;
  check(has(rig.call("GET", "/api/v1/voice"), R"("wakeListening":true)"), "and says so once it does");
  response = rig.call("GET", "/api/v1/voice");
  check(has(response, R"("confirm":"speech","confirmAreas":[])") && has(response, R"("areas":[],"areasError":"")"),
        "the settings name the confirmation and the areas to choose from, none yet: " + response.body);
}

// The tone that confirms a command: a short WAV of two notes, written into the private folder when it
// first plays, kept, and written again when it is gone or cut short.
void theToneIsWrittenOnceAndPlayed(const fs::path& root) {
  const std::string wav = tc002::voice::confirmToneWav();
  const auto word = [&wav](std::size_t at) {
    return static_cast<uint32_t>(static_cast<uint8_t>(wav[at])) |
           static_cast<uint32_t>(static_cast<uint8_t>(wav[at + 1])) << 8 |
           static_cast<uint32_t>(static_cast<uint8_t>(wav[at + 2])) << 16 |
           static_cast<uint32_t>(static_cast<uint8_t>(wav[at + 3])) << 24;
  };
  const auto sample = [&wav](std::size_t index) {
    const std::size_t at = 44 + index * 2;
    return static_cast<int16_t>(static_cast<uint16_t>(static_cast<uint8_t>(wav[at]) |
                                                      static_cast<uint8_t>(wav[at + 1]) << 8));
  };
  require(wav.size() > 44, "a tone");
  const std::size_t samples = (wav.size() - 44) / 2;
  check(wav.compare(0, 4, "RIFF") == 0 && wav.compare(8, 4, "WAVE") == 0 && word(24) == 22050 &&
            word(40) == samples * 2 && (wav.size() - 44) % 2 == 0,
        "a mono WAV at 22050 Hz");
  check(samples > 22050 / 4 && samples < 22050 / 2, "about a third of a second long");
  int peak = 0;
  for (std::size_t i = 0; i < samples; ++i) peak = std::max(peak, std::abs(static_cast<int>(sample(i))));
  check(peak > 6000 && peak < 16000, "audible but well below full scale: " + std::to_string(peak));
  check(std::abs(sample(0)) < 500 && std::abs(sample(samples - 1)) < 500, "it starts and ends without a click");
  check(tc002::voice::confirmToneWav() == wav, "the same tone every time");

  Rig rig(root, true);
  const fs::path tone = rig.folder / "confirm-tone-1.wav";
  check(rig.runtime.chime() && rig.speaker.played.size() == 1 && rig.speaker.played.back() == tone.string(),
        "the tone plays from the private folder");
  check(fs::is_regular_file(tone) && fs::file_size(tone) == wav.size(), "where it was written");
  const auto written = fs::last_write_time(tone);
  check(rig.runtime.chime() && fs::last_write_time(tone) == written && rig.speaker.played.size() == 2,
        "and stays for the next time");
  fs::resize_file(tone, 100);
  check(rig.runtime.chime() && fs::file_size(tone) == wav.size(), "a tone cut short is written again");
  fs::remove(tone);
  check(rig.runtime.chime() && fs::file_size(tone) == wav.size(), "and so is a tone gone");
  rig.speaker.refuses = true;
  check(!rig.runtime.chime(), "a speaker that plays nothing plays no tone, and the answer plays instead");
}

void aLostMicrophoneIsReported(const fs::path& root) {
  Rig rig(root, true);
  auto state = [&rig] { return rig.call("GET", "/api/v1/voice"); };
  require(sent(rig.call("POST", "/api/v1/voice", R"({"assistant":"app:Chat","wakeWord":true})")) == 200,
          "an app with the wake word is chosen");
  rig.listening = true;
  check(has(state(), R"("state":"ready")") && has(state(), R"("error":"")") && has(state(), R"("wakeListening":true)"),
        "the wake word listens: " + state().body);
  rig.wakeProblem = "microphoneFailed";
  check(has(state(), R"("state":"ready")") && has(state(), R"("error":"microphoneFailed")") &&
            has(state(), R"("wakeListening":false)"),
        "without the microphone it says so: " + state().body);
  rig.appProblem = "appOff";
  check(has(state(), R"("error":"appOff")"), "a reason of the app comes first: " + state().body);
  rig.appProblem.clear();
  rig.wakeProblem.clear();
  check(has(state(), R"("error":"")") && has(state(), R"("wakeListening":true)"),
        "and all is well once it has the microphone again: " + state().body);
}

void offConnectsNothing(const fs::path& root) {
  Rig rig(root, true);
  auto state = [&rig] { return rig.call("GET", "/api/v1/voice"); };
  check(has(state(), R"("assistant":"off")") && has(state(), R"("enabled":false)") && rig.runtime.off() &&
            !rig.runtime.homeAssistant() && rig.runtime.assistantApp().empty(),
        "a fresh clock has no assistant: " + state().body);
  rig.runtime.tick(1000, true);
  check(rig.probes() == 0 && has(state(), R"("state":"offline")"), "and connects nowhere");
  require(sent(rig.call("POST", "/api/v1/voice", R"({"url":"http://127.0.0.1:1","token":"secret"})")) == 200,
          "address and token are stored");
  rig.runtime.tick(1001, true);
  check(rig.probes() == 0 && rig.runtime.off() && !rig.runtime.ready(), "saving them starts no connection");
  require(sent(rig.call("POST", "/api/v1/voice", R"({"assistant":"ha"})")) == 200, "Home Assistant is chosen");
  rig.runtime.tick(1002, true);
  check(rig.probes() == 1 && has(state(), R"("enabled":true)") && rig.runtime.homeAssistant() && !rig.runtime.off(),
        "choosing Home Assistant connects");
  require(sent(rig.call("POST", "/api/v1/voice", R"({"enabled":false})")) == 200, "enabled false is taken");
  rig.runtime.tick(1003, true);
  check(rig.probes() == 1 && has(state(), R"("state":"offline")") && has(state(), R"("assistant":"off")") &&
            has(state(), R"("tokenSet":true)") && has(state(), R"("url":"http://127.0.0.1:1")"),
        "off closes the connection and keeps the data: " + state().body);
  require(sent(rig.call("POST", "/api/v1/voice", R"({"enabled":true})")) == 200, "enabled true is taken");
  rig.runtime.tick(1004, true);
  check(rig.probes() == 2, "and it connects again without a new address");
  require(sent(rig.call("POST", "/api/v1/voice", R"({"clearToken":true})")) == 200, "the token goes");
  rig.runtime.tick(1005, true);
  check(rig.probes() == 2 && has(state(), R"("assistant":"ha")") && has(state(), R"("state":"offline")") &&
            has(state(), R"("error":"")"),
        "without a token Home Assistant stays the target and nothing connects: " + state().body);
  require(sent(rig.call("POST", "/api/v1/voice", R"({"assistant":"app:Chat"})")) == 200, "an app is chosen");
  check(!rig.runtime.off() && !rig.runtime.homeAssistant() && rig.runtime.assistantApp() == "Chat", "an app is no off");
  Rig bare(root / "bare", true);
  require(sent(bare.call("POST", "/api/v1/voice", R"({"assistant":"ha"})")) == 200,
          "Home Assistant can be chosen before it has an address");
  bare.runtime.tick(1000, true);
  check(bare.probes() == 0, "and waits for one");
}

void statusNamesTheChosenAssistant(const fs::path& root) {
  Rig rig(root, true);
  rig.appProblem = "appMissing";
  auto state = [&rig] { return rig.call("GET", "/api/v1/voice"); };
  check(has(state(), R"("state":"offline")") && has(state(), R"("error":"")") && has(state(), R"("lastError":"")"),
        "off has no state to report and asks no app: " + state().body);
  require(sent(rig.call("POST", "/api/v1/voice", R"({"assistant":"app:Chat"})")) == 200, "an app is chosen");
  check(has(state(), R"("state":"error")") && has(state(), R"("error":"appMissing")"),
        "an app that cannot answer says why: " + state().body);
  rig.appProblem.clear();
  check(has(state(), R"("state":"ready")") && has(state(), R"("error":"")"),
        "an app that can answer is ready: " + state().body);
  rig.runtime.tick(1000, true);
  check(rig.probes() == 0, "and an app needs no connection");
  rig.appProblem = "appOff";
  require(sent(rig.call("POST", "/api/v1/voice", R"({"assistant":"ha"})")) == 200, "Home Assistant is chosen");
  check(has(state(), R"("state":"offline")") && has(state(), R"("error":"")"),
        "with Home Assistant the app does not count: " + state().body);
}

void wakeWordKeepsTheConnection(const fs::path& root) {
  Rig rig(root, true);
  auto response =
      rig.call("POST", "/api/v1/voice", R"({"url":"http://127.0.0.1:1","token":"secret","enabled":true})");
  require(sent(response) == 200, "the connection settings are stored: " + response.body);
  rig.runtime.tick(1000, true);
  check(rig.probes() == 1 && !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")"),
        "Voice connects and probes the microphone");
  response = rig.call("POST", "/api/v1/voice", R"({"wakeWord":true})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 &&
            !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")"),
        "switching the wake word keeps the connection");
  response = rig.call("POST", "/api/v1/voice", R"({"wakeSensitivity":"low"})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 && rig.runtime.wakeSensitivity() == tc002::wake::WakeSensitivity::Low &&
            !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")") &&
            has(rig.call("GET", "/api/v1/voice"), R"("wakeSensitivity":"low")"),
        "changing the sensitivity keeps it too");
  check(!rig.runtime.wakeCutoff() && has(rig.call("GET", "/api/v1/voice"), R"("wakeCutoff":null)"),
        "the wake word has no cutoff of its own at first");
  response = rig.call("POST", "/api/v1/voice", R"({"wakeCutoff":0.6})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 && rig.runtime.wakeCutoff() == 0.6f &&
            !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")") &&
            has(rig.call("GET", "/api/v1/voice"), R"("wakeCutoff":0.6)"),
        "a cutoff of its own keeps the connection and is shown");
  response = rig.call("POST", "/api/v1/voice", R"({"wakeCutoff":1.2})");
  check(sent(response) == 422 && has(response, R"("field":"wakeCutoff")") && rig.runtime.wakeCutoff() == 0.6f,
        "a cutoff out of range is refused: " + response.body);
  response = rig.call("POST", "/api/v1/voice", R"({"wakeCutoff":null})");
  check(sent(response) == 200 && !rig.runtime.wakeCutoff() &&
            has(rig.call("GET", "/api/v1/voice"), R"("wakeCutoff":null)"),
        "null removes it");
  check(has(rig.call("GET", "/api/v1/voice"), R"("earlyAnswer":true)"), "the answer plays while it loads at first");
  response = rig.call("POST", "/api/v1/voice", R"({"earlyAnswer":false})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 && !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")") &&
            has(rig.call("GET", "/api/v1/voice"), R"("earlyAnswer":false)"),
        "switching that off keeps the connection and is shown");
  response = rig.call("POST", "/api/v1/voice", R"({"earlyAnswer":"off"})");
  check(sent(response) == 422 && has(response, R"("field":"earlyAnswer")"), "it takes only true or false: " + response.body);
  check(has(rig.call("GET", "/api/v1/voice"), R"("reportExchanges":false)"),
        "nothing is reported at first");
  response = rig.call("POST", "/api/v1/voice", R"({"reportExchanges":true})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 && !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")") &&
            has(rig.call("GET", "/api/v1/voice"), R"("reportExchanges":true)") &&
            rig.runtime.config().get().reportExchanges,
        "switching the report on keeps the connection and is shown");
  response = rig.call("POST", "/api/v1/voice", R"({"reportExchanges":"off"})");
  check(sent(response) == 422 && has(response, R"("field":"reportExchanges")") &&
            rig.runtime.config().get().reportExchanges,
        "the report takes only true or false: " + response.body);
  check(has(rig.call("GET", "/api/v1/voice"), R"("listenAfterAgent":false)") &&
            !rig.runtime.session().listenAfterAgent(),
        "the clock listens again after the agent only when it asks, at first");
  response = rig.call("POST", "/api/v1/voice", R"({"listenAfterAgent":true})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 && !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")") &&
            has(rig.call("GET", "/api/v1/voice"), R"("listenAfterAgent":true)") &&
            rig.runtime.session().listenAfterAgent(),
        "switching that on keeps the connection, is shown and reaches the session");
  response = rig.call("POST", "/api/v1/voice", R"({"listenAfterAgent":"off"})");
  check(sent(response) == 422 && has(response, R"("field":"listenAfterAgent")") &&
            rig.runtime.session().listenAfterAgent(),
        "it takes only true or false as well: " + response.body);
  using tc002::voice::Look;
  check(has(rig.call("GET", "/api/v1/voice"), R"("look":"house")") && rig.runtime.overlay().look() == Look::House,
        "the clock shows the Home Assistant house at first");
  response = rig.call("POST", "/api/v1/voice", R"({"look":"eyes"})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 && !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")") &&
            has(rig.call("GET", "/api/v1/voice"), R"("look":"eyes")") && rig.runtime.overlay().look() == Look::Eyes,
        "choosing the eyes keeps the connection, is shown and reaches the overlay");
  for (const char* bad : {R"({"look":"blue"})", R"({"look":5})"}) {
    response = rig.call("POST", "/api/v1/voice", bad);
    check(sent(response) == 422 && has(response, R"("field":"look")") && rig.runtime.overlay().look() == Look::Eyes,
          "a look it does not know is refused: " + response.body);
  }
  check(Rig(root, true).runtime.overlay().look() == Look::Eyes, "a clock that starts again shows the eyes at once");
  check(has(rig.call("GET", "/api/v1/voice"), R"("wakeInterrupts":true)") && rig.runtime.wakeInterrupts(),
        "the wake word stops the answer at first");
  response = rig.call("POST", "/api/v1/voice", R"({"wakeInterrupts":false})");
  rig.runtime.tick(1001, true);
  check(sent(response) == 200 && rig.probes() == 1 && !has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")") &&
            has(rig.call("GET", "/api/v1/voice"), R"("wakeInterrupts":false)") && !rig.runtime.wakeInterrupts(),
        "switching that off keeps the connection and is shown");
  response = rig.call("POST", "/api/v1/voice", R"({"wakeInterrupts":1})");
  check(sent(response) == 422 && has(response, R"("field":"wakeInterrupts")"),
        "it takes only true or false too: " + response.body);
  response = rig.call("POST", "/api/v1/voice", R"({"wakeSensitivity":"loud"})");
  check(sent(response) == 422 && has(response, R"("field":"wakeSensitivity")"), "an unknown level is refused: " + response.body);
  response = rig.call("POST", "/api/v1/voice", R"({"pipeline":"p"})");
  check(sent(response) == 200 && has(rig.call("GET", "/api/v1/voice"), R"("state":"offline")"),
        "any other change drops it");
  rig.runtime.tick(1002, true);
  check(rig.probes() == 2, "and connects again at once");
  response = rig.call("POST", "/api/v1/voice", R"({"wakeWord":true})", false);
  check(sent(response) == 403 && has(response, "forbiddenOrigin"), "settings need X-Awtrix-Voice too");
}

// The wake word stops only an answer: while Voice connects or waits, there is none, and the knob's
// short press changes nothing either.
void onlyAnAnswerStops(const fs::path& root) {
  Rig rig(root, true);
  require(sent(rig.call("POST", "/api/v1/voice",
                        R"({"url":"http://127.0.0.1:1","token":"secret","enabled":true,"wakeWord":true})")) == 200,
          "Home Assistant with the wake word is chosen");
  rig.runtime.tick(1000, true);
  const auto state = rig.runtime.session().state();
  check(rig.probes() == 1 && !rig.runtime.interruptible() && !rig.runtime.interrupt(1001, {}),
        "while Voice connects there is no answer to stop");
  rig.runtime.press(1002);
  check(rig.runtime.session().state() == state && !rig.runtime.busy() && rig.probes() == 1,
        "and a press of the knob leaves the connection alone");
}

}

// The answer shows once it is heard, also while Home Assistant still processes: while it loads the
// clock goes on thinking, also when Home Assistant already did what was asked.
void theAnswerShowsOnceItIsHeard() {
  using Phase = tc002::voice::VoiceOverlay::Phase;
  using State = tc002::voice::AssistSession::State;
  check(VoiceRuntime::phaseFor(false, false, State::Speaking, false) == Phase::Processing,
        "an answer that still loads keeps the clock thinking");
  check(VoiceRuntime::phaseFor(false, false, State::Speaking, true) == Phase::Speaking,
        "an answer that is heard shows the answer");
  check(VoiceRuntime::phaseFor(false, false, State::Processing, false) == Phase::Processing,
        "thinking stays thinking");
  check(VoiceRuntime::phaseFor(false, false, State::Processing, true) == Phase::Speaking,
        "an answer heard while Home Assistant still processes shows the answer");
  check(VoiceRuntime::phaseFor(false, false, State::Listening, false) == Phase::Listening,
        "a question back listens");
  check(VoiceRuntime::phaseFor(true, false, State::Speaking, true) == Phase::Error,
        "an error wins over the answer");
  check(VoiceRuntime::phaseFor(false, true, State::Ready, false) == Phase::Starting,
        "a start that waits for the speaker shows the start");
}

// Only an MP3 plays while it loads, and only with the setting on.
void onlyAnMp3PlaysWhileItLoads() {
  using Answer = tc002::voice::AssistSession::Answer;
  check(VoiceRuntime::playsWhileLoading(true, Answer{"/api/tts_proxy/a.mp3", "audio/mpeg", true}),
        "an MP3 by its type");
  check(VoiceRuntime::playsWhileLoading(true, Answer{"/api/tts_proxy/a", "audio/mp3", false}), "also named audio/mp3");
  check(VoiceRuntime::playsWhileLoading(true, Answer{"/api/tts_proxy/a.mp3?x=1", "", false}),
        "an MP3 by its name when Home Assistant names no type");
  check(!VoiceRuntime::playsWhileLoading(false, Answer{"/api/tts_proxy/a.mp3", "audio/mpeg", true}),
        "not with the setting off");
  check(!VoiceRuntime::playsWhileLoading(true, Answer{"/api/tts_proxy/a.wav", "audio/wav", false}) &&
            !VoiceRuntime::playsWhileLoading(true, Answer{"/api/tts_proxy/a.mp3", "audio/flac", false}) &&
            !VoiceRuntime::playsWhileLoading(true, Answer{"/api/tts_proxy/a.wav", "", false}) &&
            !VoiceRuntime::playsWhileLoading(true, Answer{"/api/tts_proxy/mp3", "", false}),
        "any other answer loads in full first");
  const auto normal = VoiceRuntime::waitFor(Answer{"/api/tts_proxy/a.mp3", "audio/mpeg", false});
  check(normal.timeoutMs == 0 && normal.quietSec == 0, "an answer from tts-end keeps the download's limits");
  const auto early = VoiceRuntime::waitFor(Answer{"/api/tts_proxy/a.mp3", "audio/mpeg", true});
  check(early.timeoutMs == 60000 && early.quietSec == 30,
        "an early answer may go quiet while the agent runs a tool, as long as the clock waits for an answer");
}

int main() {
  char name[] = "/tmp/voice-runtime-test-XXXXXX";
  require(::mkdtemp(name) != nullptr, "a test folder");
  const fs::path root = name;
  startFromTheApi(root / "api");
  settingsAnswer(root / "get");
  aLostMicrophoneIsReported(root / "lost");
  offConnectsNothing(root / "off");
  statusNamesTheChosenAssistant(root / "status");
  wakeWordKeepsTheConnection(root / "post");
  onlyAnAnswerStops(root / "stop");
  theAnswerShowsOnceItIsHeard();
  onlyAnMp3PlaysWhileItLoads();
  theToneIsWrittenOnceAndPlayed(root / "tone");
  fs::remove_all(root);
  return awtrix::test::finish("tc002-voice-runtime");
}
