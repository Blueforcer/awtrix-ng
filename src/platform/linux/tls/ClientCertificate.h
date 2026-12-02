#pragma once

#include <cstddef>
#include <ctime>
#include <functional>
#include <memory>
#include <string>

#include "platform/host/PrivateStore.h"
#include "platform/linux/tls/ClientIdentity.h"

namespace awtrix::tls {

// The certificate the LAN service's MQTT client logs in with, and its private key. Both are kept
// in a private directory beside the data directory, so no file route, listing or backup reaches
// the key; only the certificate's names and dates are ever reported. A stored certificate that
// cannot be read back is Unusable and nothing is presented. Main loop only; the transport
// presents what slot() holds, from its next connection on.
class ClientCertificate {
 public:
  enum class State { None, Valid, Expiring, Expired, Unusable };
  // The directory beside the data directory.
  static constexpr const char* kDirectory = "mqtt-private";
  static constexpr std::size_t kMaxCertificateBytes = 64 * 1024;
  static constexpr std::size_t kMaxKeyBytes = 16 * 1024;
  // Expiring: at most a fifth of the certificate's lifetime is left, and at most this many days.
  static constexpr std::time_t kWarnDays = 30;

  // now: the wall clock, or 0 while it is not set.
  ClientCertificate(std::string directory, std::function<std::time_t()> now);
  std::shared_ptr<const ClientIdentitySlot> slot() const { return slot_; }
  // Checks, saves and presents certificate and key, and wipes key. field names the part at
  // fault, certificate or key, or is empty when the record could not be saved.
  bool upload(const std::string& certificate, std::string& key, std::string& field,
              std::string& error);
  bool remove();
  State state() const;
  std::shared_ptr<const ClientIdentity> identity() const { return identity_; }

 private:
  os::PrivateStore store_;
  std::function<std::time_t()> now_;
  std::shared_ptr<ClientIdentitySlot> slot_ = std::make_shared<ClientIdentitySlot>();
  std::shared_ptr<const ClientIdentity> identity_;
  bool unusable_ = false;
};

}
