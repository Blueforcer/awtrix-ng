#include "platform/tc002/voice/VoiceOverlay.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>

#include "core/effects/EffectMath.h"
#include "core/render/Motion.h"
#include "platform/tc002/runtime/Tc002Paint.h"
#include "platform/tc002/voice/PcmLevel.h"

namespace awtrix::tc002::voice {
namespace {
constexpr int kW = TC002_PANEL_WIDTH, kH = TC002_PANEL_HEIGHT;
constexpr float kTau = 6.2831853f;
using motion::clamp01;
using motion::easeInOut;
using motion::easeOut;

float seconds(int64_t from, int64_t now) {
  return static_cast<float>(std::max<int64_t>(0, now - from)) / 1000.f;
}
// A level counts in full for 80 ms, then fades, so one that stops coming dies away.
float fresh(int64_t at, int64_t now) {
  return std::exp(-static_cast<float>(std::max<int64_t>(0, now - at - 80)) / 180.f);
}
// Syllables on a fixed rhythm: the house talks on it, and so do the eyes when the speaker cannot
// tell how loud it plays.
float talk(float t) {
  const float syllable = std::max(0.f, std::sin(t * kTau * 3.7f));
  const float word = .5f + .5f * std::sin(t * kTau * .63f + 1.2f);
  return syllable * (word > .28f ? 1.f : .12f) * (.55f + .45f * word);
}

// The house of the Home Assistant logo in columns 0 to 14, what it does in columns 17 to 51.
namespace logo {
constexpr uint32_t kBlue = 0x18bcf2, kWhite = 0xf4f8fc, kEye = 0xffffff, kPink = 0xff5f96,
                   kOrange = 0xff6a3d, kCloud = 0x6f8894, kGrey = 0x8f9ba3, kDrop = 0x9fe8ff;
enum class Eyes { Open, Tall, Closed, Happy, Cross };
enum class Mouth { Smile, Round, Flat, Half, Wide, Frown };
struct Point {
  int x, y;
};
constexpr Point kBranches[] = {{9, 11}, {8, 12}, {5, 14}, {6, 15}};

using color::scale;
using fx::lighten;
using paint::nearest;

uint32_t mix(uint32_t a, uint32_t b, float t) {
  return color::mix<color::Rounding::Nearest>(a, b, t);
}

// The house of the Home Assistant logo: 15 x 16, roof at 45 degrees.
void house(Canvas& c, int ox, int oy, uint32_t color) {
  for (int y = 0; y < 16; ++y)
    for (int x = 0; x < 15; ++x)
      if (y >= 7 || std::abs(x - 7) <= y) c.setPixel(ox + x, oy + y, color);
}
// A logo node is a 3x3 disc; its corner towards the branch stays solid.
void node(Canvas& c, int cx, int cy, uint32_t color, Point joint) {
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      const bool soft = dx && dy && !(dx == joint.x && dy == joint.y);
      c.setPixel(cx + dx, cy + dy, soft ? mix(kBlue, color, .45f) : color);
    }
}
constexpr Point kHappy[] = {{-1, 10}, {0, 9}, {1, 10}};
constexpr Point kCross[] = {{-1, 8}, {1, 8}, {0, 9}, {-1, 10}, {1, 10}};
constexpr Point kSmile[] = {{5, 12}, {6, 13}, {7, 13}, {8, 13}, {9, 12}};
constexpr Point kFrown[] = {{5, 14}, {6, 13}, {7, 13}, {8, 13}, {9, 14}};
constexpr Point kRound[] = {{7, 12}, {7, 13}};
constexpr Point kFlat[] = {{6, 13}, {7, 13}, {8, 13}};
template <std::size_t N>
void plot(Canvas& c, int ox, int oy, const Point (&shape)[N], uint32_t color) {
  for (Point p : shape) c.setPixel(ox + p.x, oy + p.y, color);
}
void eyes(Canvas& c, int ox, int oy, Eyes kind, int dx = 0, int dy = 0) {
  ox += dx;
  oy += dy;
  if (kind == Eyes::Happy || kind == Eyes::Cross) {
    for (int centre : {4, 10}) {
      if (kind == Eyes::Happy)
        plot(c, ox + centre, oy, kHappy, kEye);
      else
        plot(c, ox + centre, oy, kCross, kEye);
    }
    return;
  }
  const int top = kind == Eyes::Tall ? 7 : kind == Eyes::Open ? 8 : 10;
  const int rows = kind == Eyes::Tall ? 4 : kind == Eyes::Open ? 3 : 1;
  c.fillRect(ox + 4, oy + top, 2, rows, kEye);
  c.fillRect(ox + 9, oy + top, 2, rows, kEye);
}
// The mouth is unlit LEDs inside the blue.
void mouth(Canvas& c, int ox, int oy, Mouth kind) {
  switch (kind) {
    case Mouth::Smile: return plot(c, ox, oy, kSmile, 0);
    case Mouth::Frown: return plot(c, ox, oy, kFrown, 0);
    case Mouth::Round: return plot(c, ox, oy, kRound, 0);
    case Mouth::Flat: return plot(c, ox, oy, kFlat, 0);
    case Mouth::Half:
    case Mouth::Wide:
      c.fillRect(ox + 6, oy + 12, 3, kind == Mouth::Wide ? 3 : 2, 0);
      if (kind == Mouth::Wide) c.setPixel(ox + 7, oy + 14, kPink);
  }
}
// Rises from below with a one-pixel overshoot during the first 400 ms.
int rise(float u) {
  if (u < .28f) {
    const float e = easeOut(u / .28f);
    return nearest(16.f * (1.f - e) - e);
  }
  return u < .4f ? nearest(-1.f + (u - .28f) / .12f) : 0;
}
// The logo wakes up: its side nodes slide into eyes while the tree fades.
void wake(Canvas& c, int oy, float u, bool listening) {
  const float morph = std::clamp((u - .36f) / .3f, 0.f, 1.f);
  const float e = easeOut(morph);
  house(c, 0, oy, kBlue);
  const uint32_t tree = mix(kWhite, kBlue, e);
  for (int y = 7; y <= 15; ++y) c.setPixel(7, oy + y, tree);
  for (Point b : kBranches) c.setPixel(b.x, oy + b.y, tree);
  node(c, 7, oy + 5, tree, {0, 0});
  if (morph < .55f) {
    node(c, nearest(3 + 1.5f * e), oy + nearest(12 - 3 * e), kWhite, {1, 1});
    node(c, nearest(11 - 1.5f * e), oy + 9, kWhite, {-1, 1});
    return;
  }
  eyes(c, 0, oy, u > .6f && u < .68f ? Eyes::Closed : Eyes::Open);
  mouth(c, 0, oy, listening ? Mouth::Round : Mouth::Smile);
}
void dots(Canvas& c, float u) {
  const int shown = static_cast<int>(11 * std::clamp(u / .45f, 0.f, 1.f));
  for (int i = 0; i < shown; ++i) c.fillRect(19 + 3 * i, 7, 2, 2, scale(kBlue, .35f));
}
// Newest level on the right; older ones move towards the house.
void bars(Canvas& c, const std::array<float, 11>& levels, float gain) {
  for (std::size_t i = 0; i < levels.size(); ++i) {
    const float level = levels[i] * gain, half = .5f + level * 7.f;
    const uint32_t color = mix(kBlue, kWhite, std::max(0.f, level - .45f) * 1.6f);
    const int x = 19 + 3 * static_cast<int>(i);
    for (int y = 0; y < 16; ++y) {
      const float cover = std::clamp(half + .5f - std::abs(y + .5f - 8.f), 0.f, 1.f);
      if (cover <= 0) continue;
      lighten(c, x, y, scale(color, .25f + .75f * cover));
      lighten(c, x + 1, y, scale(color, .25f + .75f * cover));
    }
  }
}
// One arc leaves the mouth every 260 ms, blue near the house, grey far out.
void arcs(Canvas& c, float t) {
  constexpr float period = .26f, speed = 22.f, cx = 8.f, cy = 12.f, squash = 1.15f;
  constexpr int left = 16;
  const int newest = static_cast<int>(t / period);
  for (int n = newest; n >= 0 && n > newest - 9; --n) {
    const float emitted = n * period, r = 6.f + (t - emitted) * speed;
    if (r > 50.f) continue;
    const float syllable = std::clamp(talk(emitted) * 1.3f, 0.f, 1.f);
    const uint32_t color = mix(mix(kBlue, kWhite, syllable * .8f), kGrey, (r - 12.f) / 34.f);
    for (int y = 0; y < c.height(); ++y) {
      const float dy = (y - cy) * squash;
      if (std::abs(dy) > r) continue;
      const int x = nearest(cx + std::sqrt(r * r - dy * dy));
      if (x >= left) lighten(c, x, y, color);
    }
    for (int x = left; x < c.width(); ++x) {
      const float dx = x - cx;
      if (std::abs(dx) > r) continue;
      const float h = std::sqrt(r * r - dx * dx) / squash;
      lighten(c, x, nearest(cy - h), color);
      lighten(c, x, nearest(cy + h), color);
    }
  }
}
void cloud(Canvas& c, int x, int y, int w, int h) {
  for (int i = 2; i < w - 2; ++i) {
    c.setPixel(x + i, y, kCloud);
    c.setPixel(x + i, y + h - 1, kCloud);
  }
  for (int j = 2; j < h - 2; ++j) {
    c.setPixel(x, y + j, kCloud);
    c.setPixel(x + w - 1, y + j, kCloud);
  }
  for (Point p : {Point{1, 1}, Point{w - 2, 1}, Point{1, h - 2}, Point{w - 2, h - 2}})
    c.setPixel(x + p.x, y + p.y, kCloud);
}
void think(Canvas& c, float since) {
  if (since > .05f) c.setPixel(16, 11, scale(kWhite, .55f));
  if (since > .15f) c.fillRect(18, 9, 2, 2, scale(kWhite, .55f));
  if (since <= .25f) return;
  const float grow = easeOut((since - .25f) / .25f);
  cloud(c, 21, 0, std::max(6, nearest(31 * grow)), 13);
  if (grow < 1) return;
  for (int i = 0; i < 3; ++i) {
    const float lift = std::max(0.f, std::sin(since * kTau * 1.5f - i * .9f));
    c.fillRect(28 + 7 * i, 5 - nearest(lift * 2), 3, 3, lift > .55f ? kWhite : kBlue);
  }
}
}  // namespace logo

// Two eyes of the assistant's own, anti-aliased in a float frame.
namespace warm {
constexpr float kPi = 3.14159265f;

struct Rgb {
  float r, g, b;
};
constexpr Rgb rgb(uint32_t c) {
  return {((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f};
}
// Warm colours of the assistant's own, nothing of Home Assistant's blue: a light top, the main
// colour below it, a deep one for cheeks and errors, and a warm white glint.
constexpr Rgb kLight = rgb(0xffe3b8), kMain = rgb(0xff7a3d), kDeep = rgb(0xff2f6d),
              kGlint = rgb(0xfff8f0);
constexpr float kEyeX[] = {17.f, 35.f};
constexpr float kEyeY = 8.f, kEye = 6.f;
// The first opening, from the wake word on.
constexpr float kWake = .9f;

Rgb mix(Rgb a, Rgb b, float t) {
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}
// Overshoots a little before it settles, so the eyes pop open.
float easeBack(float t) {
  constexpr float s = 1.9f;
  t = clamp01(t) - 1;
  return 1 + t * t * ((s + 1) * t + s);
}
// How much of a pixel a shape covers, from the distance of the pixel's centre to the shape's edge.
float cover(float distance) { return clamp01(.5f - distance); }
float roundedBox(float x, float y, float cx, float cy, float hw, float hh, float r) {
  const float qx = std::abs(x - cx) - hw + r, qy = std::abs(y - cy) - hh + r;
  return std::hypot(std::max(qx, 0.f), std::max(qy, 0.f)) + std::min(std::max(qx, qy), 0.f) - r;
}
float segment(float x, float y, float ax, float ay, float bx, float by) {
  const float px = x - ax, py = y - ay, vx = bx - ax, vy = by - ay;
  const float h = clamp01((px * vx + py * vy) / (vx * vx + vy * vy));
  return std::hypot(px - vx * h, py - vy * h);
}
// A blink: open at 1, nearly shut halfway through its 160 ms.
float lid(float t) { return t >= 0 && t < .16f ? 1 - .9f * std::sin(kPi * t / .16f) : 1.f; }

class Frame {
 public:
  explicit Frame(float* light) : light_(light) {}
  // Lays colour over what is there, as much as the shape covers the pixel.
  void paint(int x, int y, Rgb c, float k) {
    if (k <= 0 || x < 0 || y < 0 || x >= kW || y >= kH) return;
    k = std::min(k, 1.f);
    float* p = light_ + (y * kW + x) * 3;
    p[0] += (c.r - p[0]) * k;
    p[1] += (c.g - p[1]) * k;
    p[2] += (c.b - p[2]) * k;
  }
  // Adds light, up to full brightness.
  void glow(int x, int y, Rgb c, float k) {
    if (k <= 0 || x < 0 || y < 0 || x >= kW || y >= kH) return;
    float* p = light_ + (y * kW + x) * 3;
    p[0] = std::min(1.f, p[0] + c.r * k);
    p[1] = std::min(1.f, p[1] + c.g * k);
    p[2] = std::min(1.f, p[2] + c.b * k);
  }

 private:
  float* light_;
};

// Calls draw(x, y, px, py) for the pixels around a point, px and py being the pixel's centre.
template <typename Draw>
void around(float cx, float cy, float rx, float ry, Draw&& draw) {
  const int x0 = std::max(0, static_cast<int>(std::floor(cx - rx))),
            x1 = std::min(kW - 1, static_cast<int>(std::ceil(cx + rx)));
  const int y0 = std::max(0, static_cast<int>(std::floor(cy - ry))),
            y1 = std::min(kH - 1, static_cast<int>(std::ceil(cy + ry)));
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) draw(x, y, x + .5f, y + .5f);
}

// One eye: a rounded box, light at the top and the main colour below, with a glint at the top
// left. A hole turns it into a ring.
void eye(Frame& f, float cx, float cy, float hw, float hh, float k = 1, float hole = 0,
         float radius = 3.6f) {
  hh = std::max(hh, .55f);
  const float r = std::min({radius, hh, hw});
  around(cx, cy, hw + 1, hh + 1, [&](int x, int y, float px, float py) {
    float d = roundedBox(px, py, cx, cy, hw, hh, r);
    if (hole > 0) d = std::max(d, hole - std::hypot(px - cx, py - cy));
    f.paint(x, y, mix(kLight, kMain, clamp01((py - (cy - hh)) / (2 * hh))), cover(d) * k);
  });
  if (hh <= 3.5f || hole > 0) return;
  const float gx = cx - hw + 3.1f, gy = cy - hh + 2.9f;
  around(gx, gy, 2, 2, [&](int x, int y, float px, float py) {
    f.paint(x, y, kGlint, cover(std::hypot(px - gx, py - gy) - .95f) * .85f * k);
  });
}

// Three arcs at each side: they come in while the assistant listens and go out while it answers.
void waves(Frame& f, float t, float level, bool inward) {
  const float strength = std::min(1.f, level * 1.3f);
  if (strength <= 0) return;
  const Rgb color = mix(kMain, kLight, std::min(1.f, level) * .6f);
  for (int side : {1, -1})
    for (int n = 0; n < 3; ++n) {
      const float phase = std::fmod(t * 1.5f + n / 3.f, 1.f);
      const float front = inward ? 51.5f - phase * 9 : 42.5f + phase * 9;
      const float centre = inward ? front + 12 : front - 12;
      const float k = std::sin(kPi * phase) * strength;
      for (int y = 0; y < kH; ++y) {
        const float py = y + .5f;
        if (std::abs(py - kEyeY) >= 7.2f) continue;
        for (int i = 0; i < 10; ++i) {
          const int x = side == 1 ? kW - 10 + i : i;
          const float from = side == 1 ? x + .5f : kW - (x + .5f);
          const float d = std::abs(std::hypot(from - centre, py - kEyeY) - 12) - .5f;
          f.glow(x, y, color, cover(d) * k);
        }
      }
    }
}

// The eyes open: first wide, then tall with a little overshoot, then one blink.
void wake(Frame& f, float u) {
  const float hw = .6f + 5.4f * easeOut(u / .15f);
  const float hh = .6f + 5.4f * (u > .12f ? easeBack((u - .12f) / .45f) : 0.f);
  for (float cx : kEyeX) eye(f, cx, kEyeY, hw, hh * lid(u - .68f));
}

// Open eyes that grow with the voice they hear and blink every three seconds.
void listen(Frame& f, float t, float level, float open) {
  const float hh = (kEye + 1.1f * level) * lid(std::fmod(t, 3.f) - 2.1f) * open;
  for (float cx : kEyeX) eye(f, cx, kEyeY - .8f * level, kEye - .5f * level, hh);
  waves(f, t, level, true);
}

// The eyes become dim rings, and a light runs round each, the two in opposite directions.
void think(Frame& f, float t) {
  const float m = easeInOut(t / .3f), dim = 1 - .8f * easeInOut((t - .25f) / .3f),
              show = easeInOut((t - .3f) / .3f);
  for (int i = 0; i < 2; ++i) {
    const float cx = kEyeX[i], size = kEye - .4f * m;
    eye(f, cx, kEyeY, size, size, dim, 3.7f * m, 3.6f + 2 * m);
    if (show <= 0) continue;
    const float turn = i == 0 ? 1.f : -1.f;
    const float head = turn * t * kTau * 1.1f + (i == 0 ? 0 : kPi);
    around(cx, kEyeY, 6.5f, 6.5f, [&](int x, int y, float px, float py) {
      const float ring = cover(std::abs(std::hypot(px - cx, py - kEyeY) - 4.65f) - .95f);
      if (ring <= 0) return;
      float behind = std::fmod(turn * (head - std::atan2(py - kEyeY, px - cx)), kTau);
      if (behind < 0) behind += kTau;
      const float tail = std::pow(clamp01(1 - behind / (1.3f * kPi)), 1.7f);
      f.glow(x, y, kMain, ring * tail * show);
      f.glow(x, y, kLight, ring * std::pow(tail, 6.f) * show);
    });
  }
}

// Smiling eyes, two arcs that bob with the voice, with rosy cheeks below them.
void smile(Frame& f, float t, float level, float k = 1, float drop = 0) {
  const float radius = 5.1f * easeBack(t / .35f), dy = drop - 1.7f * level;
  for (float cx : kEyeX) {
    const float cy = kEyeY + 2.7f + dy;
    around(cx, cy - radius / 2, radius + 2, radius / 2 + 2.5f,
           [&](int x, int y, float px, float py) {
             const float d =
                 py <= cy ? std::abs(std::hypot(px - cx, py - cy) - radius) - 1.2f
                          : std::min(std::hypot(px - cx + radius, py - cy),
                                     std::hypot(px - cx - radius, py - cy)) -
                                1.2f;
             const float tone = clamp01((py - (cy - radius - 1)) / (radius + 2));
             f.paint(x, y, mix(kLight, kMain, tone), cover(d) * k);
           });
  }
  for (float cx : {13.f, 39.f}) {
    const float cy = 13.5f + dy * .5f;
    around(cx, cy, 2, 1.5f, [&](int x, int y, float px, float py) {
      f.paint(x, y, kDeep, cover(roundedBox(px, py, cx, cy, 1.1f, .55f, .5f)) * .9f * k);
    });
  }
  waves(f, t, level * k, false);
}

// After an answer the smile stays a moment, then sinks and fades.
void settle(Frame& f, float u) {
  const float gone = easeInOut((u - .15f) / .45f);
  smile(f, 1, 0, 1 - gone, 1.2f * gone);
}

// Open eyes close to a line, which fades.
void close(Frame& f, float u) {
  const float hh = kEye * (1 - easeOut(u / .45f));
  for (float cx : kEyeX) eye(f, cx, kEyeY, kEye, hh, 1 - easeInOut((u - .3f) / .4f));
}

// Crossed eyes that shake their head, then fade.
void cross(Frame& f, float t) {
  const float shake = t < .6f ? std::sin(t * 38.f) * 1.4f * (1 - t / .6f) : 0.f;
  const float k = 1 - easeInOut((t - 1.1f) / .4f);
  for (float x0 : kEyeX) {
    const float cx = x0 + shake;
    around(cx, kEyeY, 5, 5, [&](int x, int y, float px, float py) {
      const float d = std::min(segment(px, py, cx - 3.2f, kEyeY - 3.2f, cx + 3.2f, kEyeY + 3.2f),
                               segment(px, py, cx - 3.2f, kEyeY + 3.2f, cx + 3.2f, kEyeY - 3.2f)) -
                      .85f;
      f.paint(x, y, mix(kMain, kDeep, clamp01((py - (kEyeY - 4)) / 8)), cover(d) * k);
    });
  }
}

uint8_t channel(float v) { return static_cast<uint8_t>(std::lround(clamp01(v) * 255.f)); }
}  // namespace warm
}  // namespace

void VoiceOverlay::reset(int64_t now) {
  levels_.fill(0);
  envelope_ = voice_ = 0;
  began_ = audioAt_ = phaseAt_ = openedAt_ = now;
  speechAt_ = -1;
  synthetic_ = false;
  phase_ = before_ = Phase::Starting;
}
void VoiceOverlay::audio(const int16_t* samples, std::size_t count, int64_t now) {
  if (!samples || count == 0 || now < audioAt_) return;
  const double rms = pcmRms(samples, count);
  const float level = static_cast<float>(
      std::clamp((20. * std::log10(std::max(1., rms) / 32768.) + 48.) / 38., 0., 1.));
  const float elapsed = static_cast<float>(std::max<int64_t>(1, now - audioAt_));
  const float weight = 1.f - std::exp(-elapsed / (level > envelope_ ? 35.f : 180.f));
  envelope_ += (level - envelope_) * weight;
  std::move(levels_.begin() + 1, levels_.end(), levels_.begin());
  levels_.back() = envelope_;
  audioAt_ = now;
}
void VoiceOverlay::speech(float level, int64_t now) {
  synthetic_ = level < 0;
  if (synthetic_ || now < speechAt_) return;
  level = std::min(level, 1.f);
  const float elapsed =
      speechAt_ < 0 ? 1.f : static_cast<float>(std::max<int64_t>(1, now - speechAt_));
  const float weight = 1.f - std::exp(-elapsed / (level > voice_ ? 35.f : 180.f));
  voice_ += (level - voice_) * weight;
  speechAt_ = now;
}
void VoiceOverlay::draw(Canvas& c, Phase phase, int64_t now) {
  if (phase != phase_) {
    const auto open = [](Phase p) { return p == Phase::Starting || p == Phase::Listening; };
    if (open(phase) && !open(phase_)) openedAt_ = now;
    before_ = phase_;
    phase_ = phase;
    phaseAt_ = now;
  }
  if (look_ == Look::Eyes)
    drawEyes(c, phase, now);
  else
    drawHouse(c, phase, now);
}
void VoiceOverlay::drawHouse(Canvas& c, Phase phase, int64_t now) const {
  using namespace logo;
  // The house has no closing: the clock is back at once.
  if (phase == Phase::Closing) return;
  c.clear(0);
  if (c.width() < kW || c.height() < kH) return;
  const float u = seconds(began_, now), since = seconds(phaseAt_, now);
  const float stale = fresh(audioAt_, now);
  const bool blink = std::fmod(u, 2.7f) > 2.58f;
  const bool listening = phase == Phase::Listening;
  if (u < .75f && (listening || phase == Phase::Starting)) {
    wake(c, rise(u), u, listening);
    dots(c, u);
    if (listening) bars(c, levels_, stale * std::clamp((u - .3f) / .3f, 0.f, 1.f));
    return;
  }
  switch (phase) {
    case Phase::Starting:
      house(c, 0, 0, kBlue);
      eyes(c, 0, 0, blink ? Eyes::Closed : Eyes::Open);
      mouth(c, 0, 0, Mouth::Smile);
      dots(c, 1);
      break;
    case Phase::Listening: {
      const float envelope = levels_.back() * stale;
      const int oy = envelope > .55f ? -1 : 0;
      house(c, 0, oy, kBlue);
      eyes(c, 0, oy, blink ? Eyes::Closed : envelope > .8f ? Eyes::Tall : Eyes::Open);
      mouth(c, 0, oy, Mouth::Round);
      bars(c, levels_, stale);
      break;
    }
    case Phase::Processing:
      house(c, 0, 0, kBlue);
      eyes(c, 0, 0, blink ? Eyes::Closed : Eyes::Open, static_cast<int>(since / 1.1f) % 2 ? -1 : 1,
           -1);
      mouth(c, 0, 0, Mouth::Flat);
      think(c, since);
      break;
    case Phase::Speaking: {
      house(c, 0, 0, kBlue);
      eyes(c, 0, 0, Eyes::Happy);
      c.setPixel(2, 12, kPink);
      c.setPixel(12, 12, kPink);
      const float open = talk(since);
      mouth(c, 0, 0, open > .6f ? Mouth::Wide : open > .2f ? Mouth::Half : Mouth::Flat);
      arcs(c, since);
      break;
    }
    case Phase::Closing:
      break;
    case Phase::Error: {
      const int ox = since < .6f ? nearest(std::sin(since * 38.f) * 1.4f * (1.f - since / .6f)) : 0;
      house(c, ox, 0, scale(kBlue, .55f));
      eyes(c, ox, 0, Eyes::Cross);
      mouth(c, ox, 0, Mouth::Frown);
      const float drop = std::fmod(since * 7.f, 8.f);
      if (drop < 6) {
        c.setPixel(17, 2 + static_cast<int>(drop), kDrop);
        if (drop > .8f) c.setPixel(17, 1 + static_cast<int>(drop), scale(kDrop, .4f));
      }
      if (since > 1.2f || std::fmod(since * 3.f, 1.f) < .65f) {
        c.fillRect(33, 2, 2, 7, kOrange);
        c.fillRect(33, 11, 2, 2, kOrange);
      }
      break;
    }
  }
}
void VoiceOverlay::drawEyes(Canvas& c, Phase phase, int64_t now) {
  using namespace warm;
  const float u = seconds(began_, now), since = seconds(phaseAt_, now);
  // Closing and the end of an error show the clock again, faded in under the eyes.
  const float reveal = phase == Phase::Closing ? easeInOut((since - .2f) / .5f)
                       : phase == Phase::Error ? easeInOut((since - 1.1f) / .4f)
                                               : 0.f;
  if (c.width() < kW || c.height() < kH) {
    c.clear(0);
    return;
  }
  if (reveal <= 0) c.clear(0);
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      const uint32_t p = reveal > 0 ? c.getPixel(x, y) : 0;
      float* light = &light_[(y * kW + x) * 3];
      light[0] = ((p >> 16) & 255) / 255.f * reveal;
      light[1] = ((p >> 8) & 255) / 255.f * reveal;
      light[2] = (p & 255) / 255.f * reveal;
    }
  Frame f(light_.data());
  const float heard = envelope_ * fresh(audioAt_, now);
  switch (phase) {
    case Phase::Starting:
    case Phase::Listening: {
      const float level = phase == Phase::Listening ? heard : 0.f;
      const bool first = openedAt_ <= began_;
      if (first && u < kWake) {
        wake(f, u);
        waves(f, u, level * clamp01((u - .3f) / .3f), true);
      } else {
        // After an answer that asks back, the eyes pop open again.
        listen(f, u, first ? level * clamp01((u - kWake) / .3f) : level,
               first ? 1.f : easeBack(seconds(openedAt_, now) / .35f));
      }
      break;
    }
    case Phase::Processing:
      think(f, since);
      break;
    case Phase::Speaking:
      smile(f, since,
            synthetic_ ? talk(since) : speechAt_ < 0 ? 0.f : voice_ * fresh(speechAt_, now));
      break;
    case Phase::Closing:
      if (before_ == Phase::Speaking)
        settle(f, since);
      else
        close(f, since);
      break;
    case Phase::Error:
      cross(f, since);
      break;
  }
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      const float* light = &light_[(y * kW + x) * 3];
      c.setPixel(x, y,
                 static_cast<uint32_t>(channel(light[0])) << 16 |
                     static_cast<uint32_t>(channel(light[1])) << 8 | channel(light[2]));
    }
}
}  // namespace awtrix::tc002::voice
