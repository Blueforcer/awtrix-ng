#include "platform/linux/tls/ClientCertificate.h"

#include <algorithm>
#include <cerrno>

#include "core/api/JsonReader.h"
#include "core/api/JsonWriter.h"
#include "platform/linux/Auth.h"
#include "system/Log.h"

namespace awtrix::tls {
namespace {

const char* const kRecord = "client";
// The record escapes both texts as JSON strings, which may grow a character to six.
constexpr std::size_t kMaxRecordBytes =
    6 * (ClientCertificate::kMaxCertificateBytes + ClientCertificate::kMaxKeyBytes) + 64;

bool readMember(const std::string& record, const char* name, std::string& out) {
  const api::JsonReader value = api::memberValue(api::JsonReader(record), name);
  return value.isString() && value.appendString(out);
}

std::string tooLarge(std::size_t limit) { return "at most " + std::to_string(limit) + " bytes"; }

}

ClientCertificate::ClientCertificate(std::string directory, std::function<std::time_t()> now)
    : store_(std::move(directory), kMaxRecordBytes), now_(std::move(now)) {
  std::string record;
  if (!store_.load(kRecord, record)) {
    if (errno == ENOENT) return;
    unusable_ = true;
    logf("mqtt: client certificate unusable");
    return;
  }
  std::string certificate, key, field, error;
  // The clock may not be set yet at start; an expired certificate is reported, not dropped.
  if (readMember(record, "certificate", certificate) && readMember(record, "key", key))
    identity_ = ClientIdentity::fromPem(certificate, key, 0, field, error);
  auth::wipe(record);
  auth::wipe(key);
  if (!identity_) {
    unusable_ = true;
    logf("mqtt: client certificate unusable");
    return;
  }
  slot_->set(identity_);
}

bool ClientCertificate::upload(const std::string& certificate, std::string& key,
                               std::string& field, std::string& error) {
  std::shared_ptr<const ClientIdentity> identity;
  if (certificate.size() > kMaxCertificateBytes) {
    field = "certificate";
    error = tooLarge(kMaxCertificateBytes);
  } else if (key.size() > kMaxKeyBytes) {
    field = "key";
    error = tooLarge(kMaxKeyBytes);
  } else {
    identity = ClientIdentity::fromPem(certificate, key, now_ ? now_() : 0, field, error);
  }
  if (!identity) {
    auth::wipe(key);
    return false;
  }
  std::string record;
  api::JsonWriter writer(record);
  writer.beginObject().member("certificate", certificate).member("key", key).endObject();
  auth::wipe(key);
  const bool saved = store_.save(kRecord, record);
  auth::wipe(record);
  if (!saved) {
    field.clear();
    error = "not saved";
    return false;
  }
  identity_ = std::move(identity);
  unusable_ = false;
  slot_->set(identity_);
  return true;
}

bool ClientCertificate::remove() {
  if (!store_.erase(kRecord)) return false;
  identity_.reset();
  unusable_ = false;
  slot_->set(nullptr);
  return true;
}

ClientCertificate::State ClientCertificate::state() const {
  if (unusable_) return State::Unusable;
  if (!identity_) return State::None;
  const std::time_t now = now_ ? now_() : 0;
  if (!now) return State::Valid;
  const std::time_t notAfter = identity_->notAfter();
  if (now >= notAfter) return State::Expired;
  const std::time_t lifetime = notAfter - identity_->notBefore();
  const std::time_t warning = std::min<std::time_t>(lifetime / 5, kWarnDays * 86400);
  return notAfter - now <= warning ? State::Expiring : State::Valid;
}

}
