#include "platform/tc002/voice/VoiceRuntime.h"

#include <sys/stat.h>
#include <unistd.h>

#include "platform/posix/Files.h"
#include "platform/posix/Time.h"
#include "platform/tc002/voice/StreamClock.h"
#include "system/Log.h"

namespace awtrix::tc002::voice {
VoiceRuntime::VoiceRuntime(std::string directory, VoiceSpeaker& speaker, MicrophonePort microphone,
                           std::function<void(MicrophoneMark)> startFrom)
    : config_(std::move(directory)),
      speaker_(speaker),
      startFrom_(std::move(startFrom)),
      download_("/tmp", "awtrix-voice", {2 * 1024 * 1024, 15000, false, nullptr}),
      session_({[this](std::string bytes, bool binary) {
                  return socket_.send(std::move(bytes), binary);
                },
                [this] { socket_.cancel(); },
                std::move(microphone),
                [this](const std::string& target) {
                  downloadGeneration_ =
                      download_.start(config_.get().url, target);
                  answerAskedAt_ = posix::monotonicMs();
                  return true;
                },
                [this] { stopSpeaker(); }}) {
  loaded_ = config_.load();
}
VoiceRuntime::~VoiceRuntime() { cancel(); }
void VoiceRuntime::receive(const StreamEvent& event, int64_t now) {
  if (event.kind != StreamEvent::Kind::Audio) {
    session_.receive(event, now);
    return;
  }
  auto localized = event;
  if (!event.fromHistory &&
      !localizeCaptureTime(event.hostAtMs, posix::monotonicMs(), now,
                           localized.hostAtMs))
    localized.error = "Invalid or stale microphone timestamp";
  session_.receive(localized, now);
  if (localized.error.empty() && event.epoch == session_.captureEpoch() &&
      session_.state() == AssistSession::State::Listening)
    overlay_.audio(event.samples.data(), event.samples.size(), now);
}
void VoiceRuntime::removePlaybackFile() {
  if (!playbackPath_.empty()) ::unlink(playbackPath_.c_str());
  playbackPath_.clear();
}
void VoiceRuntime::stopSpeaker() {
  download_.cancel();
  if (playing_) speaker_.stop();
  playing_ = false;
  removePlaybackFile();
}
void VoiceRuntime::cancel() {
  errorFeedback_ = false;
  pendingStart_ = false;
  session_.cancel();
  voiceChannel_.reset();
}
bool VoiceRuntime::updateConfig(std::string_view json, ConfigStore::Rejection& rejection) {
  const Config before = config_.get();
  if (!config_.update(json, rejection)) return false;
  if (!loaded_ || !onlyWakeChanged(before, config_.get())) {
    cancel();
    reconnectAt_ = 0;
  }
  loaded_ = true;
  return true;
}
bool VoiceRuntime::begin(int64_t now, MicrophoneMark from) {
  if (!session_.ready() || !speaker_.available()) return false;
  if (!voiceChannel_) voiceChannel_ = speaker_.claimVoiceChannel();
  if (!voiceChannel_) return false;
  pendingStart_ = true;
  startAt_ = now;
  from_ = from;
  overlay_.reset(now);
  return true;
}
void VoiceRuntime::endInput(int64_t now) {
  if (pendingStart_) {
    pendingStart_ = false;
    voiceChannel_.reset();
  } else
    session_.endInput(now);
}
void VoiceRuntime::tick(int64_t now, bool allowed) {
  if (now >= feedbackUntil_) errorFeedback_ = false;
  const auto& c = config_.get();
  if (!loaded_ || !allowed || !homeAssistant() || c.url.empty() || c.token.empty()) {
    if (pendingStart_ || session_.state() != AssistSession::State::Offline)
      cancel();
    reconnectAt_ = now + 500;
    return;
  }
  connectIfDue(c, now);
  pumpSocket(now);
  session_.tick(now);
  startPending(now);
  pollDownload(now);
  finishPlayback(now);
  releaseVoiceChannel(now);
}
void VoiceRuntime::connectIfDue(const Config& config, int64_t now) {
  if ((session_.state() != AssistSession::State::Offline &&
       session_.state() != AssistSession::State::Error) ||
      now < reconnectAt_)
    return;
  WebSocket::Endpoint endpoint;
  if (!parseOrigin(config.url, endpoint)) return;
  session_.connecting(config, now);
  generation_ = socket_.connect(endpoint);
  reconnectAt_ = now + 10000;
}
void VoiceRuntime::pumpSocket(int64_t now) {
  for (auto& event : socket_.poll()) {
    if (event.generation != generation_) continue;
    if (event.kind == WebSocket::Event::Text)
      session_.text(event.text, now);
    else if (event.kind != WebSocket::Event::Open)
      session_.lost(now);
  }
}
void VoiceRuntime::startPending(int64_t now) {
  if (!pendingStart_) return;
  if (!session_.ready() || !speaker_.available() || now - startAt_ >= 1000)
    endInput(now);
  else if (speaker_.quiet()) {
    pendingStart_ = false;
    // What was said since the request began goes along, so the question may follow the wake word
    // at once. The hub replays it when Home Assistant lets the capture start.
    if (startFrom_) startFrom_(from_);
    session_.begin(now);
  }
}
void VoiceRuntime::pollDownload(int64_t now) {
  net::FileDownload::Result result;
  if (!download_.poll(result)) return;
  if (result.generation == downloadGeneration_ &&
      session_.state() == AssistSession::State::Speaking) {
    playbackPath_ = std::move(result.path);
    playing_ = result.success() && speaker_.play(playbackPath_);
    if (playing_) {
      std::size_t bytes = 0;
      if (struct stat file{}; ::stat(playbackPath_.c_str(), &file) == 0) bytes = static_cast<std::size_t>(file.st_size);
      logf("voice: answer loaded in %lld ms (%zu bytes)",
           static_cast<long long>(answerAskedAt_ >= 0 ? now - answerAskedAt_ : -1), bytes);
    }
    if (!playing_) session_.playbackDone(false, now);
  } else if (!result.path.empty())
    ::unlink(result.path.c_str());
}
void VoiceRuntime::finishPlayback(int64_t now) {
  if (!playing_ || !speaker_.finished()) return;
  playing_ = false;
  session_.playbackDone(speaker_.heard(), now);
  removePlaybackFile();
}
void VoiceRuntime::releaseVoiceChannel(int64_t now) {
  if (!voiceChannel_ || pendingStart_ || session_.busy()) return;
  if (session_.state() == AssistSession::State::Error) {
    errorFeedback_ = true;
    feedbackUntil_ = now + 1500;
  }
  voiceChannel_.reset();
}
VoiceOverlay::Phase VoiceRuntime::phaseFor(bool errorFeedback, bool pendingStart, AssistSession::State state,
                                           bool answerHeard) {
  using Phase = VoiceOverlay::Phase;
  using State = AssistSession::State;
  if (errorFeedback) return Phase::Error;
  if (pendingStart) return Phase::Starting;
  switch (state) {
    case State::Listening: return Phase::Listening;
    case State::Speaking: return answerHeard ? Phase::Speaking : Phase::Processing;
    case State::Processing: return Phase::Processing;
    default: return Phase::Starting;
  }
}
void VoiceRuntime::draw(Canvas& canvas, int64_t now) {
  if (!busy()) return;
  const auto state = session_.state();
  if (state != AssistSession::State::Speaking) {
    answerHeard_ = false;
  } else if (!answerHeard_ && playing_ && speaker_.audible(now)) {
    answerHeard_ = true;
    if (answerAskedAt_ >= 0)
      logf("voice: answer heard %lld ms after Home Assistant sent it",
           static_cast<long long>(now - answerAskedAt_));
  }
  overlay_.draw(canvas, phaseFor(errorFeedback_, pendingStart_, state, answerHeard_), now);
}
}  // namespace awtrix::tc002::voice
