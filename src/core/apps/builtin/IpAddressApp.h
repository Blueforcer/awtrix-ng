#pragma once

#include <algorithm>
#include <string>

#include "core/apps/IApp.h"
#include "core/render/TextRenderer.h"

namespace awtrix {

class IpAddressApp : public IApp {
 public:
  const std::string& id() const override { return id_; }

  void render(Canvas& c, const RenderCtx& ctx) override {
    const auto& wifi = ctx.runtime->wifi;
    const std::string& address = wifi.phase == net::LinkPhase::Connected &&
                                         !wifi.endpoint.empty() && wifi.endpoint != "0.0.0.0"
                                     ? wifi.endpoint
                                     : noWifi_;
    const auto metrics = text::measure(*ctx.font, address);
    int x = (c.width() - metrics.inkWidth()) / 2;
    if (metrics.inkWidth() > c.width()) {
      constexpr int64_t kHoldMs = 800;
      constexpr int64_t kPixelsPerSecond = 24;
      const int distance = metrics.inkWidth() - c.width();
      const int64_t travelMs = (distance * 1000LL + kPixelsPerSecond - 1) / kPixelsPerSecond;
      const int64_t elapsed = ctx.shownSinceMs < 0
                                  ? 0
                                  : std::max<int64_t>(0, ctx.nowMs - ctx.shownSinceMs);
      const int64_t phase = elapsed % (2 * kHoldMs + travelMs);
      const int64_t moving = std::min(travelMs, std::max<int64_t>(0, phase - kHoldMs));
      x = -static_cast<int>(std::min<int64_t>(distance, moving * kPixelsPerSecond / 1000));
    }
    text::drawText(c, *ctx.font, x - metrics.inkLeft, (c.height() - 8) / 2 + 6,
                   address, ctx.settings->textColor);
  }

 private:
  std::string id_ = "IP";
  const std::string noWifi_ = "NO WIFI";
};

}
