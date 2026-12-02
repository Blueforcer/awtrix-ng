#include "platform/linux/tls/BrokerTrustApi.h"

#include "core/api/ApiRouter.h"
#include "core/api/JsonReader.h"
#include "core/api/JsonWriter.h"
#include "platform/linux/Auth.h"
#include "platform/linux/tls/BrokerTrust.h"
#include "platform/linux/tls/ClientCertificate.h"

namespace awtrix::tls {
namespace {

int fail(std::string& body, int status, const char* code, const std::string& message, const std::string& field = {}) {
  body = api::errorJson(code, message, field);
  return status;
}

const char* caName(BrokerTrust::Ca ca) {
  switch (ca) {
    case BrokerTrust::Ca::Uploaded: return "uploaded";
    case BrokerTrust::Ca::Unusable: return "unusable";
    case BrokerTrust::Ca::Public: break;
  }
  return "public";
}

const char* stateName(ClientCertificate::State state) {
  switch (state) {
    case ClientCertificate::State::Expiring: return "expiring";
    case ClientCertificate::State::Expired: return "expired";
    case ClientCertificate::State::Unusable: return "unusable";
    case ClientCertificate::State::None:
    case ClientCertificate::State::Valid: break;
  }
  return "valid";
}

// The certificate's names and dates; never the key.
void writeClient(api::JsonWriter& w, const ClientCertificate& client) {
  const ClientCertificate::State state = client.state();
  if (state == ClientCertificate::State::None) {
    w.memberNull("client");
    return;
  }
  w.key("client").beginObject().member("state", stateName(state));
  if (const auto identity = client.identity())
    w.member("subject", identity->subject())
        .member("issuer", identity->issuer())
        .member("notAfter", identity->notAfterText());
  w.endObject();
}

bool readPem(const std::string& request, const char* name, std::string& out) {
  const api::JsonReader value = api::memberValue(api::JsonReader(request), name);
  return value.isString() && value.appendString(out) && !out.empty();
}

}

std::string BrokerTrustApi::status() const {
  std::string out;
  api::JsonWriter w(out);
  w.beginObject();
  w.member("ca", caName(broker_.ca()));
  const std::string pending = broker_.peer()->pending();
  if (pending.empty()) w.memberNull("pending");
  else w.member("pending", pending);
  writeClient(w, client_);
  w.endObject();
  return out;
}

int BrokerTrustApi::handleClient(const std::string& method, const std::string& request, std::string& body) {
  if (method == "DELETE") {
    if (!client_.remove()) return fail(body, 507, "insufficientStorage", "not saved");
    body = status();
    return 200;
  }
  if (method != "PUT") return fail(body, 405, "methodNotAllowed", "allowed: PUT, DELETE");
  if (!api::isWellFormed(request)) return fail(body, 400, "invalidJson", "invalid JSON");
  std::string certificate, key, field, error;
  if (!readPem(request, "certificate", certificate))
    return fail(body, 422, "validationFailed", "expected a PEM string", "certificate");
  if (!readPem(request, "key", key)) {
    auth::wipe(key);
    return fail(body, 422, "validationFailed", "expected a PEM string", "key");
  }
  if (!client_.upload(certificate, key, field, error)) {
    if (field.empty()) return fail(body, 507, "insufficientStorage", error);
    return fail(body, 422, "validationFailed", error, field);
  }
  body = status();
  return 200;
}

int BrokerTrustApi::handle(const std::string& method, const std::string& path, const std::string& request,
                           std::string& body) {
  if (path == "/api/v1/mqtt/tls") {
    if (method != "GET") return fail(body, 405, "methodNotAllowed", "allowed: GET");
    body = status();
    return 200;
  }
  if (path == "/api/v1/mqtt/tls/client") return handleClient(method, request, body);
  if (path != "/api/v1/mqtt/tls/ca") return 0;
  if (method == "DELETE") {
    if (!broker_.removeCa()) return fail(body, 507, "insufficientStorage", "not saved");
    body = status();
    return 200;
  }
  if (method != "PUT") return fail(body, 405, "methodNotAllowed", "allowed: PUT, DELETE");
  if (!api::isWellFormed(request)) return fail(body, 400, "invalidJson", "invalid JSON");
  std::string certificate, error;
  api::JsonReader value = api::memberValue(api::JsonReader(request), "certificate");
  if (!value.isString() || !value.appendString(certificate) || certificate.empty())
    return fail(body, 422, "validationFailed", "expected a PEM string", "certificate");
  if (!broker_.uploadCa(certificate, error)) {
    if (error == "not saved") return fail(body, 507, "insufficientStorage", error);
    return fail(body, 422, "validationFailed", error, "certificate");
  }
  body = status();
  return 200;
}

}
