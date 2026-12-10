#include "platform/tc002/wake/WakeWords.h"

#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstring>
#include <utility>

#include "core/api/ApiRouter.h"
#include "core/api/JsonReader.h"
#include "core/api/JsonWriter.h"
#include "platform/linux/host/OwnPage.h"
#include "platform/linux/host/vendor/httplib.h"
#include "platform/posix/Digest.h"
#include "platform/posix/Files.h"
#include "platform/tc002/wake/ModelFiles.h"
#include "platform/tc002/wake/WakeDetector.h"
#include "system/Log.h"

namespace awtrix::tc002::wake {
namespace {

// The voice routes' marker: only the clock's own page changes what starts the assistant.
constexpr const char* kMarker = "X-Awtrix-Voice";
constexpr const char* kUploadedName = "Uploaded";

void sendError(httplib::Response& res, int status, const char* code, const std::string& message) {
  res.status = status;
  res.set_content(api::errorJson(code, message, {}), "application/json");
}

uint64_t fileBytes(const std::string& path) {
  struct stat info{};
  return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) ? static_cast<uint64_t>(info.st_size) : 0;
}

bool exists(const std::string& path) {
  struct stat info{};
  return ::lstat(path.c_str(), &info) == 0;
}

std::string settingsOf(const std::string& modelPath) {
  const auto dot = modelPath.rfind('.');
  return (dot == std::string::npos ? modelPath : modelPath.substr(0, dot)) + ".json";
}

// A file's name without its folders and extension.
std::string stem(const std::string& path) {
  const auto slash = path.find_last_of("/\\");
  std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  const auto dot = name.rfind('.');
  if (dot != std::string::npos && dot > 0) name.resize(dot);
  return name;
}

// The word as its settings name it: wake_word in an ESPHome manifest, DisplayName in the release's.
// "" when they name none; false for a name that is not 1 to 64 bytes of text.
bool nameIn(std::string_view settings, std::string& name, std::string& error) {
  const api::JsonReader root(settings);
  for (const char* key : {"wake_word", "DisplayName"}) {
    const api::JsonReader member = api::memberValue(root, key);
    if (!api::present(member)) continue;
    name.clear();
    if (!member.appendString(name) || name.empty() || name.size() > WakeWords::kMaxNameBytes) {
      error = std::string(key) + " must be text of 1.." + std::to_string(WakeWords::kMaxNameBytes) + " bytes";
      return false;
    }
    return true;
  }
  name.clear();
  return true;
}

// Settings that name the model's digest, as the release's do, name the model sent with them.
bool digestFits(std::string_view settings, const std::string& digest) {
  const api::JsonReader member = api::memberValue(api::JsonReader(settings), "SHA256");
  if (!api::present(member)) return true;
  std::string named;
  if (!member.appendString(named)) return false;
  for (char& c : named) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return named == digest;
}

}

WakeWords::WakeWords(std::string builtinPath, std::string directory, uint64_t reserveBytes, Apply apply)
    : builtinPath_(std::move(builtinPath)), directory_(std::move(directory)), reserveBytes_(reserveBytes),
      apply_(std::move(apply)) {}

std::string WakeWords::modelPath() const { return directory_ + "/wake.tflite"; }
std::string WakeWords::settingsPath() const { return directory_ + "/wake.json"; }

// The listener's checks on bytes in memory, and the settings as stored: what the listener reads,
// the name and the model's digest, so a model and settings that do not match are refused at boot.
bool WakeWords::check(std::string_view model, std::string_view settings, const std::string& modelWhere,
                      const std::string& settingsWhere, const std::string& fallbackName, Upload& out,
                      std::string& error) {
  if (model.empty() || model.size() > kMaxModelBytes) {
    error = modelWhere + ": a model has 1.." + std::to_string(kMaxModelBytes) + " bytes";
    return false;
  }
  if (settings.empty() || settings.size() > kMaxSettingsBytes || !api::isWellFormed(settings) ||
      !api::JsonReader(settings).isObject()) {
    error = settingsWhere + ": not a JSON object of at most " + std::to_string(kMaxSettingsBytes) + " bytes";
    return false;
  }
  double cutoff = 0;
  std::size_t window = 0;
  if (!parseModelSettings(settings, settingsWhere, cutoff, window, error)) return false;
  std::string name;
  if (!nameIn(settings, name, error)) {
    error = settingsWhere + ": " + error;
    return false;
  }
  const std::string digest = posix::sha256Hex(model);
  if (!digestFits(settings, digest)) {
    error = settingsWhere + ": SHA256 does not match the model";
    return false;
  }
  WakeDetector detector;
  if (!detector.load(model, error)) {
    error = modelWhere + ": " + error;
    return false;
  }
  if (!detector.configure({static_cast<float>(cutoff), window, 0, 0}, error)) {
    error = settingsWhere + ": " + error;
    return false;
  }
  out.name = name.empty() ? fallbackName : name;
  out.settings.clear();
  api::JsonWriter writer(out.settings);
  writer.beginObject()
      .member("DisplayName", out.name)
      .member("probability_cutoff", cutoff)
      .member("sliding_window_size", static_cast<unsigned long long>(window))
      .member("SizeBytes", static_cast<unsigned long long>(model.size()))
      .member("SHA256", digest)
      .endObject();
  return true;
}

bool WakeWords::readStored(Active& out, std::string& error) const {
  std::string settings;
  if (!posix::readText(settingsPath(), settings, kMaxSettingsBytes)) {
    error = "cannot read " + settingsPath();
    return false;
  }
  const posix::MappedFile model(modelPath(), kMaxModelBytes);
  if (!model.valid()) {
    error = "cannot read " + modelPath();
    return false;
  }
  if (api::memberText(settings, "SHA256", 64) != posix::sha256Hex(model.bytes())) {
    error = "wake.tflite does not belong to wake.json, upload the wake word again";
    return false;
  }
  Upload checked;
  if (!check(model.bytes(), settings, modelPath(), settingsPath(), kUploadedName, checked, error)) return false;
  out = {modelPath(), checked.name, model.bytes().size(), true};
  return true;
}

WakeWords::Active WakeWords::builtin() const {
  Active out;
  if (builtinPath_.empty()) return out;
  out.path = builtinPath_;
  out.bytes = static_cast<std::size_t>(fileBytes(builtinPath_));
  std::string settings, error;
  if (posix::readText(settingsOf(builtinPath_), settings, kMaxSettingsBytes)) nameIn(settings, out.name, error);
  if (out.name.empty()) out.name = stem(builtinPath_);
  return out;
}

void WakeWords::set(Active next, std::string problem) {
  std::lock_guard<std::mutex> lock(mutex_);
  active_ = std::move(next);
  problem_ = std::move(problem);
}

std::string WakeWords::load() {
  std::string error;
  if (!directory_.empty() && (exists(modelPath()) || exists(settingsPath()))) {
    Active stored;
    if (readStored(stored, error)) {
      set(std::move(stored), {});
      return modelPath();
    }
    logf("wake word: %s; the release's word counts", error.c_str());
  }
  Active next = builtin();
  std::string path = next.path;
  set(std::move(next), std::move(error));
  return path;
}

std::string WakeWords::refuse(const std::string& error) {
  logf("wake word: %s; the release's word counts", error.c_str());
  Active next = builtin();
  std::string path = next.path;
  set(std::move(next), error);
  return path;
}

std::string WakeWords::name() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return active_.name;
}

bool WakeWords::uploaded() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return active_.uploaded;
}

bool WakeWords::install(const std::string& model, const std::string& settings, const std::string& modelName,
                        int& status, std::string& error) {
  status = 400;
  const std::string fallback = stem(modelName);
  Upload upload;
  if (!check(model, settings, "model", "settings",
             fallback.empty() || fallback.size() > kMaxNameBytes ? std::string(kUploadedName) : fallback, upload,
             error))
    return false;
  if (!posix::ensurePrivateDirectory(directory_)) {
    status = 500;
    error = "cannot create " + directory_ + ": " + std::strerror(errno);
    return false;
  }
  struct statvfs fs{};
  if (::statvfs(directory_.c_str(), &fs) == 0) {
    const uint64_t room = uint64_t{fs.f_bavail} * fs.f_frsize + fileBytes(modelPath()) + fileBytes(settingsPath());
    if (room < model.size() + upload.settings.size() + reserveBytes_) {
      status = 507;
      error = "not enough free storage";
      return false;
    }
  }
  // The model first, then the settings with its digest. If the settings fail, the model goes too
  // and the release's word counts: the old settings do not belong to the new model.
  if (!posix::replaceText(modelPath(), model)) {
    status = 507;
    error = std::string("write failed: ") + std::strerror(errno);
    return false;
  }
  if (!posix::replaceText(settingsPath(), upload.settings)) {
    status = 507;
    error = std::string("write failed: ") + std::strerror(errno);
    ::unlink(settingsPath().c_str());
    ::unlink(modelPath().c_str());
    Active next = builtin();
    const std::string path = next.path;
    set(std::move(next), error);
    apply_(path);
    return false;
  }
  set({modelPath(), upload.name, model.size(), true}, {});
  apply_(modelPath());
  return true;
}

bool WakeWords::remove(std::string& error) {
  // The settings first: a model without them is no upload.
  for (const std::string& path : {settingsPath(), modelPath()})
    if (::unlink(path.c_str()) != 0 && errno != ENOENT) {
      error = std::string("remove failed: ") + std::strerror(errno);
      return false;
    }
  // The listener changes model only when it heard with the upload.
  const bool listened = uploaded();
  Active next = builtin();
  const std::string path = next.path;
  set(std::move(next), {});
  if (listened) apply_(path);
  return true;
}

bool WakeWords::erase() {
  if (directory_.empty()) return true;
  std::lock_guard<std::mutex> lock(changeMutex_);
  std::string error;
  if (!remove(error)) {
    logf("wake word: %s", error.c_str());
    return false;
  }
  ::rmdir(directory_.c_str());
  return true;
}

std::string WakeWords::json() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string out;
  api::JsonWriter writer(out);
  writer.beginObject()
      .member("name", active_.name)
      .member("uploaded", active_.uploaded)
      .member("bytes", static_cast<unsigned long long>(active_.bytes))
      .member("maxBytes", static_cast<unsigned long long>(kMaxModelBytes))
      .member("error", problem_)
      .endObject();
  return out;
}

bool WakeWords::handle(const httplib::Request& req, httplib::Response& res) {
  if (directory_.empty() || req.path != kPath) return false;
  res.set_header("Cache-Control", "no-store");
  if (req.method == "GET") {
    res.set_content(json(), "application/json");
    return true;
  }
  if (req.method != "POST" && req.method != "DELETE") {
    sendError(res, 405, "methodNotAllowed", "allowed: GET, POST, DELETE");
    return true;
  }
  if (host::refuseForeign(req, res, kMarker)) return true;
  std::lock_guard<std::mutex> lock(changeMutex_);
  std::string error;
  if (req.method == "DELETE") {
    if (!remove(error)) {
      sendError(res, 500, "internalError", error);
      return true;
    }
    logf("wake word: back to the release's");
  } else {
    const httplib::MultipartFormData* model = nullptr;
    const httplib::MultipartFormData* settings = nullptr;
    if (req.is_multipart_form_data())
      for (const auto& part : req.files) {
        if (part.first == "model" && !model) model = &part.second;
        if (part.first == "settings" && !settings) settings = &part.second;
      }
    if (!model || !settings) {
      sendError(res, 400, "validationFailed", "the form needs the files model and settings");
      return true;
    }
    int status = 0;
    if (!install(model->content, settings->content, model->filename, status, error)) {
      sendError(res, status,
                status == 507 ? "insufficientStorage" : status == 400 ? "validationFailed" : "internalError", error);
      return true;
    }
    logf("wake word: %s installed, %zu bytes", name().c_str(), model->content.size());
  }
  res.set_content(json(), "application/json");
  return true;
}

}
