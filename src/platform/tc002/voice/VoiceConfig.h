#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "platform/tc002/voice/WebSocket.h"
#include "platform/tc002/wake/WakeSensitivity.h"

namespace awtrix::tc002::voice {
constexpr std::string_view kAssistantOff = "off", kHomeAssistant = "ha", kAssistantAppPrefix = "app:";
// How the clock confirms a command Home Assistant carried out itself: with the spoken answer, a
// short tone instead, or the tone only when all the command switched lies in the chosen areas.
enum class Confirm { Speech, Tone, Areas };
const char* confirmName(Confirm confirm);
bool parseConfirm(std::string_view text, Confirm& out);
// What the clock shows while Home Assistant listens, thinks and answers: the house of the Home
// Assistant logo, which wakes up into a face, or two warm eyes.
enum class Look { House, Eyes };
const char* lookName(Look look);
bool parseLook(std::string_view text, Look& out);
// The chosen areas: at most kMaxConfirmAreas of Home Assistant's area ids, each at most
// kMaxAreaIdBytes long.
constexpr std::size_t kMaxConfirmAreas = 32, kMaxAreaIdBytes = 64;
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
  // Each question and its answer also go out over MQTT, for a log in Home Assistant. Off by default:
  // anyone who reads the broker would see what someone asked.
  bool reportExchanges = false;
  // Listen again after every answer of the conversation agent, also one that asks nothing. Off by
  // default: talk in the room would reach the agent unless Home Assistant pauses the media.
  bool listenAfterAgent = false;
  Look look = Look::House;
  Confirm confirm = Confirm::Speech;
  // Home Assistant's area ids for Confirm::Areas, without repeats.
  std::vector<std::string> confirmAreas{};
};
// Whether only settings changed that keep the connection: the wake word's, earlyAnswer,
// reportExchanges, listenAfterAgent and look. Not the confirmation: its areas load on connecting.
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
