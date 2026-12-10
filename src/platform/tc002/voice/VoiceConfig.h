#pragma once
#include <optional>
#include <string>
#include <string_view>

#include "platform/tc002/voice/WebSocket.h"
#include "platform/tc002/wake/WakeSensitivity.h"

namespace awtrix::tc002::voice {
constexpr std::string_view kAssistantOff = "off", kHomeAssistant = "ha", kAssistantAppPrefix = "app:";
struct Config {
  bool wakeWord = false;
  std::string url, token, pipeline, device;
  std::string assistant{kAssistantOff};
  wake::WakeSensitivity wakeSensitivity = wake::WakeSensitivity::Normal;
  std::optional<double> wakeCutoff = std::nullopt;
  // The wake word, said while Home Assistant thinks or speaks, stops the answer and asks anew.
  bool wakeInterrupts = true;
  // An MP3 answer plays while it still loads, from as soon as Home Assistant begins to speak it.
  bool earlyAnswer = true;
};
// Whether only settings changed that keep the connection: the wake word's and earlyAnswer.
bool onlyWakeChanged(const Config& before, const Config& after);
// An origin only: credentials, paths, queries and fragments are rejected.
bool parseOrigin(std::string_view url, WebSocket::Endpoint& endpoint);
// Resolve a TTS URL without allowing another origin or a protocol-relative URL.
bool ttsTarget(const Config& config, std::string_view url, std::string& target);
class ConfigStore {
 public:
  explicit ConfigStore(std::string privateDirectory);
  bool load();
  // stored is false when the value was fine but could not be written.
  struct Rejection {
    bool stored = true;
    std::string field, message;
  };
  bool update(std::string_view json, Rejection& rejection);
  bool erase();
  std::string publicJson() const;
  const Config& get() const { return config_; }
  const std::string& assistantApp() const { return assistantApp_; }

 private:
  void replace(Config next);

  std::string directory_;
  Config config_;
  std::string assistantApp_;
};
}  // namespace awtrix::tc002::voice
