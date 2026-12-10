#pragma once
#include <string>
#include <string_view>

#include "platform/linux/net/FileDownload.h"
#include "platform/posix/Hold.h"
#include "platform/tc002/voice/AssistSession.h"
#include "platform/tc002/voice/AssistantRouter.h"
#include "platform/tc002/voice/VoiceOverlay.h"
#include "platform/tc002/voice/VoiceSpeaker.h"
namespace awtrix::tc002::voice {
class VoiceRuntime : public AssistantRouter::Voice {
 public:
  // startFrom sets where the microphone's next start begins, as MicrophoneHub::Consumer::startFrom.
  VoiceRuntime(std::string directory, VoiceSpeaker& speaker, MicrophonePort microphone,
               std::function<void(MicrophoneMark)> startFrom = {});
  ~VoiceRuntime() override;
  void tick(int64_t now, bool allowed);
  bool begin(int64_t now, MicrophoneMark from) override;
  void endInput(int64_t now);
  void receive(const StreamEvent& event, int64_t now);
  void cancel();
  bool eraseConfig() {
    cancel();
    return config_.erase();
  }
  bool off() const override { return config_.get().assistant == kAssistantOff; }
  bool homeAssistant() const override { return config_.get().assistant == kHomeAssistant; }
  const std::string& assistantApp() const override { return config_.assistantApp(); }
  // Off means the knob's long press does nothing: no session is started.
  bool ready() const override {
    return homeAssistant() && !pendingStart_ && !errorFeedback_ && session_.ready();
  }
  bool wakeWord() const override { return config_.get().wakeWord; }
  wake::WakeSensitivity wakeSensitivity() const override { return config_.get().wakeSensitivity; }
  std::optional<float> wakeCutoff() const override {
    const std::optional<double>& cutoff = config_.get().wakeCutoff;
    return cutoff ? std::optional<float>(static_cast<float>(*cutoff)) : std::nullopt;
  }
  bool busy() const override {
    return pendingStart_ || errorFeedback_ || session_.busy();
  }
  bool starting() const override { return pendingStart_ || session_.starting(); }
  void draw(Canvas& canvas, int64_t now);
  // The overlay's phase. The answer shows once it is heard, also while Home Assistant processes:
  // before that the clock still thinks, also when Home Assistant already did what was asked.
  static VoiceOverlay::Phase phaseFor(bool errorFeedback, bool pendingStart, AssistSession::State state,
                                      bool answerHeard);
  // Whether an answer plays while it loads: with the setting on, and only an MP3 (by Home
  // Assistant's type, or by the file's name when it names none).
  static bool playsWhileLoading(bool earlyAnswer, const AssistSession::Answer& answer);
  // How long an answer's download may wait for Home Assistant: an early answer goes quiet while the
  // agent runs a tool, so it gets the session's limits; any other keeps the download's own.
  static constexpr int64_t kEarlyAnswerMs = 60000;
  static constexpr int kEarlyQuietSec = 30;
  static net::FileDownload::Wait waitFor(const AssistSession::Answer& answer);
  const ConfigStore& config() const { return config_; }
  const AssistSession& session() const { return session_; }
  bool loaded() const { return loaded_; }
  bool updateConfig(std::string_view json, ConfigStore::Rejection& rejection);

 private:
  void connectIfDue(const Config& config, int64_t now);
  void pumpSocket(int64_t now);
  void startPending(int64_t now);
  bool speak(const AssistSession::Answer& answer);
  void pollDownload(int64_t now);
  void finishPlayback(int64_t now);
  void releaseVoiceChannel(int64_t now);
  void removePlaybackFile();
  void stopSpeaker();
  ConfigStore config_;
  VoiceSpeaker& speaker_;
  std::function<void(MicrophoneMark)> startFrom_;
  MicrophoneMark from_;
  WebSocket socket_;
  net::FileDownload download_;
  AssistSession session_;
  VoiceOverlay overlay_;
  uint64_t generation_ = 0, downloadGeneration_ = 0;
  int64_t reconnectAt_ = 0;
  int64_t startAt_ = 0;
  int64_t feedbackUntil_ = 0;
  bool errorFeedback_ = false;
  bool loaded_ = false, playing_ = false, pendingStart_ = false;
  // The answer plays while it loads.
  bool loading_ = false;
  // The answer of this turn was heard; when its download began (-1: none yet); whether the setting
  // was on for it.
  bool answerHeard_ = false;
  int64_t answerAskedAt_ = -1;
  bool answerEarly_ = false;
  std::string playbackPath_;
  posix::Hold voiceChannel_;
};
}  // namespace awtrix::tc002::voice
