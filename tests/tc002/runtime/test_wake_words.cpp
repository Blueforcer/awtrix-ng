#include "../../support.h"
// The clock's wake word as files: the release's model, or one model the owner uploaded in its place,
// kept with its settings so that it outlives an update, and refused whole when it is damaged.
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "platform/linux/host/vendor/httplib.h"
#include "platform/tc002/wake/ModelFiles.h"
#include "platform/tc002/wake/WakeWords.h"

using namespace awtrix;
using awtrix::test::check;
using awtrix::test::require;
using tc002::wake::WakeWords;

namespace {
namespace fs = std::filesystem;

std::string readBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

void writeBytes(const fs::path& path, const std::string& bytes) {
  std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct Shipped {
  std::string model, settings;
  // The digest the release's settings name, as its manifest was written.
  std::string digest() const {
    const auto key = settings.find("\"SHA256\"");
    const auto open = settings.find('"', settings.find(':', key) + 1);
    return settings.substr(open + 1, 64);
  }
};

// The micro block of an ESPHome manifest as microWakeWord training writes it.
const std::string kMicro =
    R"({"probability_cutoff":0.97,"feature_step_size":10,"sliding_window_size":5,"tensor_arena_size":30000,)"
    R"("minimum_esphome_version":"2024.7.0"})";

std::string manifest(const std::string& word, const std::string& micro = kMicro) {
  return R"({"type":"micro","wake_word":)" + word +
         R"(,"author":"test","website":"","model":"hey_mycroft.tflite","trained_languages":["en"],"version":2,)"
         R"("micro":)" +
         micro + "}";
}

struct Part {
  std::string name, content, filename;
};

std::vector<Part> upload(const std::string& model, const std::string& settings,
                         const std::string& filename = "hey_mycroft.tflite") {
  return {{"model", model, filename}, {"settings", settings, "hey_mycroft.json"}};
}

int status(const httplib::Response& response) { return response.status == -1 ? 200 : response.status; }

httplib::Response call(WakeWords& words, const std::string& method, const std::vector<Part>& parts = {},
                       bool own = true, const std::string& origin = "http://clock.local") {
  httplib::Request request;
  request.method = method;
  request.path = WakeWords::kPath;
  if (own) request.headers.emplace("X-Awtrix-Voice", "1");
  request.headers.emplace("Origin", origin);
  request.headers.emplace("Host", "clock.local");
  if (!parts.empty()) request.headers.emplace("Content-Type", "multipart/form-data; boundary=wake");
  for (const Part& part : parts)
    request.files.emplace(part.name,
                          httplib::MultipartFormData{part.name, part.content, part.filename, "application/octet-stream"});
  httplib::Response response;
  check(words.handle(request, response), "the route is the wake word's: " + method);
  check(response.get_header_value("Cache-Control") == "no-store", "never cached: " + method);
  return response;
}

struct Rig {
  fs::path folder, builtin, directory;
  std::vector<std::string> applied;
  WakeWords words;

  explicit Rig(const Shipped& shipped, uint64_t reserve = 0, const std::string& below = "wake-word")
      : folder(fs::temp_directory_path() / ("wake-words-" + std::to_string(::getpid()))),
        builtin(folder / "release" / "hey_awtrix.tflite"),
        directory(folder / below),
        words(builtin.string(), directory.string(), reserve,
              [this](const std::string& model) { applied.push_back(model); }) {
    fs::remove_all(folder);
    fs::create_directories(builtin.parent_path());
    writeBytes(builtin, shipped.model);
    writeBytes(builtinSettings(), shipped.settings);
  }
  ~Rig() { fs::remove_all(folder); }

  fs::path builtinSettings() const { return fs::path(builtin).replace_extension(".json"); }
  fs::path model() const { return directory / "wake.tflite"; }
  fs::path settings() const { return directory / "wake.json"; }
  httplib::Response call(const std::string& method, const std::vector<Part>& parts = {}, bool own = true,
                         const std::string& origin = "http://clock.local") {
    return ::call(words, method, parts, own, origin);
  }
  // The clock started again on the same files.
  WakeWords restarted() const {
    return WakeWords(builtin.string(), directory.string(), 0, [](const std::string&) {});
  }
};

std::string shown(const std::string& name, bool uploaded, std::size_t bytes, const std::string& error = "") {
  return R"({"name":")" + name + R"(","uploaded":)" + (uploaded ? "true" : "false") +
         R"(,"bytes":)" + std::to_string(bytes) + R"(,"maxBytes":524288,"error":")" + error;
}

void theReleasesWordCounts(const Shipped& shipped) {
  Rig rig(shipped);
  check(rig.words.load() == rig.builtin.string(), "without an upload the release's model is the one");
  check(rig.words.name() == "Hey Awtrix" && !rig.words.uploaded(),
        "named as the release's settings name it: " + rig.words.name());
  const auto answer = rig.call("GET", {}, false);
  check(status(answer) == 200 && has(answer.body, shown("Hey Awtrix", false, shipped.model.size()) + "\"}"),
        "showing it needs no marker: " + answer.body);
  check(!fs::exists(rig.directory) && rig.applied.empty(), "and changes nothing");

  writeBytes(rig.builtinSettings(), R"({"probability_cutoff":0.86,"sliding_window_size":3})");
  WakeWords unnamed = rig.restarted();
  unnamed.load();
  check(unnamed.name() == "hey_awtrix", "settings without a name: the model's file name, " + unnamed.name());

  WakeWords none("", rig.directory.string(), 0, [](const std::string&) {});
  check(none.load().empty() && none.name().empty(), "without a release's model and an upload there is none");
  WakeWords routeless(rig.builtin.string(), "", 0, [](const std::string&) {});
  httplib::Request request;
  request.method = "GET";
  request.path = WakeWords::kPath;
  httplib::Response response;
  check(routeless.load() == rig.builtin.string() && !routeless.handle(request, response),
        "without a folder for uploads there is the release's word and no route");
  request.path = "/api/v1/voice";
  check(!rig.words.handle(request, response), "other paths are not the wake word's");
}

void anUploadTakesItsPlace(const Shipped& shipped) {
  Rig rig(shipped);
  rig.words.load();
  const auto answer = rig.call("POST", upload(shipped.model, manifest(R"("Hey Mycroft")")));
  check(status(answer) == 200 && has(answer.body, shown("Hey Mycroft", true, shipped.model.size()) + "\"}"),
        "an ESPHome manifest and its model are taken: " + answer.body);
  check(rig.applied == std::vector<std::string>{rig.model().string()}, "the listener gets the new model");
  check(rig.words.name() == "Hey Mycroft" && rig.words.uploaded(), "the word is the upload's");
  check(readBytes(rig.model()) == shipped.model, "the model is kept as it was sent");
  const std::string kept = readBytes(rig.settings());
  check(has(kept, R"({"DisplayName":"Hey Mycroft","probability_cutoff":0.97,"sliding_window_size":5,"SizeBytes":)" +
                      std::to_string(shipped.model.size()) + R"(,"SHA256":")" + shipped.digest() + "\"}"),
        "its settings are kept as the release keeps its own: " + kept);
  check(test::privateMode(rig.directory, 0700) && test::privateMode(rig.model(), 0600) &&
            test::privateMode(rig.settings(), 0600),
        "in a private folder");
  tc002::wake::ModelFiles files;
  std::string error;
  check(tc002::wake::readModelFiles(rig.model().string(), files, error) && files.cutoff == 0.97 && files.window == 5,
        "the listener reads them: " + error);
  WakeWords again = rig.restarted();
  check(again.load() == rig.model().string() && again.name() == "Hey Mycroft" && again.uploaded(),
        "after a restart or an update the upload still counts");

  check(status(rig.call("POST", upload(shipped.model, shipped.settings))) == 200 &&
            rig.words.name() == "Hey Awtrix",
        "settings as the release writes them are taken, with their own digest");
  const std::string unnamed = R"({"probability_cutoff":0.9,"sliding_window_size":3})";
  check(status(rig.call("POST", upload(shipped.model, unnamed, "okay_nabu.tflite"))) == 200 &&
            rig.words.name() == "okay_nabu",
        "settings without a name: the model's file name, " + rig.words.name());
  rig.call("POST", upload(shipped.model, unnamed, "C:\\fakepath\\hey_jarvis.tflite"));
  check(rig.words.name() == "hey_jarvis", "without its folders: " + rig.words.name());
  rig.call("POST", upload(shipped.model, unnamed, ""));
  check(rig.words.name() == "Uploaded", "without a file name: " + rig.words.name());
  check(rig.applied.size() == 5 && rig.applied.back() == rig.model().string(), "each upload reaches the listener");
}

void whatDoesNotFitIsRefused(const Shipped& shipped) {
  Rig rig(shipped);
  rig.words.load();
  require(status(rig.call("POST", upload(shipped.model, manifest(R"("Hey Mycroft")")))) == 200, "a first upload");
  const std::string model = readBytes(rig.model()), settings = readBytes(rig.settings());
  const auto refused = [&rig](const std::vector<Part>& parts, const std::string& reason, const std::string& what) {
    const auto answer = rig.call("POST", parts);
    check(status(answer) == 400 && has(answer.body, "\"validationFailed\"") && has(answer.body, reason),
          what + ": " + answer.body);
  };
  const std::string fits = manifest(R"("Hey Mycroft")");
  refused(upload("not a model", fits), "model: ", "a file that is no model");
  refused(upload("", fits), "model: a model has 1..524288 bytes", "an empty model");
  refused(upload(std::string(tc002::wake::kMaxModelBytes + 1, '\0'), fits), "1..524288 bytes", "a model over 512 KiB");
  refused(upload(shipped.model, "not json"), "settings: not a JSON object of at most 4096 bytes", "settings that are no JSON");
  refused(upload(shipped.model, "[0.97,5]"), "settings: not a JSON object", "settings that are no object");
  refused(upload(shipped.model, manifest('"' + std::string(4096, 'x') + '"')), "at most 4096 bytes",
          "settings over 4 KiB");
  refused(upload(shipped.model, R"({"wake_word":"Hey Mycroft"})"), "needs probability_cutoff and sliding_window_size",
          "settings without cutoff and window");
  refused(upload(shipped.model, manifest(R"("Hey Mycroft")", R"({"probability_cutoff":0.97,"sliding_window_size":5,"feature_step_size":20})")),
          "feature_step_size must be 10", "a model on another feature step");
  refused(upload(shipped.model, manifest(R"("Hey Mycroft")", R"({"probability_cutoff":0.97,"sliding_window_size":0})")),
          "settings: the window must be within 1..64", "a window of 0");
  refused(upload(shipped.model, manifest(R"("Hey Mycroft")", R"({"probability_cutoff":1.5,"sliding_window_size":5})")),
          "cutoff", "a cutoff above 1");
  refused(upload(shipped.model, manifest(R"("")")), "wake_word must be text of 1..64 bytes", "an empty name");
  refused(upload(shipped.model, manifest('"' + std::string(65, 'x') + '"')), "wake_word must be text of 1..64 bytes",
          "a name over 64 bytes");
  refused(upload(shipped.model, manifest("7")), "wake_word must be text", "a name that is no text");
  refused(upload(shipped.model, R"({"DisplayName":["Hey"],"probability_cutoff":0.9,"sliding_window_size":3})"),
          "DisplayName must be text", "a display name that is no text");
  std::string other = shipped.model;
  other[other.size() / 2] = static_cast<char>(other[other.size() / 2] ^ 1);
  refused(upload(other, shipped.settings), "settings: SHA256 does not match the model",
          "settings that name the digest of another model");
  refused({{"model", shipped.model, "hey_mycroft.tflite"}}, "the form needs the files model and settings",
          "a model without settings");
  refused({{"settings", fits, "hey_mycroft.json"}}, "the form needs the files model and settings",
          "settings without a model");
  refused({}, "the form needs the files model and settings", "no form");
  check(readBytes(rig.model()) == model && readBytes(rig.settings()) == settings && rig.applied.size() == 1 &&
            rig.words.name() == "Hey Mycroft" && rig.words.uploaded(),
        "a refused upload changes nothing");
}

void onlyTheClocksOwnPageChangesIt(const Shipped& shipped) {
  Rig rig(shipped);
  rig.words.load();
  const auto parts = upload(shipped.model, manifest(R"("Hey Mycroft")"));
  const auto unmarked = rig.call("POST", parts, false);
  check(status(unmarked) == 403 && has(unmarked.body, "forbiddenOrigin"),
        "an upload without the voice marker is refused: " + unmarked.body);
  check(status(rig.call("POST", parts, true, "http://elsewhere.example")) == 403, "so is one from another page");
  check(status(rig.call("DELETE", {}, false)) == 403, "and removing the word without the marker");
  check(!fs::exists(rig.directory) && rig.applied.empty(), "nothing was written");
  const auto other = rig.call("PUT", parts);
  check(status(other) == 405 && has(other.body, "allowed: GET, POST, DELETE"), "other methods: " + other.body);
}

void removingItBringsTheReleasesBack(const Shipped& shipped) {
  Rig rig(shipped);
  rig.words.load();
  require(status(rig.call("POST", upload(shipped.model, manifest(R"("Hey Mycroft")")))) == 200, "a first upload");
  const auto removed = rig.call("DELETE");
  check(status(removed) == 200 && has(removed.body, shown("Hey Awtrix", false, shipped.model.size()) + "\"}"),
        "removed, the release's word counts: " + removed.body);
  check(!fs::exists(rig.model()) && !fs::exists(rig.settings()), "its files are gone");
  check(rig.applied.size() == 2 && rig.applied.back() == rig.builtin.string(), "the listener gets the release's model");
  check(status(rig.call("DELETE")) == 200 && rig.applied.size() == 2,
        "removing it again does no harm, and the listener keeps its model");
  check(rig.restarted().load() == rig.builtin.string(), "and after a restart the release's word counts");
}

void aDamagedUploadIsRefusedAtTheStart(const Shipped& shipped) {
  Rig rig(shipped);
  rig.words.load();
  require(status(rig.call("POST", upload(shipped.model, manifest(R"("Hey Mycroft")")))) == 200, "a first upload");
  const std::string model = readBytes(rig.model()), settings = readBytes(rig.settings());
  const auto damaged = [&rig](const std::string& reason, const std::string& what) {
    WakeWords again = rig.restarted();
    const std::string path = again.load();
    const auto answer = call(again, "GET");
    check(path == rig.builtin.string() && !again.uploaded() && again.name() == "Hey Awtrix" &&
              has(answer.body, shown("Hey Awtrix", false, readBytes(rig.builtin).size(), "")) &&
              has(answer.body, reason),
          what + ": " + answer.body);
  };
  std::string other = model;
  other[other.size() / 2] = static_cast<char>(other[other.size() / 2] ^ 1);
  writeBytes(rig.model(), other);
  damaged("wake.tflite does not belong to wake.json, upload the wake word again",
          "a model that changed after the upload");
  writeBytes(rig.model(), model);
  fs::remove(rig.settings());
  damaged("cannot read " + rig.settings().string(), "a model without its settings");
  writeBytes(rig.settings(), settings);
  fs::remove(rig.model());
  damaged("cannot read " + rig.model().string(), "settings without their model");
  writeBytes(rig.model(), model);
  writeBytes(rig.settings(), "{");
  damaged("does not belong to", "settings that are cut off");

  writeBytes(rig.settings(), settings);
  WakeWords again = rig.restarted();
  require(again.load() == rig.model().string(), "the whole upload counts again");
  check(again.refuse("the listener cannot open it") == rig.builtin.string() && !again.uploaded() &&
            again.name() == "Hey Awtrix",
        "a model the listener cannot open gives way to the release's");
  check(has(call(again, "GET").body, R"("error":"the listener cannot open it")"), "and the reason is shown");
  const auto removed = call(again, "DELETE");
  check(status(removed) == 200 && has(removed.body, R"("error":"")") && !fs::exists(rig.model()),
        "removing the upload clears the reason: " + removed.body);
}

void aWriteThatFailsLeavesNoHalfUpload(const Shipped& shipped) {
  const auto parts = upload(shipped.model, manifest(R"("Hey Mycroft")"));
  {
    Rig full(shipped, uint64_t{1} << 62);
    full.words.load();
    const auto answer = full.call("POST", parts);
    check(status(answer) == 507 && has(answer.body, "insufficientStorage") && has(answer.body, "not enough free storage"),
          "without room for the upload and the reserve: " + answer.body);
    check(!fs::exists(full.model()) && !fs::exists(full.settings()) && full.applied.empty(), "nothing is written");
  }
  {
    Rig orphan(shipped, 0, "missing/wake-word");
    orphan.words.load();
    const auto answer = orphan.call("POST", parts);
    check(status(answer) == 500 && has(answer.body, "internalError") && has(answer.body, "cannot create"),
          "a folder it cannot create: " + answer.body);
  }
  Rig rig(shipped);
  rig.words.load();
  require(status(rig.call("POST", parts)) == 200, "a first upload");
  fs::remove(rig.settings());
  fs::create_directories(rig.settings() / "in the way");
  const auto answer = rig.call("POST", upload(shipped.model, manifest(R"("Hey Jarvis")")));
  check(status(answer) == 507 && has(answer.body, "write failed"), "settings that cannot be written: " + answer.body);
  check(!fs::exists(rig.model()) && !rig.words.uploaded() && rig.words.name() == "Hey Awtrix" &&
            rig.applied.back() == rig.builtin.string(),
        "take the new model with them, and the release's word counts");
  check(has(call(rig.words, "GET").body, R"("error":"write failed)"), "with the reason shown");
  fs::remove_all(rig.settings());
}

void aFactoryResetRemovesIt(const Shipped& shipped) {
  Rig rig(shipped);
  rig.words.load();
  require(status(rig.call("POST", upload(shipped.model, manifest(R"("Hey Mycroft")")))) == 200, "a first upload");
  check(rig.words.erase() && !fs::exists(rig.directory), "a factory reset removes the upload and its folder");
  check(rig.applied.back() == rig.builtin.string() && !rig.words.uploaded() && rig.words.name() == "Hey Awtrix",
        "and the release's word counts");
  check(rig.words.erase(), "with nothing left to remove it succeeds too");
  WakeWords routeless(rig.builtin.string(), "", 0, [](const std::string&) {});
  check(routeless.erase(), "without a folder for uploads there is nothing to remove");
}

}

int main(int argc, char** argv) {
  require(argc == 2, "usage: tc002-wake-words-test <shipped wake word model>");
  const fs::path model = argv[1];
  const Shipped shipped{readBytes(model), readBytes(fs::path(model).replace_extension(".json"))};
  require(!shipped.model.empty() && !shipped.settings.empty(), "the release's model and settings");
  theReleasesWordCounts(shipped);
  anUploadTakesItsPlace(shipped);
  whatDoesNotFitIsRefused(shipped);
  onlyTheClocksOwnPageChangesIt(shipped);
  removingItBringsTheReleasesBack(shipped);
  aDamagedUploadIsRefusedAtTheStart(shipped);
  aWriteThatFailsLeavesNoHalfUpload(shipped);
  aFactoryResetRemovesIt(shipped);
  return awtrix::test::finish("wake words");
}
