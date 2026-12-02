#include "platform/linux/tls/ClientIdentity.h"

#include <algorithm>
#include <cstdio>
#include <openssl/asn1.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>

namespace awtrix::tls {
namespace {

std::shared_ptr<const ClientIdentity> refuse(std::string& field, std::string& error,
                                             const char* part, const char* reason) {
  ERR_clear_error();
  field = part;
  error = reason;
  return nullptr;
}

std::string nameText(const X509_NAME* name) {
  std::unique_ptr<BIO, decltype(&BIO_free)> out(BIO_new(BIO_s_mem()), BIO_free);
  if (!out || X509_NAME_print_ex(out.get(), name, 0, XN_FLAG_RFC2253 & ~ASN1_STRFLGS_ESC_MSB) < 0)
    return {};
  char* data = nullptr;
  const long size = BIO_get_mem_data(out.get(), &data);
  return size > 0 ? std::string(data, static_cast<size_t>(size)) : std::string();
}

// Seconds since 1970, or 0. OpenSSL counts, so no platform's timegm is needed.
std::time_t timeOf(const ASN1_TIME* time) {
  using TimePtr = std::unique_ptr<ASN1_TIME, decltype(&ASN1_TIME_free)>;
  const TimePtr epoch(ASN1_TIME_set(nullptr, 0), ASN1_TIME_free);
  int days = 0, seconds = 0;
  if (!time || !epoch || ASN1_TIME_diff(&days, &seconds, epoch.get(), time) != 1) return 0;
  return static_cast<std::time_t>(days) * 86400 + seconds;
}

// ISO 8601 in UTC, for example 2027-03-01T10:00:00Z.
std::string timeText(const ASN1_TIME* time) {
  std::tm parts{};
  char text[64];
  if (!time || ASN1_TIME_to_tm(time, &parts) != 1) return {};
  std::snprintf(text, sizeof text, "%04d-%02d-%02dT%02d:%02d:%02dZ", parts.tm_year + 1900,
                parts.tm_mon + 1, parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec);
  return text;
}

// The certificates after the first, as the stack OpenSSL copies them from.
struct Chain {
  explicit Chain(const std::vector<X509Ptr>& certificates) {
    for (size_t i = 1; items && i < certificates.size(); ++i)
      if (!sk_X509_push(items, certificates[i].get())) {
        sk_X509_free(items);
        items = nullptr;
      }
  }
  ~Chain() { sk_X509_free(items); }
  Chain(const Chain&) = delete;
  Chain& operator=(const Chain&) = delete;
  STACK_OF(X509)* items = sk_X509_new_null();
};

}

ClientIdentity::ClientIdentity(std::vector<X509Ptr> chain, KeyPtr key)
    : chain_(std::move(chain)), key_(std::move(key)) {
  X509* leaf = chain_.front().get();
  subject_ = nameText(X509_get_subject_name(leaf));
  issuer_ = nameText(X509_get_issuer_name(leaf));
  notBefore_ = timeOf(X509_get0_notBefore(leaf));
  notAfter_ = timeOf(X509_get0_notAfter(leaf));
  notAfterText_ = timeText(X509_get0_notAfter(leaf));
}

ClientIdentity::~ClientIdentity() = default;

std::shared_ptr<const ClientIdentity> ClientIdentity::fromPem(
    const std::string& certificates, const std::string& key, std::time_t now, std::string& field,
    std::string& error) {
  // OpenSSL would ask for a passphrase nobody can type; say what is wrong instead.
  if (key.find("ENCRYPTED") != std::string::npos)
    return refuse(field, error, "key", "expected an unencrypted key");
  auto chain = readCertificates(certificates);
  if (chain.empty()) return refuse(field, error, "certificate", "invalid certificate");
  KeyPtr privateKey = readPrivateKey(key);
  if (!privateKey) return refuse(field, error, "key", "invalid key");
  const auto belongs = [&privateKey](const X509Ptr& certificate) {
    return X509_check_private_key(certificate.get(), privateKey.get()) == 1;
  };
  const auto own = std::find_if(chain.begin(), chain.end(), belongs);
  if (own == chain.end()) return refuse(field, error, "key", "key does not match");
  std::rotate(chain.begin(), own, own + 1);
  ERR_clear_error();
  X509* leaf = chain.front().get();
  if (now && (X509_cmp_time(X509_get0_notAfter(leaf), &now) <= 0 ||
              X509_cmp_time(X509_get0_notBefore(leaf), &now) >= 0))
    return refuse(field, error, "certificate", "certificate not valid now");
  if (X509_check_purpose(leaf, X509_PURPOSE_SSL_CLIENT, 0) != 1)
    return refuse(field, error, "certificate", "certificate not for client authentication");
  std::shared_ptr<ClientIdentity> identity(
      new ClientIdentity(std::move(chain), std::move(privateKey)));
  // The key sizes and signature digests of the certificate and its chain must pass the policy's
  // security level, or OpenSSL would refuse to present them on every connection.
  ContextPtr probe(SSL_CTX_new(TLS_client_method()), SSL_CTX_free);
  if (!probe || !applyPolicy(*probe) || !identity->install(nullptr, probe.get()))
    return refuse(field, error, "certificate", "certificate too weak");
  ERR_clear_error();
  return identity;
}

bool ClientIdentity::install(SSL* ssl, SSL_CTX* context) const {
  Chain chain(chain_);
  X509* leaf = chain_.front().get();
  const bool installed = chain.items &&
      (ssl ? SSL_use_cert_and_key(ssl, leaf, key_.get(), chain.items, 1)
           : SSL_CTX_use_cert_and_key(context, leaf, key_.get(), chain.items, 1)) == 1;
  ERR_clear_error();
  return installed;
}

bool ClientIdentity::use(SSL& ssl) const { return install(&ssl, nullptr); }

void ClientIdentitySlot::set(std::shared_ptr<const ClientIdentity> identity) {
  std::lock_guard<std::mutex> lock(mutex_);
  identity_ = std::move(identity);
}

std::shared_ptr<const ClientIdentity> ClientIdentitySlot::get() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return identity_;
}

}
