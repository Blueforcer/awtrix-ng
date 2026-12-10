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
  // The knob's short press while Voice is busy: it cancels a request still waiting to start, ends
  // the question while the clock listens, and stops the answer while it is prepared or spoken.
  void press(int64_t now);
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
  bool wakeInterrupts() const override { return config_.get().wakeInterrupts; }
  // Home Assistant thinks or speaks, and the wake word may stop it.
  bool interruptible() const override;
  // Stops the answer and begins a new request in the same conversation, from where the wake word was
  // heard.
  bool interrupt(int64_t now, MicrophoneMark from) override;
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
  const VoiceOverlay& overlay() const { return overlay_; }
  bool loaded() const { return loaded_; }
  bool updateConfig(std::string_view json, ConfigStore::Rejection& rejection);
  // Plays the tone that confirms a command, in place of Home Assistant's answer; the session asks for
  // it. false when the tone cannot play.
  bool chime();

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
  // The overlay was on screen in the last frame, in that phase; when its closing began.
  bool shown_ = false;
  VoiceOverlay::Phase shownPhase_ = VoiceOverlay::Phase::Starting;
  int64_t closingAt_ = -1;
  bool errorFeedback_ = false;
  bool loaded_ = false, playing_ = false, pendingStart_ = false;
  // The pending start resumes the conversation of the answer the wake word stopped.
  bool resume_ = false;
  // The answer plays while it loads.
  bool loading_ = false;
  // The answer of this turn was heard; when its download began (-1: none yet); whether the setting
  // was on for it.
  bool answerHeard_ = false;
  int64_t answerAskedAt_ = -1;
  bool answerEarly_ = false;
  std::string playbackPath_;
  // The confirmation tone, a WAV file in the private folder: written when it first plays and kept.
  std::string tonePath_;
  posix::Hold voiceChannel_;
};
// The confirmation tone as a WAV file: two short notes, rising a fourth, each fading like a small bell.
std::string confirmToneWav();
}  // namespace awtrix::tc002::voice
