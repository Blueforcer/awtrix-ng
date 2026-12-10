#include "platform/tc002/voice/VoiceRuntime.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "platform/posix/Files.h"
#include "platform/posix/Time.h"
#include "platform/tc002/voice/StreamClock.h"
#include "platform/tc002/voice/WavWriter.h"
#include "system/Log.h"

namespace awtrix::tc002::voice {
namespace {
// A new tone gets a new name, so a clock writes it again after an update.
constexpr const char* kToneFile = "/confirm-tone-1.wav";
constexpr uint32_t kToneRate = 22050;
constexpr double kPi = 3.14159265358979323846;
}  // namespace
std::string confirmToneWav() {
  struct Note {
    double start, seconds, hertz;
  };
  // Two notes a fourth apart, G5 then a longer C6: about a third of a second in all.
  constexpr Note kNotes[] = {{0.0, 0.12, 784.0}, {0.11, 0.26, 1046.5}};
  const auto total = static_cast<std::size_t>(0.37 * kToneRate);
  std::vector<double> mix(total, 0.0);
  for (const Note& note : kNotes) {
    const auto first = static_cast<std::size_t>(note.start * kToneRate);
    const auto count = static_cast<std::size_t>(note.seconds * kToneRate);
    for (std::size_t i = 0; i < count && first + i < total; ++i) {
      const double t = static_cast<double>(i) / kToneRate;
      // Struck in 4 ms, fading with 90 ms, and let go over the last 20 ms without a click.
      const double envelope =
          std::min(1.0, t / 0.004) * std::min(1.0, (note.seconds - t) / 0.02) * std::exp(-t / 0.09);
      const double phase = 2 * kPi * note.hertz * t;
      mix[first + i] += envelope * (std::sin(phase) + 0.25 * std::sin(2 * phase) + 0.08 * std::sin(3 * phase));
    }
  }
  std::string wav = wavHeader(static_cast<uint32_t>(total), kToneRate);
  wav.reserve(wav.size() + total * 2);
  for (double value : mix) {
    // About 10 dB below full scale at its loudest.
    const auto sample = static_cast<int16_t>(std::lround(std::clamp(value * 0.25, -1.0, 1.0) * 32767));
    const auto bits = static_cast<uint16_t>(sample);
    wav.push_back(static_cast<char>(bits & 255));
    wav.push_back(static_cast<char>(bits >> 8));
  }
  return wav;
}
VoiceRuntime::VoiceRuntime(std::string directory, VoiceSpeaker& speaker, MicrophonePort microphone,
                           std::function<void(MicrophoneMark)> startFrom)
    : config_(directory),
      speaker_(speaker),
      startFrom_(std::move(startFrom)),
      download_("/tmp", "awtrix-voice", {2 * 1024 * 1024, 15000, false, nullptr}),
      session_({[this](std::string bytes, bool binary) {
                  return socket_.send(std::move(bytes), binary);
                },
                [this] { socket_.cancel(); },
                std::move(microphone),
                [this](const AssistSession::Answer& answer) { return speak(answer); },
                [this] { stopSpeaker(); },
                [this] { return chime(); }}) {
  loaded_ = config_.load();
  overlay_.setLook(config_.get().look);
  tonePath_ = std::move(directory) + kToneFile;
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
  playing_ = loading_ = false;
  removePlaybackFile();
}
bool VoiceRuntime::playsWhileLoading(bool earlyAnswer, const AssistSession::Answer& answer) {
  if (!earlyAnswer) return false;
  if (!answer.mime.empty()) return answer.mime == "audio/mpeg" || answer.mime == "audio/mp3";
  const std::string path = answer.target.substr(0, answer.target.find('?'));
  return path.size() > 4 && path.compare(path.size() - 4, 4, ".mp3") == 0;
}
net::FileDownload::Wait VoiceRuntime::waitFor(const AssistSession::Answer& answer) {
  if (!answer.early) return {};
  return {kEarlyAnswerMs, kEarlyQuietSec};
}
// Loads the answer and plays it, while it loads or once it is in. An early answer that cannot play
// while it loads is declined: it comes again with tts-end.
bool VoiceRuntime::speak(const AssistSession::Answer& answer) {
  const bool early = config_.get().earlyAnswer;
  const bool whileLoading = playsWhileLoading(early, answer);
  if (answer.early && !whileLoading) return false;
  downloadGeneration_ = download_.start(config_.get().url, answer.target, waitFor(answer));
  answerAskedAt_ = posix::monotonicMs();
  answerEarly_ = early;
  loading_ = whileLoading && speaker_.playLoading(download_.progress());
  if (answer.early && !loading_) {
    download_.cancel();
    return false;
  }
  playing_ = loading_;
  return true;
}
// The tone plays like an answer and ends the request the same way. Its file stays for the next time;
// a file gone or cut short is written again.
bool VoiceRuntime::chime() {
  const std::string wav = confirmToneWav();
  struct stat file {};
  const bool written = ::stat(tonePath_.c_str(), &file) == 0 && S_ISREG(file.st_mode) &&
                       static_cast<std::size_t>(file.st_size) == wav.size();
  if (!written && !posix::replaceText(tonePath_, wav)) {
    logf("voice: the confirmation tone could not be written, the answer plays");
    return false;
  }
  playing_ = speaker_.play(tonePath_);
  loading_ = false;
  if (!playing_) return false;
  answerAskedAt_ = posix::monotonicMs();
  answerEarly_ = false;
  logf("voice: a tone confirms the command");
  return true;
}
void VoiceRuntime::cancel() {
  errorFeedback_ = false;
  pendingStart_ = resume_ = false;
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
  // The session reads this setting itself, and a change of it keeps the connection: the session
  // takes it here rather than when it connects. The overlay takes the look here too.
  session_.setListenAfterAgent(config_.get().listenAfterAgent);
  overlay_.setLook(config_.get().look);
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
    pendingStart_ = resume_ = false;
    voiceChannel_.reset();
  } else
    session_.endInput(now);
}
void VoiceRuntime::press(int64_t now) {
  if (pendingStart_)
    endInput(now);
  else
    session_.press(now);
}
bool VoiceRuntime::interruptible() const {
  const Config& c = config_.get();
  const AssistSession::State state = session_.state();
  return homeAssistant() && c.wakeWord && c.wakeInterrupts && !pendingStart_ && !errorFeedback_ &&
         (state == AssistSession::State::Processing || state == AssistSession::State::Speaking);
}
bool VoiceRuntime::interrupt(int64_t now, MicrophoneMark from) {
  if (!interruptible() || !session_.stop()) return false;
  logf("voice: the wake word stopped the answer");
  // The voice channel stays claimed, so nothing else plays in between. The new request waits for the
  // speaker to fall silent, as any start does.
  if (!begin(now, from)) return false;
  resume_ = true;
  return true;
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
    session_.begin(now, resume_);
    resume_ = false;
  }
}
void VoiceRuntime::pollDownload(int64_t now) {
  net::FileDownload::Result result;
  if (!download_.poll(result)) return;
  if (result.generation != downloadGeneration_ || !session_.answering()) {
    if (!result.path.empty()) ::unlink(result.path.c_str());
    return;
  }
  playbackPath_ = std::move(result.path);
  const auto loaded = [&] {
    std::size_t bytes = 0;
    if (struct stat file{}; ::stat(playbackPath_.c_str(), &file) == 0) bytes = static_cast<std::size_t>(file.st_size);
    logf("voice: answer loaded in %lld ms (%zu bytes)",
         static_cast<long long>(answerAskedAt_ >= 0 ? now - answerAskedAt_ : -1), bytes);
  };
  if (loading_) {
    // It plays already. After a failed download it ends where the bytes end, as a failed playback.
    if (result.success()) loaded();
    return;
  }
  playing_ = result.success() && speaker_.play(playbackPath_);
  if (playing_) loaded();
  if (!playing_) session_.playbackDone(false, now);
}
void VoiceRuntime::finishPlayback(int64_t now) {
  if (!playing_ || !speaker_.finished()) return;
  if (loading_) {
    // A download that ended just now still says how long it took; whatever it still does, the
    // answer is over.
    pollDownload(now);
    download_.cancel();
  }
  playing_ = loading_ = false;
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
    case State::Processing:
    case State::Speaking: return answerHeard ? Phase::Speaking : Phase::Processing;
    default: return Phase::Starting;
  }
}
void VoiceRuntime::draw(Canvas& canvas, int64_t now) {
  using Phase = VoiceOverlay::Phase;
  if (!busy()) {
    // A conversation that ended well closes (the eyes shut, the house leaves at once); an error
    // ends by itself. The closing holds nothing up: the knob and the wake word work meanwhile.
    if (shown_ && shownPhase_ != Phase::Error) closingAt_ = now;
    shown_ = false;
    if (closingAt_ >= 0 && now - closingAt_ < VoiceOverlay::kClosingMs)
      overlay_.draw(canvas, Phase::Closing, now);
    else
      closingAt_ = -1;
    return;
  }
  const auto state = session_.state();
  if (!session_.answering()) {
    answerHeard_ = false;
  } else if (!answerHeard_ && playing_ && speaker_.audible(now)) {
    answerHeard_ = true;
    if (answerAskedAt_ >= 0)
      logf("voice: answer heard %lld ms after Home Assistant sent it",
           static_cast<long long>(now - answerAskedAt_));
    if (const int64_t ended = session_.questionEndedAt(); ended >= 0)
      logf("voice: answer audible %lld ms after the question ended (early answer %s)",
           static_cast<long long>(now - ended), answerEarly_ ? "on" : "off");
  }
  const Phase phase = phaseFor(errorFeedback_, pendingStart_, state, answerHeard_);
  if (phase == Phase::Speaking) {
    // The eyes follow the answer as it is heard; the house talks on a rhythm of its own.
    float level = 0;
    overlay_.speech(speaker_.level(now, level) ? level : -1.f, now);
  }
  shown_ = true;
  shownPhase_ = phase;
  closingAt_ = -1;
  overlay_.draw(canvas, phase, now);
}
}  // namespace awtrix::tc002::voice
