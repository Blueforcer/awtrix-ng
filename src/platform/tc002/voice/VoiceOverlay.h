#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

#include "core/render/Canvas.h"
#include "platform/tc002/contract/tc002_layout.h"
#include "platform/tc002/voice/VoiceConfig.h"

namespace awtrix::tc002::voice {
// Rendering only: no capture ownership, network, retained PCM or allocation.
// Two looks: the house of the Home Assistant logo, which wakes up into a face, or two warm eyes.
class VoiceOverlay {
 public:
  // Closing follows a conversation that ended well: the eyes close while the clock comes back. The
  // house has no closing and leaves the clock as it is.
  enum class Phase { Starting, Listening, Processing, Speaking, Closing, Error };
  static constexpr int64_t kClosingMs = 800;
  // The look counts from the next frame and stays through reset.
  void setLook(Look look) { look_ = look; }
  Look look() const { return look_; }
  void reset(int64_t now);
  void audio(const int16_t* samples, std::size_t count, int64_t now);
  // How loud the answer is as it is heard, 0 to 1; below 0 while it plays but the speaker cannot
  // tell, and the eyes then move on a rhythm of their own. The house always talks on that rhythm.
  void speech(float level, int64_t now);
  void draw(Canvas& canvas, Phase phase, int64_t now);

 private:
  void drawHouse(Canvas& canvas, Phase phase, int64_t now) const;
  void drawEyes(Canvas& canvas, Phase phase, int64_t now);
  static constexpr int kWidth = TC002_PANEL_WIDTH, kHeight = TC002_PANEL_HEIGHT;
  // One frame's light as floats, so soft edges and glows add up before they become pixels.
  std::array<float, kWidth * kHeight * 3> light_{};
  // The house's level bars, the newest on the right.
  std::array<float, 11> levels_{};
  int64_t began_ = 0, audioAt_ = 0, phaseAt_ = 0, openedAt_ = 0, speechAt_ = -1;
  float envelope_ = 0, voice_ = 0;
  bool synthetic_ = false;
  Look look_ = Look::House;
  Phase phase_ = Phase::Starting, before_ = Phase::Starting;
};
}  // namespace awtrix::tc002::voice
