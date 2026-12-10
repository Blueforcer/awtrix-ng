#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "platform/posix/Executor.h"
#include "platform/tc002/contract/MicrophoneClient.h"
#include "platform/tc002/wake/WakeSensitivity.h"

namespace awtrix::tc002::wake {

class WakeDetector;

struct WakeHeard {
  float score = 0.0f;
  uint32_t sample = 0;
};

class WakeListener {
 public:
  enum class Listen { Off, Muted, On };
  static constexpr std::size_t kQueueBlocks = 16;
  static constexpr int64_t kModelOffMs = 60000;

  // Refuses a model it could not listen with, and keeps none in memory until it is asked to listen.
  static std::unique_ptr<WakeListener> open(const std::string& modelPath, MicrophonePort microphone,
                                            std::unique_ptr<posix::Executor> worker, std::string& error);
  ~WakeListener();
  WakeListener(const WakeListener&) = delete;
  WakeListener& operator=(const WakeListener&) = delete;

  std::optional<WakeHeard> tick(int64_t now, Listen listen);
  // Listens with another model from the next tick on, from any thread. A stream under way stops
  // first, and the next one starts with the new model; nothing the old one heard is reported.
  void useModel(std::string modelPath);
  void setSensitivity(WakeSensitivity level) { sensitivity_ = level; }
  void setCutoff(std::optional<float> cutoff) { cutoff_ = cutoff; }
  bool microphoneLost() const { return lost_; }
  bool streamMissing() const { return lost_ && error_ == kStreamUnavailable; }
  void receive(const StreamEvent& event, int64_t now);
  void cancel();

 private:
  struct Block {
    std::vector<int16_t> samples;
    bool reset = false;
    uint32_t firstSample = 0;
    bool muted = false;
    WakeSensitivity sensitivity = WakeSensitivity::Normal;
    std::optional<float> cutoff = std::nullopt;
  };

  WakeListener(std::string modelPath, MicrophonePort microphone, std::unique_ptr<posix::Executor> worker);
  bool loadDetector(int64_t now);
  bool unloadDetector();
  void switchModel(int64_t now);
  void apply(MicrophoneClient::Report report, int64_t now);
  void unavailable(int64_t now);
  void failed(int64_t now);
  void restart(uint32_t origin);
  void queueAudio(const StreamEvent& event);
  void queue(Block block);
  void drain();

  std::string modelPath_;
  bool switching_ = false;
  MicrophoneClient microphone_;
  std::string error_;
  int64_t retryAt_ = 0, wantedAt_ = 0;
  unsigned failures_ = 0;
  bool muted_ = false, wanted_ = false, lost_ = false;
  WakeSensitivity sensitivity_ = WakeSensitivity::Normal;
  std::optional<float> cutoff_;

  std::mutex mutex_;
  std::deque<Block> blocks_;
  std::vector<std::vector<int16_t>> spareSamples_;
  std::vector<WakeHeard> heard_;
  std::optional<std::string> nextModel_;
  bool draining_ = false;
  std::unique_ptr<WakeDetector> detector_;
  uint32_t detectorOrigin_ = 0;
  std::unique_ptr<posix::Executor> worker_;
};

}
