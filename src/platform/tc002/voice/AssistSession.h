#pragma once
#include <functional>
#include <string>
#include <vector>

#include "platform/tc002/contract/MicrophoneClient.h"
#include "platform/tc002/voice/VoiceConfig.h"

namespace awtrix::api {
class JsonReader;
}

namespace awtrix::tc002::voice {
// Render-thread state machine. Transport and microphone ownership are injected;
// no socket, decoder, filesystem or blocking operation belongs in this class.
class AssistSession {
 public:
  enum class State {
    Offline,
    Connecting,
    Ready,
    Starting,
    Listening,
    Processing,
    Speaking,
    Error
  };
  // An answer to play: where Home Assistant serves it, its type as Home Assistant names it ("" when
  // it does not), and whether Home Assistant only began to speak it while the agent still writes.
  struct Answer {
    std::string target, mime;
    bool early = false;
  };
  struct Ports {
    std::function<bool(std::string, bool)> send;
    std::function<void()> disconnect;
    MicrophonePort microphone;
    // false fails the request; for an early answer it only declines, the answer then comes with
    // tts-end.
    std::function<bool(const Answer&)> speak;
    std::function<void()> stopSpeaker;
    // Plays the tone that confirms a command, in place of Home Assistant's answer; false when it
    // cannot, and the answer plays. Without it the answer always plays.
    std::function<bool()> chime{};
  };
  // A question as Home Assistant heard it and its answer, for a log of what was asked. count goes
  // up with each answer, so a reader tells a new exchange from one it has seen, also a repeat.
  struct Exchange {
    std::string question, answer, conversation;
    bool local = false;
    unsigned count = 0;
  };
  explicit AssistSession(Ports ports) : ports_(std::move(ports)), microphone_(std::move(ports_.microphone)) {}
  void connecting(const Config& config, int64_t now);
  // The session keeps the settings it connected with. listenAfterAgent keeps the connection, so the
  // runtime hands a change of it over here; it counts from the next answer.
  void setListenAfterAgent(bool on) { config_.listenAfterAgent = on; }
  bool listenAfterAgent() const { return config_.listenAfterAgent; }
  void text(std::string_view json, int64_t now);
  void lost(int64_t now);
  // resume continues the conversation of the last request, as a question back does: after an answer
  // the wake word stopped.
  bool begin(int64_t now, bool resume = false);
  void endInput(int64_t now);
  // Stops the answer while Home Assistant thinks or speaks: the request ends without an error and
  // the connection stays. false at any other time.
  bool stop();
  // The knob's short press: it ends the question while the clock listens and stops the answer while
  // Home Assistant thinks or speaks.
  void press(int64_t now);
  void cancel();
  void receive(const StreamEvent& event, int64_t now);
  void tick(int64_t now);
  void playbackDone(bool success, int64_t now);
  State state() const { return state_; }
  // The answer plays: Speaking, or still Processing when it began early.
  bool answering() const { return state_ == State::Speaking || (state_ == State::Processing && early_); }
  // The state the clock reports, in its API and over MQTT: an answer that plays is Speaking, also
  // when it began while Home Assistant still processes.
  State shownState() const { return answering() ? State::Speaking : state_; }
  // When the question ended: Home Assistant heard its end or the clock stopped recording; -1 before.
  int64_t questionEndedAt() const { return questionEnded_; }
  bool busy() const;
  bool starting() const { return state_ == State::Starting; }
  bool ready() const { return state_ == State::Ready && supported_; }
  bool microphoneAvailable() const { return supported_; }
  int captureEpoch() const { return microphone_.epoch(); }
  const std::string& error() const { return error_; }
  const std::string& lastError() const { return lastError_; }
  const std::string& pipelines() const { return pipelines_; }
  // Home Assistant's areas as a JSON array of {"id","name"}: asked for when the clock connects with
  // the tone for chosen areas, "[]" before.
  const std::string& areas() const { return areas_; }
  // Home Assistant's error code when it would not say what lies in the chosen areas, or would not
  // list the areas; "" when it did.
  const std::string& areasError() const { return areasError_; }
  // The last exchange Home Assistant answered; count is 0 before the first.
  const Exchange& exchange() const { return exchange_; }
  static const char* name(State state);

 private:
  static constexpr int64_t kLastErrorMs = 300000;
  static constexpr int64_t kConnectMs = 10000, kStartMs = 5000, kRetryMs = 5000, kCaptureStartMs = 1500,
                           kCaptureEndMs = 1500, kListenMs = 60000, kAnswerMs = 30000, kSpeakMs = 60000;
  // A question in the answer, or listenAfterAgent, brings a new recording in the same conversation,
  // at most kMaxFollowUps in a row; it and a resumed request end after kFollowUpQuietMs of silence.
  static constexpr int64_t kFollowUpQuietMs = 5000;
  static constexpr int kMaxFollowUps = 10;
  // Home Assistant's processing of the raw microphone: noise suppression 0 (off) to 4 and automatic
  // gain 0 (off) to 31 dBFS, which help a speaker across the room.
  static constexpr int kNoiseSuppressionLevel = 2, kAutoGainDbfs = 31;
  bool send(std::string json);
  bool startRun(int64_t now);
  void finish(int64_t now);
  bool authenticate(const std::string& type, int64_t now);
  void pipelinesListed(const api::JsonReader& reader, int64_t now);
  void areasListed(const api::JsonReader& reader);
  void lookUpAreas();
  void areasLookedUp(const api::JsonReader& reader);
  bool confirmsOnly(bool local, const api::JsonReader& output) const;
  void runEvent(const api::JsonReader& reader, int64_t now);
  void becomeReady();
  void drop();
  bool audio(const StreamEvent& event, int64_t now);
  void apply(MicrophoneClient::Report report, int64_t now);
  void fail(const char* code, int64_t now);
  void stopCapture(int64_t now);
  void eof(int64_t now);
  Ports ports_;
  MicrophoneClient microphone_;
  Config config_;
  State state_ = State::Offline;
  std::string error_, lastError_, pipelines_ = "[]";
  int request_ = 0, run_ = 0, list_ = 0, handler_ = -1;
  bool supported_ = false;
  bool stt_ = false, recognitionEnded_ = false, runEnded_ = false, playbackEnded_ = false;
  std::string conversation_;
  // What Home Assistant heard in this run: the answer completes the exchange with it.
  std::string question_;
  Exchange exchange_;
  // Where run-start said the answer is served while it is spoken; empty when it is not streamed.
  Answer streamed_;
  // The answer began to play before tts-end.
  bool early_ = false;
  // For the tone in chosen areas: the pending requests (0: none), Home Assistant's areas for the
  // settings page, and the sorted entities in the chosen areas from the last look-up.
  int areasList_ = 0, lookup_ = 0;
  std::string areas_ = "[]", areasError_;
  std::vector<std::string> areaEntities_;
  bool areaEntitiesKnown_ = false;
  // Home Assistant's answer only confirms a command, so the tone may play instead.
  bool confirmOnly_ = false;
  int64_t questionEnded_ = -1;
  bool continues_ = false, followUp_ = false, spoke_ = false;
  int followUps_ = 0;
  int64_t deadline_ = 0, began_ = 0, probeAt_ = 0, lastErrorUntil_ = 0, quietUntil_ = 0;
};
}  // namespace awtrix::tc002::voice
