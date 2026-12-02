#include "../support.h"
#include "../LogLines.h"
#include <arpa/inet.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

#include "persistence/DeviceConfig.h"
#include "persistence/SystemConfigApply.h"
#include "platform/linux/host/HostStore.h"
#include "platform/linux/host/vendor/httplib.h"
#include "platform/linux/LinuxMqttTls.h"
#include "platform/linux/net/HttpClient.h"
#include "platform/linux/tls/BrokerTrust.h"
#include "platform/linux/tls/BrokerTrustApi.h"
#include "platform/linux/tls/ClientCertificate.h"
#include "platform/linux/tls/ClientIdentity.h"
#include "platform/linux/tls/ServerIdentity.h"
#include "platform/linux/tls/TlsPolicy.h"
#include "platform/linux/tls/TlsTrust.h"

using namespace awtrix;
using namespace awtrix::tls;

namespace {

int& failures = awtrix::test::failures();

using awtrix::test::check;
using awtrix::test::logAfter;
using awtrix::test::logMark;

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int availablePort() {
  const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t size = sizeof(address);
  const bool okay = fd >= 0 && ::bind(fd, reinterpret_cast<sockaddr*>(&address), size) == 0 &&
      ::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &size) == 0;
  if (fd >= 0) ::close(fd);
  return okay ? ntohs(address.sin_port) : 0;
}

std::string pem(BIO* bio) {
  char* data = nullptr;
  const long size = BIO_get_mem_data(bio, &data);
  std::string text(data, static_cast<size_t>(size));
  BIO_free(bio);
  return text;
}

struct Pair {
  std::string certificate, key;
};

// What issued() makes beyond the subject alternative name: the common name, the extended key
// usage, an RSA key instead of P-256, and the validity in seconds from now.
struct Options {
  std::string commonName;
  std::string usage;
  bool rsa = false;
  size_t rsaBits = 2048;
  long from = -3600, until = 86400;
};

// A CA (san empty, issuer null), a self-signed certificate (issuer null) or one the CA in issuer
// signed, as options say.
Pair issued(const std::string& san, const Pair* issuer, const Options& options) {
  KeyPtr key(options.rsa ? EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", options.rsaBits)
                         : EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256"),
             EVP_PKEY_free);
  X509Ptr certificate(X509_new(), X509_free);
  X509_set_version(certificate.get(), X509_VERSION_3);
  static long serial = 1;
  ASN1_INTEGER_set(X509_get_serialNumber(certificate.get()), ++serial);
  X509_gmtime_adj(X509_getm_notBefore(certificate.get()), options.from);
  X509_gmtime_adj(X509_getm_notAfter(certificate.get()), options.until);
  const std::string name = !options.commonName.empty() ? options.commonName : san.empty() ? "Test CA" : "server";
  X509_NAME_add_entry_by_txt(X509_get_subject_name(certificate.get()), "CN", MBSTRING_UTF8,
                             reinterpret_cast<const unsigned char*>(name.c_str()), -1, -1, 0);
  X509_set_pubkey(certificate.get(), key.get());
  X509Ptr issuerCertificate(nullptr, X509_free);
  KeyPtr issuerKey(nullptr, EVP_PKEY_free);
  if (issuer) {
    issuerCertificate = std::move(readCertificates(issuer->certificate).front());
    issuerKey = readPrivateKey(issuer->key);
  }
  X509_set_issuer_name(certificate.get(), X509_get_subject_name(issuer ? issuerCertificate.get() : certificate.get()));
  X509V3_CTX context;
  X509V3_set_ctx(&context, issuer ? issuerCertificate.get() : certificate.get(), certificate.get(), nullptr, nullptr, 0);
  const auto add = [&](int nid, const std::string& value) {
    X509_EXTENSION* extension = X509V3_EXT_conf_nid(nullptr, &context, nid, value.c_str());
    X509_add_ext(certificate.get(), extension, -1);
    X509_EXTENSION_free(extension);
  };
  if (san.empty()) {
    add(NID_basic_constraints, "critical,CA:TRUE");
    add(NID_key_usage, "critical,keyCertSign,cRLSign");
  } else {
    add(NID_basic_constraints, "critical,CA:FALSE");
    add(NID_subject_alt_name, san);
    if (!options.usage.empty()) add(NID_ext_key_usage, options.usage);
  }
  X509_sign(certificate.get(), issuer ? issuerKey.get() : key.get(), EVP_sha256());
  BIO* certificateOut = BIO_new(BIO_s_mem());
  PEM_write_bio_X509(certificateOut, certificate.get());
  BIO* keyOut = BIO_new(BIO_s_mem());
  PEM_write_bio_PrivateKey(keyOut, key.get(), nullptr, nullptr, 0, nullptr, nullptr);
  return {pem(certificateOut), pem(keyOut)};
}

// A CA (san empty, issuer null), a self-signed server certificate (issuer null) or one the CA in
// issuer signed; valid from an hour ago for days.
Pair issued(const std::string& san, const Pair* issuer, long days = 1) {
  Options options;
  options.until = days * 86400;
  return issued(san, issuer, options);
}

// A client certificate the CA in issuer signed for name.
Pair clientOf(const Pair& issuer, const std::string& name, Options options = {}) {
  options.commonName = name;
  return issued("DNS:" + name + ".test", &issuer, options);
}

std::string commonName(X509* certificate) {
  const X509_NAME* subject = X509_get_subject_name(certificate);
  const int index = X509_NAME_get_index_by_NID(subject, NID_commonName, -1);
  const ASN1_STRING* text = index < 0 ? nullptr : X509_NAME_ENTRY_get_data(X509_NAME_get_entry(subject, index));
  return text ? std::string(reinterpret_cast<const char*>(ASN1_STRING_get0_data(text)),
                            static_cast<size_t>(ASN1_STRING_length(text)))
              : std::string();
}

std::string fingerprintOf(const Pair& pair) { return fingerprint(readCertificates(pair.certificate).front().get()); }

// A TLS listener with one identity; an MQTT connect only needs its handshake.
struct Broker {
  std::shared_ptr<const ServerIdentity> identity;
  std::unique_ptr<httplib::Server> server;
  std::thread thread;
  int port = availablePort();
  explicit Broker(const Pair& pair) {
    std::string error;
    identity = ServerIdentity::fromPem(pair.certificate, pair.key, std::time(nullptr), error);
    check(identity != nullptr, "broker identity: " + error);
    if (identity) server = newTlsServer(*identity);
    check(server && server->bind_to_port("127.0.0.1", port), "broker listens");
    if (!server) return;
    thread = std::thread([this] { server->listen_after_bind(); });
    server->wait_until_ready();
  }
  ~Broker() {
    if (server) server->stop();
    if (thread.joinable()) thread.join();
  }
};

// A listener that hands each of its first connections to serve on its own thread, then closes it.
struct RawBroker {
  int listener = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  int port = 0;
  std::thread thread;
  RawBroker(int connections, std::function<void(int)> serve) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(address);
    const bool listening = listener >= 0 && ::bind(listener, reinterpret_cast<sockaddr*>(&address), size) == 0 &&
        ::listen(listener, 4) == 0 && ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0;
    check(listening, "raw broker listens");
    if (!listening) return;
    port = ntohs(address.sin_port);
    thread = std::thread([this, connections, serve = std::move(serve)] {
      for (int i = 0; i < connections; ++i) {
        const int fd = ::accept(listener, nullptr, nullptr);
        if (fd < 0) return;
        serve(fd);
        ::close(fd);
      }
    });
  }
  ~RawBroker() {
    if (thread.joinable()) thread.join();
    if (listener >= 0) ::close(listener);
  }
};

// Serves a connection as a broker that wants a client certificate from clientCa, up to TLS
// version: a client it accepts gets a CONNACK for its CONNECT. shown gets the common name of the
// certificate the client presented, "" for none; read it once the RawBroker is gone.
std::function<void(int)> mutualBroker(const Pair& identity, const Pair& clientCa, int version,
                                      std::vector<std::string>& shown) {
  return [identity, clientCa, version, &shown](int fd) {
    timeval patience{3, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
    ContextPtr context(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
    SSL_CTX_set_max_proto_version(context.get(), version);
    SSL_CTX_use_certificate(context.get(), readCertificates(identity.certificate).front().get());
    SSL_CTX_use_PrivateKey(context.get(), readPrivateKey(identity.key).get());
    X509_STORE_add_cert(SSL_CTX_get_cert_store(context.get()),
                        readCertificates(clientCa.certificate).front().get());
    SSL_CTX_set_verify(context.get(), SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
    SSL* ssl = SSL_new(context.get());
    SSL_set_fd(ssl, fd);
    const bool accepted = SSL_accept(ssl) == 1;
    X509* peer = SSL_get0_peer_certificate(ssl);
    shown.push_back(accepted && peer ? commonName(peer) : "");
    uint8_t connect[2];
    if (accepted && SSL_read(ssl, connect, sizeof connect) == 2) {
      const uint8_t connack[] = {0x20, 0x02, 0x00, 0x00};
      SSL_write(ssl, connack, sizeof connack);
      uint8_t rest;
      SSL_read(ssl, &rest, 1);  // until the client is done
    }
    SSL_free(ssl);
  };
}

// The log lines written since mark, which moves on past them.
std::string logSince(uint32_t& mark) {
  const std::string text = logAfter(mark);
  mark = logMark();
  return text;
}

bool connects(const std::shared_ptr<PeerTrust>& trust, const std::string& peer, int port) {
  LinuxMqttTls transport(trust);
  transport.setPeerName(peer);
  const bool connected = transport.connect("127.0.0.1", static_cast<uint16_t>(port)) == 1;
  transport.shutdown();
  return connected;
}

void identityChecks() {
  std::string error;
  const std::time_t now = std::time(nullptr);
  const Pair a = issued("DNS:a", nullptr), b = issued("DNS:b", nullptr);
  check(!ServerIdentity::fromPem(a.certificate, b.key, now, error) && error == "key does not match", "mismatch: " + error);
  check(!ServerIdentity::fromPem("garbage", a.key, now, error) && error == "invalid certificate", "garbage: " + error);
  check(!ServerIdentity::fromPem(a.certificate, "garbage", now, error) && error == "invalid key", "bad key: " + error);
  check(!ServerIdentity::fromPem(a.certificate, a.key, now + 2 * 86400, error) &&
            error == "certificate not valid now", "expired: " + error);
  check(!ServerIdentity::fromPem(a.certificate, a.key, now - 2 * 86400, error) &&
            error == "certificate not valid now", "not yet valid: " + error);
  const Pair ca = issued("", nullptr), leaf = issued("DNS:admin.test", &ca);
  const auto chained = ServerIdentity::fromPem(leaf.certificate + ca.certificate, leaf.key, now, error);
  check(chained && chained->names("admin.test") && !chained->names("other.test"), "a certificate with its chain: " + error);
}

void serverPresentsItsChain() {
  const Pair ca = issued("", nullptr), leaf = issued("DNS:localhost", &ca);
  Broker server(Pair{leaf.certificate + ca.certificate, leaf.key});
  auto trust = std::make_shared<PeerTrust>(TrustAnchors::fromPem(ca.certificate), false);
  check(connects(trust, "localhost", server.port), "the listener presents certificate and chain");
}

void brokerTrust() {
  const Pair own = issued("DNS:localhost,IP:127.0.0.1", nullptr);
  const std::string print = fingerprintOf(own);
  auto pinned = std::make_shared<PeerTrust>(nullptr, true);
  {
    Broker broker(own);
    check(!connects(pinned, "127.0.0.1", broker.port), "an unknown broker is refused");
    check(pinned->pending() == print, "its fingerprint waits for a decision");
    std::string announced;
    check(pinned->takeNewPending(announced) && announced == print, "a new pending fingerprint is announced");
    check(!pinned->takeNewPending(announced), "and announced once");
    check(!connects(pinned, "127.0.0.1", broker.port), "still refused before the decision");
    check(!pinned->takeNewPending(announced), "the same fingerprint is not announced again");
    pinned->setPin(print);
    check(pinned->pending().empty(), "trusting the pending fingerprint clears it");
    check(connects(pinned, "127.0.0.1", broker.port), "the pinned broker is used");
    check(connects(pinned, "any-name.invalid", broker.port), "the pin is the identity, whatever the host name");
  }
  const Pair replaced = issued("DNS:localhost,IP:127.0.0.1", nullptr);
  {
    Broker broker(replaced);
    check(!connects(pinned, "127.0.0.1", broker.port), "a changed certificate is refused");
    check(pinned->pending() == fingerprintOf(replaced), "and waits for a new decision");
  }
  const Pair ca = issued("", nullptr), leaf = issued("DNS:localhost", &ca);
  Broker broker(Pair{leaf.certificate + ca.certificate, leaf.key});
  auto publicRoots = std::make_shared<PeerTrust>(TrustAnchors::fromPem(ca.certificate), true);
  publicRoots->setPin(print);
  check(connects(publicRoots, "localhost", broker.port), "a broker that chains to the roots and names the host");
  check(publicRoots->pending().empty(), "needs no decision");
  check(!connects(publicRoots, "127.0.0.1", broker.port), "a chained certificate for another name is refused");
  check(publicRoots->pending() == fingerprintOf(leaf), "and can then be trusted by fingerprint");

  auto uploaded = std::make_shared<PeerTrust>(TrustAnchors::fromPem(ca.certificate), false);
  check(connects(uploaded, "localhost", broker.port), "an uploaded CA verifies its broker");
  check(!connects(uploaded, "127.0.0.1", broker.port) && uploaded->pending().empty(),
        "with an uploaded CA nothing else is accepted or offered");
  auto otherCa = std::make_shared<PeerTrust>(TrustAnchors::fromPem(issued("", nullptr).certificate), false);
  check(!connects(otherCa, "localhost", broker.port), "another CA's broker is refused");

  check(!TrustAnchors::fromPem("no certificate"), "a CA upload without a certificate is refused");
  check(!LinuxMqttTls(nullptr).valid(), "a transport without trust is not usable");
}

void brokerTrustApi(const std::filesystem::path& data) {
  BrokerTrust broker("");
  ClientCertificate client((data / "no-client").string(), nullptr);
  BrokerTrustApi api(broker, client);
  std::string body;
  check(api.handle("GET", "/api/v1/mqtt/tls", "", body) == 200 && has(body, "\"ca\":\"public\"") &&
            has(body, "\"pending\":null") && has(body, "\"client\":null"), "the status: " + body);
  check(api.handle("POST", "/api/v1/mqtt/tls", "{}", body) == 405, "the status is read-only");
  check(api.handle("PUT", "/api/v1/mqtt/tls/ca", "{\"certificate\":\"x\"}", body) == 422 &&
            has(body, "invalid certificate") && has(body, "\"field\":\"certificate\""), "a broken CA is refused: " + body);
  check(api.handle("PUT", "/api/v1/mqtt/tls/ca", "{}", body) == 422 && has(body, "expected a PEM string"),
        "a missing CA is refused: " + body);
  std::string request;
  api::JsonWriter w(request);
  w.beginObject().member("certificate", issued("", nullptr).certificate).endObject();
  check(api.handle("PUT", "/api/v1/mqtt/tls/ca", request, body) == 200 && has(body, "\"ca\":\"uploaded\""),
        "a CA is uploaded: " + body);
  check(std::filesystem::exists(data / "tls" / "mqtt-ca.pem"), "and stored");
  BrokerTrust restarted("");
  check(restarted.ca() == BrokerTrust::Ca::Uploaded && !restarted.peer()->pinning(), "a restart keeps it, without pinning");

  const std::string stored = issued("", nullptr).certificate;
  std::string large = stored;
  while (large.size() <= BrokerTrust::kMaxCaBytes) large += stored;
  request.clear();
  api::JsonWriter big(request);
  big.beginObject().member("certificate", large).endObject();
  check(api.handle("PUT", "/api/v1/mqtt/tls/ca", request, body) == 422 && has(body, "at most 65536 bytes") &&
            has(body, "\"field\":\"certificate\""), "a CA larger than a restart reads is refused: " + body);
  check(host::writeFile((data / "tls" / "mqtt-ca.pem").string(), large), "an oversized CA file");
  check(BrokerTrust("").ca() == BrokerTrust::Ca::Unusable, "is not read back as public trust");
  check(api.handle("DELETE", "/api/v1/mqtt/tls/ca", "", body) == 200 && has(body, "\"ca\":\"public\""), "and removed");
  check(broker.peer()->pinning() && !std::filesystem::exists(data / "tls" / "mqtt-ca.pem"),
        "then public CAs and pins count again");
  check(api.handle("GET", "/api/v1/other", "", body) == 0, "other paths are not its own");
}

// A stored CA that cannot be used refuses every broker, even one the public roots or the pin would
// accept, and says so.
void unusableCa(const std::filesystem::path& data) {
  const Pair ca = issued("", nullptr), leaf = issued("DNS:localhost", &ca);
  setPublicAnchors(TrustAnchors::fromPem(ca.certificate));
  Broker server(Pair{leaf.certificate + ca.certificate, leaf.key});
  check(host::writeFile((data / "tls" / "mqtt-ca.pem").string(), "not a certificate"), "a broken CA file");
  uint32_t mark = logMark();
  BrokerTrust broker(fingerprintOf(leaf));
  ClientCertificate client((data / "no-client").string(), nullptr);
  BrokerTrustApi api(broker, client);
  check(broker.ca() == BrokerTrust::Ca::Unusable && !broker.peer()->pinning(), "is unusable, without pinning");
  check(has(logSince(mark), "mqtt: uploaded CA unusable, broker refused"), "and logged");
  std::string body;
  check(api.handle("GET", "/api/v1/mqtt/tls", "", body) == 200 && has(body, "\"ca\":\"unusable\""), "reported: " + body);
  check(!connects(broker.peer(), "localhost", server.port) && broker.peer()->pending().empty(),
        "no broker is accepted or offered");
  std::string request;
  api::JsonWriter w(request);
  w.beginObject().member("certificate", ca.certificate).endObject();
  check(api.handle("PUT", "/api/v1/mqtt/tls/ca", request, body) == 200 && has(body, "\"ca\":\"uploaded\""),
        "a new upload replaces it: " + body);
  check(connects(broker.peer(), "localhost", server.port), "and its broker is used");
  check(host::writeFile((data / "tls" / "mqtt-ca.pem").string(), "not a certificate"), "broken again");
  BrokerTrust again("");
  BrokerTrustApi againApi(again, client);
  check(againApi.handle("DELETE", "/api/v1/mqtt/tls/ca", "", body) == 200 && has(body, "\"ca\":\"public\"") &&
            connects(again.peer(), "localhost", server.port), "deleting it goes back to the public roots: " + body);
  setPublicAnchors(nullptr);
}

// A named bundle is only read by the first connection that checks a certificate, once however many
// threads ask, and until it can be read nothing is trusted.
void publicRootsLoadOnFirstUse(const std::filesystem::path& data) {
  const Pair ca = issued("", nullptr), leaf = issued("DNS:localhost", &ca);
  Broker server(Pair{leaf.certificate + ca.certificate, leaf.key});
  const std::string bundle = (data / "bundle.pem").string();
  setPublicAnchorsFile(bundle);
  uint32_t mark = logMark();
  check(publicAnchorsNamed(), "a named bundle counts as public roots");
  BrokerTrust broker("");
  httplib::Server plain;
  plain.Get("/", [](const httplib::Request&, httplib::Response& response) { response.set_content("ok", "text/plain"); });
  const int plainPort = plain.bind_to_any_port("127.0.0.1");
  std::thread plainThread([&] { plain.listen_after_bind(); });
  plain.wait_until_ready();
  {
    httplib::Client client("http://127.0.0.1:" + std::to_string(plainPort));
    net::configure(client, {3000, 2, false});
    const auto answer = client.Get("/");
    check(answer && answer->status == 200, "plain HTTP goes on without a bundle");
  }
  plain.stop();
  plainThread.join();
  check(logSince(mark).find("no certificates") == std::string::npos, "and neither that nor a broker's setup read it");

  const auto https = [&] {
    httplib::Client client("https://localhost:" + std::to_string(server.port));
    net::configure(client, {3000, 2, false});
    return static_cast<bool>(client.Get("/nothing"));
  };
  check(!https(), "without the file HTTPS is refused");
  check(has(logSince(mark), "tls: no certificates in " + bundle + "; HTTPS connections will fail"), "and logged");
  check(!https() && !has(logSince(mark), "no certificates"), "refused again, logged once");
  check(!publicAnchors() && !newTrustedTlsContext(), "there are no anchors and no context");
  check(host::writeFile(bundle, "not a certificate"), "a broken bundle");
  check(!https() && !publicAnchors(), "a broken bundle trusts nothing either");
  check(!connects(broker.peer(), "localhost", server.port), "and leaves a broker untrusted");
  check(!broker.peer()->pending().empty(), "which then waits for the user's decision, as without roots");

  check(host::writeFile(bundle, ca.certificate), "the bundle arrives");
  std::vector<std::shared_ptr<const TrustAnchors>> seen(8);
  std::vector<std::thread> threads;
  for (auto& slot : seen) threads.emplace_back([&slot] { slot = publicAnchors(); });
  for (std::thread& thread : threads) thread.join();
  check(seen[0] != nullptr, "the next asker reads it");
  setPublicAnchorsFile(bundle);
  const int priority = ::getpriority(PRIO_PROCESS, 0);
  const std::size_t running = awtrix::test::threadCount();
  check(publicAnchors() != nullptr, "read again after being named again");
  check(::getpriority(PRIO_PROCESS, 0) == priority, "the asker's thread keeps its priority");
  check(awtrix::test::threadCount() == running, "and the parsing leaves no thread behind");
  seen.assign(8, publicAnchors());
  for (const auto& anchors : seen) check(anchors == seen[0], "every thread gets the same anchors");
  check(publicAnchors() == seen[0], "and later ones too");
  check(https(), "HTTPS now verifies against it");
  check(connects(broker.peer(), "localhost", server.port), "and so does the broker");
  std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(newTrustedTlsContext(), SSL_CTX_free);
  check(context != nullptr, "and a client context");

  setPublicAnchors(nullptr);
  check(!publicAnchorsNamed() && !publicAnchors(), "taking them away leaves none");
}

// One connection attempt as MqttLink makes it: handshake and the CONNECT on the worker, then
// waiting for an answer on the loop thread.
bool attempt(LinuxMqttTls& transport, int port) {
  const auto handshake = [&transport, port] {
    if (transport.connect("127.0.0.1", static_cast<uint16_t>(port)) != 1) return false;
    const uint8_t connect[] = {0x10, 0x00};
    transport.write(connect, sizeof(connect));
    return true;
  };
  net::ResolveState state;
  while ((state = transport.connectStep(handshake)) == net::ResolveState::Pending)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  if (state != net::ResolveState::Ready) return false;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (std::chrono::steady_clock::now() < deadline && transport.connected() && !transport.available())
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  return transport.available() > 0;
}

size_t count(const std::string& text, const std::string& part) {
  size_t found = 0;
  for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++found;
  return found;
}

// Why a broker ended the connection reaches the log, once per reason and not on every retry.
void brokerAlerts() {
  const Pair ca = issued("", nullptr), leaf = issued("DNS:localhost", &ca);
  auto trust = std::make_shared<PeerTrust>(TrustAnchors::fromPem(ca.certificate), false);
  // The broker fails the TLS 1.3 handshake after the client's Finished, when the client already
  // sends. It either resets the connection at once or reads everything first.
  for (const bool lingers : {false, true}) {
    const std::string how = lingers ? " (lingering broker)" : " (resetting broker)";
    LinuxMqttTls transport(trust);
    transport.setPeerName("localhost");
    RawBroker broker(2, [&leaf, lingers](int fd) {
      ContextPtr context(SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
      SSL_CTX_set_min_proto_version(context.get(), TLS1_3_VERSION);
      SSL_CTX_use_certificate(context.get(), readCertificates(leaf.certificate).front().get());
      SSL_CTX_use_PrivateKey(context.get(), readPrivateKey(leaf.key).get());
      SSL_CTX_set_verify(context.get(), SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
      SSL* ssl = SSL_new(context.get());
      SSL_set_fd(ssl, fd);
      SSL_accept(ssl);
      SSL_free(ssl);
      if (!lingers) return;
      ::shutdown(fd, SHUT_WR);
      char rest[512];
      while (::recv(fd, rest, sizeof(rest), 0) > 0) {}
    });
    uint32_t mark = logMark();
    check(!attempt(transport, broker.port), "a broker that wants a client certificate refuses the client" + how);
    check(!attempt(transport, broker.port), "on every attempt" + how);
    const std::string log = logSince(mark);
    check(count(log, "mqtt: broker requires a client certificate") == 1, "which is logged once" + how + ": " + log);
  }
  {
    LinuxMqttTls transport(trust);
    transport.setPeerName("localhost");
    RawBroker broker(1, [](int fd) {
      char hello[512];
      if (::recv(fd, hello, sizeof(hello), 0) <= 0) return;
      const unsigned char handshakeFailure[] = {0x15, 0x03, 0x03, 0x00, 0x02, 0x02, 0x28};
      ::send(fd, handshakeFailure, sizeof(handshakeFailure), MSG_NOSIGNAL);
    });
    uint32_t mark = logMark();
    check(!attempt(transport, broker.port), "a broker that answers with an alert is not used");
    const std::string log = logSince(mark);
    check(has(log, "mqtt: broker closed TLS: handshake failure"), "and its alert is logged: " + log);
  }
}

// What an upload must be before AWTRIX presents it: a certificate for client authentication with
// the key that belongs to it, strong enough for the policy with its chain, and valid now.
void clientIdentityChecks() {
  const std::time_t now = std::time(nullptr);
  std::string field, error;
  const auto refused = [&](const std::string& certificates, const std::string& key, std::time_t when,
                           const std::string& part, const std::string& reason) {
    field.clear();
    error.clear();
    return !ClientIdentity::fromPem(certificates, key, when, field, error) && field == part && error == reason;
  };
  const auto accepted = [&](const std::string& certificates, const std::string& key, std::time_t when) {
    return ClientIdentity::fromPem(certificates, key, when, field, error);
  };
  const Pair ca = issued("", nullptr), kitchen = clientOf(ca, "kitchen");
  const std::string encrypted = "-----BEGIN ENCRYPTED PRIVATE KEY-----\nMIIB\n-----END ENCRYPTED PRIVATE KEY-----\n";
  check(refused(kitchen.certificate, encrypted, now, "key", "expected an unencrypted key"), "an encrypted key: " + error);
  check(refused("garbage", kitchen.key, now, "certificate", "invalid certificate"), "garbage: " + error);
  check(refused(kitchen.certificate, "garbage", now, "key", "invalid key"), "a broken key: " + error);
  check(refused(kitchen.certificate, clientOf(ca, "other").key, now, "key", "key does not match"),
        "another certificate's key: " + error);
  check(refused(kitchen.certificate, kitchen.key, now + 2 * 86400, "certificate", "certificate not valid now"),
        "expired: " + error);
  check(refused(kitchen.certificate, kitchen.key, now - 2 * 86400, "certificate", "certificate not valid now"),
        "not yet valid: " + error);
  Options serverOnly;
  serverOnly.usage = "serverAuth";
  const Pair server = clientOf(ca, "server", serverOnly);
  check(refused(server.certificate, server.key, now, "certificate", "certificate not for client authentication"),
        "a certificate only for servers: " + error);
  Options client;
  client.usage = "clientAuth";
  const Pair marked = clientOf(ca, "marked", client);
  check(accepted(marked.certificate, marked.key, now) != nullptr, "one marked for clients: " + error);
  Options weak;
  weak.rsa = true;
  weak.rsaBits = 1024;
  const Pair small = issued("DNS:small.test", nullptr, weak);
  check(refused(small.certificate, small.key, now, "certificate", "certificate too weak"), "RSA-1024: " + error);
  const Pair weakCa = issued("", nullptr, weak), underWeakCa = clientOf(weakCa, "under");
  check(refused(underWeakCa.certificate + weakCa.certificate, underWeakCa.key, now, "certificate",
                "certificate too weak"),
        "a chain OpenSSL would refuse to send is refused at once: " + error);
  check(accepted(underWeakCa.certificate, underWeakCa.key, now) != nullptr, "the certificate alone is not: " + error);
  Options rsa;
  rsa.rsa = true;
  const Pair rsaClient = clientOf(ca, "rsa", rsa);
  check(accepted(rsaClient.certificate, rsaClient.key, now) != nullptr, "RSA-2048: " + error);
  const auto reordered = accepted(ca.certificate + kitchen.certificate, kitchen.key, now);
  check(reordered && reordered->subject() == "CN=kitchen" && reordered->issuer() == "CN=Test CA",
        "the certificate of the key leads, wherever it stood: " + error);
  const std::string until = reordered ? reordered->notAfterText() : "";
  check(until.size() == 20 && until[4] == '-' && until[10] == 'T' && until.back() == 'Z', "its end in ISO 8601: " + until);
  check(reordered && std::abs(reordered->notAfter() - reordered->notBefore() - 90000) <= 1, "and in seconds");
  Options old;
  old.from = -3 * 86400;
  old.until = -86400;
  const Pair expired = clientOf(ca, "expired", old);
  check(accepted(expired.certificate, expired.key, 0) != nullptr, "without a clock its dates are not judged: " + error);
}

// Certificate and key stay in a private directory of their own, are presented from the next
// connection on, and a stored certificate that cannot be read is reported, not dropped quietly.
void clientCertificateStore(const std::filesystem::path& data) {
  std::time_t clock = 0;
  const std::filesystem::path directory = data / "beside" / ClientCertificate::kDirectory;
  ClientCertificate store(directory.string(), [&clock] { return clock; });
  check(store.state() == ClientCertificate::State::None && !store.slot()->get(), "nothing at first");
  const Pair ca = issued("", nullptr), kitchen = clientOf(ca, "kitchen");
  std::string key = kitchen.key, field, error;
  check(store.upload(kitchen.certificate, key, field, error) && key.empty(),
        "an upload is taken and its key text wiped: " + error);
  check(store.state() == ClientCertificate::State::Valid && store.slot()->get() == store.identity(),
        "and presented");
  std::filesystem::path record;
  for (const auto& entry : std::filesystem::directory_iterator(directory)) record = entry.path();
  struct stat folder {}, file {};
  check(::stat(directory.c_str(), &folder) == 0 && (folder.st_mode & 0777) == 0700, "in a private directory");
  check(::stat(record.c_str(), &file) == 0 && (file.st_mode & 0777) == 0600, "as a private file");
  ClientCertificate restarted(directory.string(), nullptr);
  check(restarted.state() == ClientCertificate::State::Valid && restarted.identity() &&
            restarted.identity()->subject() == "CN=kitchen" && restarted.slot()->get(),
        "a restart presents it again");

  // A day's certificate: a fifth of its 25 hours is 5.
  const std::time_t end = store.identity()->notAfter();
  clock = end - 6 * 3600;
  check(store.state() == ClientCertificate::State::Valid, "valid with 6 of 25 hours left");
  clock = end - 4 * 3600;
  check(store.state() == ClientCertificate::State::Expiring, "expiring with 4 left");
  clock = end;
  check(store.state() == ClientCertificate::State::Expired, "expired at its end");
  clock = 0;
  check(store.state() == ClientCertificate::State::Valid, "and valid while the clock is not set");
  Options year;
  year.until = 365 * 86400;
  const Pair yearly = clientOf(ca, "yearly", year);
  key = yearly.key;
  check(store.upload(yearly.certificate, key, field, error), "a replacement: " + error);
  check(store.slot()->get() && store.slot()->get()->subject() == "CN=yearly", "is presented instead");
  clock = store.identity()->notAfter() - 31 * 86400;
  check(store.state() == ClientCertificate::State::Valid, "a year's certificate is valid with 31 days left");
  clock = store.identity()->notAfter() - 29 * 86400;
  check(store.state() == ClientCertificate::State::Expiring, "and expiring with 29");
  clock = 0;

  std::string large = kitchen.certificate;
  while (large.size() <= ClientCertificate::kMaxCertificateBytes) large += kitchen.certificate;
  key = kitchen.key;
  check(!store.upload(large, key, field, error) && field == "certificate" && error == "at most 65536 bytes" &&
            key.empty(), "a certificate larger than a restart reads: " + error);
  key.assign(ClientCertificate::kMaxKeyBytes + 1, 'k');
  check(!store.upload(kitchen.certificate, key, field, error) && field == "key" && error == "at most 16384 bytes",
        "a key larger than that: " + error);
  check(store.identity()->subject() == "CN=yearly", "a refused upload keeps the certificate in use");

  std::ofstream(record) << "not a record";
  uint32_t mark = logMark();
  ClientCertificate broken(directory.string(), nullptr);
  check(broken.state() == ClientCertificate::State::Unusable && !broken.slot()->get(),
        "a record that does not read back presents nothing");
  check(has(logSince(mark), "mqtt: client certificate unusable"), "and is logged");
  check(broken.remove() && broken.state() == ClientCertificate::State::None && !std::filesystem::exists(record),
        "removing it starts over");
  check(store.remove() && !store.slot()->get() && store.state() == ClientCertificate::State::None,
        "a removed certificate is not presented any more");
}

void clientCertificateApi(const std::filesystem::path& data) {
  BrokerTrust broker("");
  std::time_t clock = 0;
  const std::filesystem::path directory = data / "api" / ClientCertificate::kDirectory;
  ClientCertificate client(directory.string(), [&clock] { return clock; });
  BrokerTrustApi api(broker, client);
  const std::string path = "/api/v1/mqtt/tls/client";
  const auto request = [](const std::string& certificate, const std::string& key) {
    std::string out;
    api::JsonWriter w(out);
    w.beginObject().member("certificate", certificate);
    if (!key.empty()) w.member("key", key);
    w.endObject();
    return out;
  };
  std::string body;
  check(api.handle("GET", path, "", body) == 405 && has(body, "allowed: PUT, DELETE"), "the status is elsewhere: " + body);
  check(api.handle("PUT", path, "{", body) == 400 && has(body, "invalidJson"), "broken JSON: " + body);
  check(api.handle("PUT", path, "{}", body) == 422 && has(body, "expected a PEM string") &&
            has(body, "\"field\":\"certificate\""), "no certificate: " + body);
  const Pair ca = issued("", nullptr), kitchen = clientOf(ca, "kitchen");
  check(api.handle("PUT", path, request(kitchen.certificate, ""), body) == 422 &&
            has(body, "expected a PEM string") && has(body, "\"field\":\"key\""), "no key: " + body);
  check(api.handle("PUT", path, request(kitchen.certificate, clientOf(ca, "other").key), body) == 422 &&
            has(body, "key does not match") && has(body, "\"field\":\"key\""), "another key: " + body);
  check(api.handle("PUT", path, request(kitchen.certificate, kitchen.key), body) == 200 &&
            has(body, "\"client\":{\"state\":\"valid\",\"subject\":\"CN=kitchen\",\"issuer\":\"CN=Test CA\","
                      "\"notAfter\":\"" + client.identity()->notAfterText() + "\"}"),
        "an upload answers with the certificate's names and end: " + body);
  const std::string keyLine = kitchen.key.substr(kitchen.key.find('\n') + 1, 40);
  check(!has(body, "PRIVATE KEY") && !has(body, keyLine), "never with the key");
  check(api.handle("GET", "/api/v1/mqtt/tls", "", body) == 200 && has(body, "CN=kitchen") && !has(body, keyLine),
        "nor does the status: " + body);
  clock = client.identity()->notAfter() - 3600;
  check(api.handle("GET", "/api/v1/mqtt/tls", "", body) == 200 && has(body, "\"state\":\"expiring\""),
        "an ending certificate is expiring: " + body);
  clock = client.identity()->notAfter() + 1;
  check(api.handle("GET", "/api/v1/mqtt/tls", "", body) == 200 && has(body, "\"state\":\"expired\""),
        "then expired: " + body);
  clock = 0;
  for (const auto& entry : std::filesystem::directory_iterator(directory)) std::ofstream(entry.path()) << "{}";
  ClientCertificate broken(directory.string(), nullptr);
  BrokerTrustApi brokenApi(broker, broken);
  check(brokenApi.handle("GET", "/api/v1/mqtt/tls", "", body) == 200 &&
            has(body, "\"client\":{\"state\":\"unusable\"}"), "an unreadable one is unusable: " + body);
  check(api.handle("DELETE", path, "", body) == 200 && has(body, "\"client\":null"), "deleted: " + body);
  check(api.handle("DELETE", path, "", body) == 200 && has(body, "\"client\":null"), "deleting none is fine");
}

// Whether a broker that wants a client certificate takes one attempt: a fresh transport with
// identity presents it to a broker trusted as trust says.
struct Attempt {
  bool connected = false;
  net::LinkError error = net::LinkError::None;
  std::vector<std::string> shown;
  std::string log;
};

Attempt tryMutual(const Pair& broker, const Pair& clientCa, int version, std::shared_ptr<PeerTrust> trust,
                  std::shared_ptr<const ClientIdentity> identity) {
  Attempt result;
  auto slot = std::make_shared<ClientIdentitySlot>();
  slot->set(std::move(identity));
  uint32_t mark = logMark();
  {
    RawBroker server(1, mutualBroker(broker, clientCa, version, result.shown));
    LinuxMqttTls transport(std::move(trust), slot);
    transport.setPeerName("localhost");
    result.connected = attempt(transport, server.port);
    result.error = transport.error();
  }
  result.log = logSince(mark);
  return result;
}

// A broker that wants a client certificate gets the uploaded one, but only once it is trusted,
// and the link learns why it refused one, whether the TLS 1.3 refusal comes after the handshake
// or the TLS 1.2 one during it.
void clientCertificates() {
  using net::LinkError;
  const Pair brokerCa = issued("", nullptr), brokerLeaf = issued("DNS:localhost", &brokerCa);
  const Pair clientCa = issued("", nullptr), kitchen = clientOf(clientCa, "kitchen");
  Options otherCa;
  otherCa.commonName = "Other CA";
  const Pair intruder = clientOf(issued("", nullptr, otherCa), "intruder");
  Options old;
  old.from = -3 * 86400;
  old.until = -86400;
  const Pair expired = clientOf(clientCa, "expired", old);
  const auto identity = [](const Pair& pair) {
    std::string field, error;
    return ClientIdentity::fromPem(pair.certificate, pair.key, 0, field, error);
  };
  const auto trusted = [&] { return std::make_shared<PeerTrust>(TrustAnchors::fromPem(brokerCa.certificate), false); };
  for (const int version : {TLS1_2_VERSION, TLS1_3_VERSION}) {
    const std::string tls = version == TLS1_3_VERSION ? " (TLS 1.3)" : " (TLS 1.2)";
    Attempt none = tryMutual(brokerLeaf, clientCa, version, trusted(), nullptr);
    check(!none.connected && none.error == LinkError::CertificateRequired &&
              has(none.log, "mqtt: broker requires a client certificate"),
          "without a certificate the broker's refusal is named" + tls + ": " + none.log);
    Attempt good = tryMutual(brokerLeaf, clientCa, version, trusted(), identity(kitchen));
    check(good.connected && good.error == LinkError::None && good.shown == std::vector<std::string>{"kitchen"},
          "the uploaded certificate logs in" + tls);
    Attempt foreign = tryMutual(brokerLeaf, clientCa, version, trusted(), identity(intruder));
    check(!foreign.connected && foreign.error == LinkError::CertificateRejected &&
              has(foreign.log, "mqtt: broker rejected the client certificate: unknown CA"),
          "a certificate the broker does not know is rejected" + tls + ": " + foreign.log);
    Attempt late = tryMutual(brokerLeaf, clientCa, version, trusted(), identity(expired));
    check(!late.connected && late.error == LinkError::CertificateRejected &&
              has(late.log, "mqtt: broker rejected the client certificate: certificate expired"),
          "an expired one says so" + tls + ": " + late.log);
    auto stranger = std::make_shared<PeerTrust>(TrustAnchors::fromPem(issued("", nullptr).certificate), false);
    Attempt untrusted = tryMutual(brokerLeaf, clientCa, version, stranger, identity(kitchen));
    check(!untrusted.connected && untrusted.error == LinkError::BrokerNotTrusted &&
              untrusted.shown == std::vector<std::string>{""},
          "an untrusted broker is refused and sees no certificate" + tls);
  }
  auto pinning = std::make_shared<PeerTrust>(nullptr, true);
  Attempt pending = tryMutual(brokerLeaf, clientCa, TLS1_2_VERSION, pinning, identity(kitchen));
  check(pending.error == LinkError::BrokerNotTrusted && pinning->pending() == fingerprintOf(brokerLeaf),
        "a TLS 1.2 broker that ends the handshake for want of a certificate can still be trusted by fingerprint");

  std::vector<std::string> shown;
  auto slot = std::make_shared<ClientIdentitySlot>();
  slot->set(identity(kitchen));
  {
    RawBroker server(2, mutualBroker(brokerLeaf, clientCa, TLS1_3_VERSION, shown));
    LinuxMqttTls transport(trusted(), slot);
    transport.setPeerName("localhost");
    check(attempt(transport, server.port), "a connection with the first certificate");
    slot->set(identity(clientOf(clientCa, "renewed")));
    check(attempt(transport, server.port), "the next connection presents its replacement, without a restart");
  }
  check(shown == std::vector<std::string>{"kitchen", "renewed"}, "as the broker saw");
}

void settings() {
  DeviceConfig config;
  check(!config.mqttTls && config.mqttTlsPin.empty(), "defaults");
  const std::string pin(64, 'a');
  int applied = 0;
  sysconfig::ApplyError failure;
  const std::string body = "{\"mqttTls\":true,\"mqttTlsPin\":\"" + pin + "\"}";
  check(sysconfig::apply(config, api::JsonReader(body), applied, failure) && applied == 2, "TLS settings apply");
  std::string written;
  api::JsonWriter writer(written);
  writer.beginObject();
  config.write(writer, false);
  writer.endObject();
  check(has(written, "\"mqttTls\":true") && has(written, "\"mqttTlsPin\":\"" + pin + "\""), "and are reported");
  DeviceConfig restored;
  restored.applyRead(api::JsonReader(written));
  check(restored.mqttTls && restored.mqttTlsPin == pin, "a written configuration reads back");
  for (const std::string& bad : {std::string("ABCD"), std::string(64, 'G'), std::string(64, 'A')}) {
    DeviceConfig target;
    sysconfig::ApplyError error;
    int count = 0;
    check(!sysconfig::apply(target, api::JsonReader("{\"mqttTlsPin\":\"" + bad + "\"}"), count, error) &&
              error.status == 422 && error.field == "mqttTlsPin", bad + " is refused: " + error.message);
  }
  check(sysconfig::apply(config, api::JsonReader("{\"mqttTlsPin\":\"\"}"), applied, failure) && config.mqttTlsPin.empty(),
        "an empty pin forgets the broker");
}

}

int main() {
  // As awtrix-linux does: a broker that resets the connection must not end the process.
  std::signal(SIGPIPE, SIG_IGN);
  char directory[] = "/tmp/awtrix-tls-XXXXXX";
  if (!::mkdtemp(directory)) return 1;
  const std::filesystem::path data(directory);
  host::setDataDir(data.string());
  identityChecks();
  serverPresentsItsChain();
  brokerTrust();
  brokerTrustApi(data);
  unusableCa(data);
  publicRootsLoadOnFirstUse(data);
  brokerAlerts();
  clientIdentityChecks();
  clientCertificateStore(data);
  clientCertificateApi(data);
  clientCertificates();
  settings();
  std::error_code ignored;
  std::filesystem::remove_all(data, ignored);
  std::printf("tls: %d failure(s)\n", failures);
  return failures ? 1 : 0;
}
