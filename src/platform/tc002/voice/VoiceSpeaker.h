#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "platform/posix/Hold.h"

namespace awtrix::net {
class DownloadProgress;
}

namespace awtrix::tc002::voice {

class VoiceSpeaker {
 public:
  virtual ~VoiceSpeaker() = default;
  virtual bool available() const = 0;
  virtual posix::Hold claimVoiceChannel() = 0;
  virtual posix::Hold holdMusic() = 0;
  virtual bool quiet() const = 0;
  virtual bool play(const std::string& path) = 0;
  // An MP3 that is still downloading, played while it loads; false when this speaker cannot.
  virtual bool playLoading(std::shared_ptr<const net::DownloadProgress> /*download*/) { return false; }
  virtual void stop() = 0;
  virtual bool finished() const = 0;
  virtual bool heard() const = 0;
  // Whether what plays can be heard by now: false while it waits in the speaker's queue. A speaker
  // that cannot tell answers heard().
  virtual bool audible(int64_t /*now*/) const { return heard(); }
  // How loud what plays is as it is heard, 0 to 1; false when this speaker cannot tell.
  virtual bool level(int64_t /*now*/, float& /*out*/) { return false; }
};

}
