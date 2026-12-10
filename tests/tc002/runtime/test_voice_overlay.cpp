#include "../../support.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "platform/tc002/voice/VoiceOverlay.h"
using awtrix::Canvas;
using awtrix::tc002::voice::Look;
using awtrix::tc002::voice::VoiceOverlay;
using Phase = VoiceOverlay::Phase;
constexpr auto check = awtrix::test::require;
int extent(const Canvas& c) {
  int n = 0;
  for (int y = 0; y < c.height(); ++y)
    for (int x = 0; x < c.width(); ++x) n += c.getPixel(x, y) != 0;
  return n;
}
bool same(const Canvas& a, const Canvas& b) { return std::equal(a.data(), a.data() + a.size(), b.data()); }
// A clock frame that is never black, so what the overlay leaves of it shows.
void clock(Canvas& c) {
  for (int y = 0; y < c.height(); ++y)
    for (int x = 0; x < c.width(); ++x) c.setPixel(x, y, 0x203040 + x * 0x010203 + y * 0x020100);
}

// What both looks do alike: the microphone's level shows, fades without fresh data and ignores a DC
// offset, every phase moves, and a canvas smaller than the display stays within its bounds.
void shared(Look look) {
  VoiceOverlay overlay;
  overlay.setLook(look);
  overlay.reset(0);
  Canvas quiet(52, 16), loud(52, 16);
  overlay.draw(quiet, Phase::Listening, 1600);
  std::array<int16_t, 480> pcm{};
  for (int t = 1030; t <= 1600; t += 30) {
    for (int i = 0; i < 480; ++i) pcm[i] = i % 2 ? 12000 : -12000;
    overlay.audio(pcm.data(), pcm.size(), t);
  }
  overlay.draw(loud, Phase::Listening, 1600);
  check(extent(loud) > extent(quiet), "Real PCM must expand the listening waveform");
  overlay.draw(loud, Phase::Listening, 3600);
  check(extent(loud) == extent(quiet), "Old levels must decay without fresh microphone data");
  overlay.reset(0);
  pcm.fill(12000);
  overlay.audio(pcm.data(), pcm.size(), 1600);
  overlay.draw(loud, Phase::Listening, 1600);
  check(same(quiet, loud), "DC offset must not look like speech");
  for (auto phase :
       {Phase::Starting, Phase::Listening, Phase::Processing, Phase::Speaking, Phase::Closing, Phase::Error}) {
    // The house has no closing; the house's own checks cover it.
    if (look == Look::House && phase == Phase::Closing) continue;
    overlay.reset(0);
    overlay.draw(quiet, phase, 100);
    overlay.draw(loud, phase, 400);
    check(!same(quiet, loud), "Active phases must animate");
    std::array<uint32_t, 18> guarded{};
    guarded.front() = guarded.back() = 0xdeadbeef;
    Canvas tiny(4, 4, guarded.data() + 1);
    overlay.draw(tiny, phase, 600);
    check(guarded.front() == 0xdeadbeef && guarded.back() == 0xdeadbeef, "Small canvas bounds");
  }
}

// The house of the Home Assistant logo is the default look. It has no closing: the clock is back at
// once. A change of the look counts from the next frame and stays through a new conversation.
void house() {
  VoiceOverlay overlay;
  check(overlay.look() == Look::House, "The Home Assistant house is the default look");
  overlay.reset(0);
  Canvas frame(52, 16);
  overlay.draw(frame, Phase::Starting, 1000);
  check(frame.getPixel(0, 15) == 0x18bcf2, "The house is Home Assistant's blue");
  overlay.draw(frame, Phase::Speaking, 1100);
  Canvas shown(52, 16), before(52, 16);
  clock(shown);
  clock(before);
  overlay.draw(shown, Phase::Closing, 1200);
  overlay.draw(shown, Phase::Closing, 1200 + VoiceOverlay::kClosingMs / 2);
  check(same(shown, before), "The house leaves the clock as it is while the conversation closes");
  std::array<uint32_t, 18> guarded{};
  guarded.front() = guarded.back() = 0xdeadbeef;
  Canvas tiny(4, 4, guarded.data() + 1);
  overlay.draw(tiny, Phase::Closing, 1700);
  check(guarded.front() == 0xdeadbeef && guarded.back() == 0xdeadbeef, "Small canvas bounds");
  overlay.setLook(Look::Eyes);
  overlay.draw(frame, Phase::Speaking, 1800);
  check(frame.getPixel(0, 15) == 0 && extent(frame) > 0, "The eyes take over at the next frame");
  overlay.reset(2000);
  check(overlay.look() == Look::Eyes, "and stay for the next conversation");
}

// The eyes: the answer's loudness moves them, warm colours only, and they close over the clock.
void eyes() {
  VoiceOverlay overlay;
  overlay.setLook(Look::Eyes);
  // The answer's loudness moves the smiling eyes; a speaker that cannot tell gets a rhythm.
  Canvas still(52, 16), spoken(52, 16), rhythm(52, 16);
  overlay.reset(0);
  overlay.draw(still, Phase::Speaking, 0);
  overlay.speech(0, 900);
  overlay.draw(still, Phase::Speaking, 900);
  overlay.reset(0);
  overlay.draw(spoken, Phase::Speaking, 0);
  for (int t = 600; t <= 900; t += 30) overlay.speech(1, t);
  overlay.draw(spoken, Phase::Speaking, 900);
  check(!same(still, spoken), "A loud answer must move the eyes");
  check(extent(spoken) > extent(still), "A loud answer must send waves out");
  overlay.reset(0);
  overlay.draw(rhythm, Phase::Speaking, 0);
  overlay.speech(-1, 900);
  overlay.draw(rhythm, Phase::Speaking, 900);
  check(!same(still, rhythm), "Without a level the eyes must keep a rhythm");
  // Warm colours only: no pixel of any phase is bluer than it is red.
  std::array<int16_t, 480> pcm{};
  for (auto phase :
       {Phase::Starting, Phase::Listening, Phase::Processing, Phase::Speaking, Phase::Closing, Phase::Error}) {
    overlay.reset(0);
    for (int t = 0; t <= 2000; t += 50) {
      for (int i = 0; i < 480; ++i) pcm[i] = i % 2 ? 9000 : -9000;
      overlay.audio(pcm.data(), pcm.size(), t);
      overlay.speech(.8f, t);
      Canvas frame(52, 16);
      overlay.draw(frame, phase, t);
      for (std::size_t i = 0; i < frame.size(); ++i) {
        const auto p = frame.data()[i];
        check((p & 0xff) <= (p >> 16), "The eyes have no blue in them");
      }
    }
  }
  // Closing brings the clock back under the eyes; before that the display is the eyes' alone.
  Canvas loud(52, 16), shown(52, 16);
  overlay.reset(0);
  overlay.draw(loud, Phase::Speaking, 0);
  shown.clear(0x0000ff);
  overlay.draw(shown, Phase::Closing, 1000);
  check(shown.getPixel(0, 0) == 0, "Closing starts on black");
  shown.clear(0x0000ff);
  overlay.draw(shown, Phase::Closing, 1000 + VoiceOverlay::kClosingMs);
  check(shown.getPixel(0, 0) == 0x0000ff && shown.getPixel(26, 8) == 0x0000ff,
        "The clock is back when closing ends");
}

// Every frame of a few conversations over the clock, hashed: a follow-up, an answer of unknown
// loudness, a failed request and, for the eyes alone, a request that closes unanswered.
uint64_t conversations(VoiceOverlay& overlay) {
  uint64_t hash = 14695981039346656037ull;
  Canvas frame(52, 16);
  std::array<int16_t, 480> pcm{};
  const auto play = [&](Phase phase, int from, int to, bool rhythm = false) {
    for (int now = from; now < to; now += 20) {
      const int step = now / 20;
      if (phase == Phase::Starting || phase == Phase::Listening) {
        const int amp = step * 1237 % 15000;
        for (int i = 0; i < 480; ++i) pcm[i] = static_cast<int16_t>(i % 16 < 8 ? amp : -amp);
        overlay.audio(pcm.data(), pcm.size(), now);
      }
      if (phase == Phase::Speaking) overlay.speech(rhythm ? -1.f : step * 37 % 100 / 100.f, now);
      clock(frame);
      overlay.draw(frame, phase, now);
      for (std::size_t i = 0; i < frame.size(); ++i) hash = (hash ^ frame.data()[i]) * 1099511628211ull;
    }
  };
  const bool eyes = overlay.look() == Look::Eyes;
  overlay.reset(0);
  play(Phase::Starting, 0, 900);
  play(Phase::Listening, 900, 4200);
  play(Phase::Processing, 4200, 6000);
  play(Phase::Speaking, 6000, 8000);
  play(Phase::Listening, 8000, 9500);
  play(Phase::Processing, 9500, 10500);
  play(Phase::Speaking, 10500, 12000, true);
  if (eyes) play(Phase::Closing, 12000, 12000 + VoiceOverlay::kClosingMs);
  overlay.reset(13000);
  play(Phase::Starting, 13000, 13300);
  play(Phase::Listening, 13300, 14500);
  play(Phase::Error, 14500, 16500);
  if (eyes) {
    overlay.reset(17000);
    play(Phase::Starting, 17000, 17200);
    play(Phase::Listening, 17200, 18000);
    play(Phase::Closing, 18000, 18000 + VoiceOverlay::kClosingMs);
  }
  return hash;
}
// The house draws exactly as before there were eyes (8137cee); the eyes' hash pins their frames,
// so any change to either look shows here.
void unchanged(Look look, uint64_t want) {
  VoiceOverlay overlay;
  overlay.setLook(look);
  const uint64_t got = conversations(overlay);
  char hex[17];
  std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(got));
  check(got == want, std::string(look == Look::House ? "The house" : "The eyes") +
                         " must look as before; its frames hash to " + hex);
}

int main(int argc, char** argv) {
  shared(Look::House);
  shared(Look::Eyes);
  house();
  eyes();
  unchanged(Look::House, 0xa083f17ecafe672cull);
  unchanged(Look::Eyes, 0x63a9aa6a5466a00dull);
  // Optional native render strip for visual review, of the house or, with "eyes", of the eyes;
  // synthetic PCM only.
  if (argc == 2 || argc == 3) {
    VoiceOverlay overlay;
    overlay.setLook(argc == 3 && std::string(argv[2]) == "eyes" ? Look::Eyes : Look::House);
    overlay.reset(0);
    Canvas strip(52, 16);
    std::array<int16_t, 480> pcm{};
    for (int frame = 0; frame < 265; ++frame) {
      const int now = frame * 33;
      const float amp = 300.f + 15000.f * std::pow(.5f + .5f * std::sin(now / 260.f), 3.f);
      for (int i = 0; i < 480; ++i) pcm[i] = static_cast<int16_t>(amp * std::sin(i * .2f));
      overlay.audio(pcm.data(), pcm.size(), now);
      overlay.speech(amp / 15300.f, now);
      const auto phase = frame < 20    ? Phase::Starting
                         : frame < 100 ? Phase::Listening
                         : frame < 140 ? Phase::Processing
                         : frame < 190 ? Phase::Speaking
                         : frame < 215 ? Phase::Closing
                                       : Phase::Error;
      if (phase == Phase::Closing) strip.clear(0x202020);
      overlay.draw(strip, phase, now);
      auto path = std::string(argv[1]) + "/frame-" + std::to_string(frame) + ".ppm";
      FILE* file = std::fopen(path.c_str(), "wb");
      check(file != nullptr, "Preview path writable");
      std::fprintf(file, "P6\n52 16\n255\n");
      for (std::size_t i = 0; i < strip.size(); ++i) {
        const auto p = strip.data()[i];
        const unsigned char rgb[] = {static_cast<unsigned char>(p >> 16), static_cast<unsigned char>(p >> 8),
                                     static_cast<unsigned char>(p)};
        std::fwrite(rgb, 1, 3, file);
      }
      std::fclose(file);
    }
  }
  std::puts(
      "Voice overlay: both looks' PCM response, DC rejection, decay, phase animation and bounds; the "
      "house as default, its blue and no closing; the eyes' answer level, warm colours and closing; "
      "every frame of both looks as before passed");
}
