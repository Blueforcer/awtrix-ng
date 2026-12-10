#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

namespace httplib {
struct Request;
struct Response;
}

namespace awtrix::tc002::wake {

// The release's wake word or the one uploaded in its place: GET, POST and DELETE
// /api/v1/voice/wake-word show, replace and remove it; the listener takes it from its next stream.
class WakeWords {
 public:
  using Apply = std::function<void(const std::string& modelPath)>;
  // builtinPath is the release's model beside its settings, "" for none. An upload is kept in
  // directory as wake.tflite and wake.json. apply hands each new model on.
  WakeWords(std::string builtinPath, std::string directory, uint64_t reserveBytes, Apply apply);

  // The model to listen with: the upload while it is whole and usable, else the release's; "" without
  // either. Logs an upload it refuses.
  std::string load();
  // The listener could not open the upload after all: the release's model counts. Returns its path.
  std::string refuse(const std::string& error);
  bool handle(const httplib::Request& request, httplib::Response& response);
  // A factory reset: the upload goes, and the release's word counts.
  bool erase();

  std::string name() const;
  bool uploaded() const;

  static constexpr const char* kPath = "/api/v1/voice/wake-word";
  static constexpr std::size_t kMaxNameBytes = 64;

 private:
  struct Active {
    std::string path, name;
    std::size_t bytes = 0;
    bool uploaded = false;
  };
  struct Upload {
    std::string name, settings;
  };

  static bool check(std::string_view model, std::string_view settings, const std::string& modelWhere,
                    const std::string& settingsWhere, const std::string& fallbackName, Upload& out,
                    std::string& error);
  bool readStored(Active& out, std::string& error) const;
  Active builtin() const;
  bool install(const std::string& model, const std::string& settings, const std::string& modelName, int& status,
               std::string& error);
  bool remove(std::string& error);
  void set(Active next, std::string problem);
  std::string json() const;
  std::string modelPath() const;
  std::string settingsPath() const;

  const std::string builtinPath_, directory_;
  const uint64_t reserveBytes_;
  const Apply apply_;
  mutable std::mutex mutex_;
  std::mutex changeMutex_;  // one POST or DELETE at a time
  Active active_;
  std::string problem_;
};

}
