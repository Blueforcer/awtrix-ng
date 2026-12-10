#include "platform/tc002/wake/WakeListener.h"

#include <algorithm>
#include <array>
#include <utility>

#include "platform/tc002/contract/SupervisorProtocol.h"
#include "platform/tc002/wake/ModelFiles.h"
#include "platform/tc002/wake/WakeDetector.h"
#include "system/Log.h"

namespace awtrix::tc002::wake {
namespace {
static_assert(kMicrophonePcmRate == WakeFrontend::kSampleRate, "the detector takes the microphone's PCM as it comes");
constexpr uint32_t kCooloffMs = 1000, kWarmupMs = 1000;
constexpr std::array<int64_t, 5> kBackoffMs{1000, 2000, 5000, 10000, 30000};

std::unique_ptr<WakeDetector> readDetector(const std::string& modelPath, std::string& error) {
  ModelFiles files;
  if (!readModelFiles(modelPath, files, error)) return nullptr;
  auto detector = std::make_unique<WakeDetector>();
  if (!detector->load(files.model, error)) return nullptr;
  if (!detector->configure({static_cast<float>(files.cutoff), files.window, kCooloffMs, kWarmupMs}, error)) {
    error = files.settingsPath + ": " + error;
    return nullptr;
  }
  return detector;
}

}

std::unique_ptr<WakeListener> WakeListener::open(const std::string& modelPath, MicrophonePort microphone,
                                                 std::unique_ptr<posix::Executor> worker, std::string& error) {
  if (!readDetector(modelPath, error)) return nullptr;
  return std::unique_ptr<WakeListener>(new WakeListener(modelPath, std::move(microphone), std::move(worker)));
}

WakeListener::WakeListener(std::string modelPath, MicrophonePort microphone, std::unique_ptr<posix::Executor> worker)
    : modelPath_(std::move(modelPath)), microphone_(std::move(microphone)), worker_(std::move(worker)) {}

WakeListener::~WakeListener() {
  cancel();
  worker_.reset();
}

void WakeListener::cancel() { microphone_.cancel(); }

void WakeListener::useModel(std::string modelPath) {
  std::lock_guard<std::mutex> lock(mutex_);
  nextModel_ = std::move(modelPath);
}

std::optional<WakeHeard> WakeListener::tick(int64_t now, Listen listen) {
  std::vector<WakeHeard> heard;
  std::optional<std::string> next;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    heard.swap(heard_);
    next.swap(nextModel_);
  }
  if (next) {
    modelPath_ = std::move(*next);
    switching_ = true;
    retryAt_ = 0;
    failures_ = 0;
  }
  muted_ = listen != Listen::On;
  const bool wanted = listen != Listen::Off;
  if (wanted && !wanted_) {
    retryAt_ = 0;
    failures_ = 0;
  }
  wanted_ = wanted;
  if (wanted) wantedAt_ = now;
  if (switching_) {
    switchModel(now);
    heard.clear();
  } else if (microphone_.phase() == MicrophoneClient::Phase::Idle) {
    if (listen == Listen::Off) {
      if (now - wantedAt_ >= kModelOffMs) unloadDetector();
    } else if (now >= retryAt_ && loadDetector(now)) {
      microphone_.open(now);
    }
  } else if (listen == Listen::Off) {
    microphone_.stop(now);
  }
  apply(microphone_.tick(now), now);
  if (heard.empty() || muted_) return std::nullopt;
  logf("wake word: heard (score %.2f)", static_cast<double>(heard.back().score));
  return heard.back();
}

bool WakeListener::loadDetector(int64_t now) {
  if (detector_) return true;
  std::string error;
  auto detector = readDetector(modelPath_, error);
  if (!detector) {
    if (error != error_) logf("wake word: %s", error.c_str());
    error_ = error;
    retryAt_ = now + kBackoffMs.back();
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  detector_ = std::move(detector);
  return true;
}

bool WakeListener::unloadDetector() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (draining_ || !blocks_.empty()) return false;
  detector_.reset();
  spareSamples_.clear();
  return true;
}

// The old model hears until its stream has stopped and the worker is done with its last blocks;
// then it goes, with whatever it heard, and the next stream starts with the new one.
void WakeListener::switchModel(int64_t now) {
  if (microphone_.phase() != MicrophoneClient::Phase::Idle) return microphone_.stop(now);
  if (!unloadDetector()) return;
  std::lock_guard<std::mutex> lock(mutex_);
  heard_.clear();
  switching_ = false;
}

void WakeListener::receive(const StreamEvent& event, int64_t now) {
  const MicrophoneClient::Report kind = microphone_.receive(event, now);
  switch (kind) {
    case MicrophoneClient::Report::Gap:
      restart(event.firstSample);
      [[fallthrough]];
    case MicrophoneClient::Report::Audio:
      return queueAudio(event);
    case MicrophoneClient::Report::None:
    case MicrophoneClient::Report::Available:
    case MicrophoneClient::Report::Unavailable:
    case MicrophoneClient::Report::Started:
    case MicrophoneClient::Report::Ended:
    case MicrophoneClient::Report::Stopped:
      return apply(kind, now);
  }
}

void WakeListener::apply(MicrophoneClient::Report report, int64_t now) {
  switch (report) {
    case MicrophoneClient::Report::Unavailable:
      return unavailable(now);
    case MicrophoneClient::Report::Started:
      if (lost_) logf("wake word: microphone stream back");
      lost_ = false;
      failures_ = 0;
      error_.clear();
      return restart(0);
    case MicrophoneClient::Report::Ended:
      return failed(now);
    case MicrophoneClient::Report::Stopped:
      return restart(0);
    case MicrophoneClient::Report::None:
    case MicrophoneClient::Report::Available:
    case MicrophoneClient::Report::Audio:
    case MicrophoneClient::Report::Gap:
      return;
  }
}

void WakeListener::unavailable(int64_t now) {
  if (error_ != kStreamUnavailable) logf("wake word: %s", kStreamUnavailable);
  error_ = kStreamUnavailable;
  lost_ = true;
  retryAt_ = now + kBackoffMs.back();
}

void WakeListener::failed(int64_t now) {
  restart(0);
  const std::string& error = microphone_.error();
  if (error != error_) logf("wake word: microphone stream ended%s%s", error.empty() ? "" : ": ", error.c_str());
  error_ = error;
  lost_ = true;
  retryAt_ = now + kBackoffMs[std::min<std::size_t>(failures_++, kBackoffMs.size() - 1)];
}

void WakeListener::restart(uint32_t origin) { queue({{}, true, origin}); }

void WakeListener::queueAudio(const StreamEvent& event) {
  std::vector<int16_t> samples;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!spareSamples_.empty()) {
      samples = std::move(spareSamples_.back());
      spareSamples_.pop_back();
    }
  }
  samples = event.samples;
  queue({std::move(samples), false, event.firstSample, muted_, sensitivity_, cutoff_});
}

void WakeListener::queue(Block block) {
  bool idle = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (blocks_.size() >= kQueueBlocks) {
      blocks_.clear();
      blocks_.push_back({{}, true, block.firstSample});
    }
    blocks_.push_back(std::move(block));
    idle = !std::exchange(draining_, true);
  }
  if (idle && !worker_->post([this] { drain(); })) {
    std::lock_guard<std::mutex> lock(mutex_);
    draining_ = false;
  }
}

void WakeListener::drain() {
  std::unique_lock<std::mutex> lock(mutex_);
  while (!blocks_.empty()) {
    Block block = std::move(blocks_.front());
    blocks_.pop_front();
    lock.unlock();
    if (block.reset) {
      detector_->reset();
      detectorOrigin_ = block.firstSample;
      lock.lock();
      continue;
    }
    detector_->setSensitivity(block.sensitivity);
    detector_->setCutoff(block.cutoff);
    const auto heard = detector_->feed(block.samples.data(), block.samples.size());
    lock.lock();
    if (heard && !block.muted) heard_.push_back({heard->score, detectorOrigin_ + static_cast<uint32_t>(heard->sample)});
    if (spareSamples_.size() < kQueueBlocks) spareSamples_.push_back(std::move(block.samples));
  }
  draining_ = false;
}

}
