#pragma once

#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "platform/linux/tls/TlsPolicy.h"

namespace awtrix::tls {

// The certificate a TLS client logs in with, its chain and private key, checked to belong
// together. Immutable, so a connection thread can present it while the main loop replaces it.
class ClientIdentity {
 public:
  // The certificate the key belongs to may stand anywhere in certificates; the others are its
  // chain. now is 0 while the clock is not set, and the validity period is then not checked.
  // Refuses an encrypted key, a certificate that is not for client authentication and one the
  // policy's security level rejects, with its chain. field names the part at fault: certificate
  // or key.
  static std::shared_ptr<const ClientIdentity> fromPem(const std::string& certificates,
                                                       const std::string& key, std::time_t now,
                                                       std::string& field, std::string& error);
  ~ClientIdentity();
  // Presents certificate, chain and key on one connection. The context stays as it is.
  bool use(SSL& ssl) const;
  // RFC 2253, for example "CN=awtrix,O=Home".
  const std::string& subject() const { return subject_; }
  const std::string& issuer() const { return issuer_; }
  std::time_t notBefore() const { return notBefore_; }
  std::time_t notAfter() const { return notAfter_; }
  // notAfter in ISO 8601, UTC: 2027-03-01T10:00:00Z.
  const std::string& notAfterText() const { return notAfterText_; }

  ClientIdentity(const ClientIdentity&) = delete;
  ClientIdentity& operator=(const ClientIdentity&) = delete;

 private:
  ClientIdentity(std::vector<X509Ptr> chain, KeyPtr key);
  bool install(SSL* ssl, SSL_CTX* context) const;
  std::vector<X509Ptr> chain_;
  KeyPtr key_;
  std::string subject_, issuer_, notAfterText_;
  std::time_t notBefore_ = 0, notAfter_ = 0;
};

// The identity a TLS client presents: the main loop sets it, connection threads read it.
class ClientIdentitySlot {
 public:
  void set(std::shared_ptr<const ClientIdentity> identity);
  std::shared_ptr<const ClientIdentity> get() const;

 private:
  mutable std::mutex mutex_;
  std::shared_ptr<const ClientIdentity> identity_;
};

}
