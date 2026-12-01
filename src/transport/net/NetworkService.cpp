#include "transport/net/NetworkService.h"

#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_wpa2.h>

#include <cstring>

#include "core/net/HostName.h"
#include "core/net/WifiLink.h"
#include "core/ConfigRules.h"
#include "system/Log.h"

// The prebuilt mDNS of IDF 4.4.7 dereferences a NULL answer list (mdns.c:1324, fixed upstream) when
// known answers empty a reply it has queued for a query flagged as truncated, so three packets from
// any host on the network can reboot the clock. It only ever searches replies to such queries, and
// clearing the flag on the way in leaves none. The cost is a reply the asker may already know.
extern "C" {
void* _mdns_get_packet_data(void* packet);
size_t _mdns_get_packet_len(void* packet);
esp_err_t __real__mdns_send_rx_action(void* packet);

__attribute__((used)) esp_err_t __wrap__mdns_send_rx_action(void* packet) {
  auto* data = static_cast<uint8_t*>(_mdns_get_packet_data(packet));
  if (_mdns_get_packet_len(packet) >= 4 && data[2] == 0x02 && data[3] == 0x00) data[2] = 0;
  return __real__mdns_send_rx_action(packet);
}
}

namespace awtrix {

namespace {
IPAddress parseIp(const std::string& s) {
  IPAddress a;
  a.fromString(s.c_str());
  return a;
}
constexpr unsigned long kApRetryMs = 30000;
constexpr unsigned long kCheckMs = 5000;
constexpr int kWeakChecksBeforeRoam = 6;
constexpr unsigned long kRoamCooldownMs = 300000;

net::WifiAssoc assocNow(bool apMode) {
  // In provisioning mode the station side is only ever mid-retry: a successful join restarts the
  // device, so "connected" is not a state the AP branch ever has to report.
  if (apMode) return net::WifiAssoc::Disconnected;
  switch (WiFi.status()) {
    case WL_CONNECTED:      return net::WifiAssoc::Connected;
    case WL_NO_SSID_AVAIL:  return net::WifiAssoc::NoSsidFound;
    case WL_CONNECT_FAILED: return net::WifiAssoc::AuthFailed;
    case WL_IDLE_STATUS:
    case WL_SCAN_COMPLETED: return net::WifiAssoc::Idle;
    default:                return net::WifiAssoc::Disconnected;
  }
}
}

void NetworkService::publishStatus() {
  const bool hasSsid = !cfg_->wifiSsid.empty();
  net::applyWifiAssoc(*status_, assocNow(apMode_), hasSsid,
                      hasSsid ? cfg_->wifiSsid : std::string(),
                      std::string(WiFi.localIP().toString().c_str()));
}

bool NetworkService::beginJoin() {
  if (enterpriseEnabled_) {
    WiFi.disconnect(false, false);
    const esp_err_t result = esp_wifi_sta_wpa2_ent_disable();
    if (result != ESP_OK) {
      logf("wifi: cannot disable enterprise authentication: %s", esp_err_to_name(result));
      return false;
    }
    enterpriseEnabled_ = false;
  }
  esp_wifi_sta_wpa2_ent_clear_ca_cert();
  esp_wifi_sta_wpa2_ent_clear_identity();
  esp_wifi_sta_wpa2_ent_clear_username();
  esp_wifi_sta_wpa2_ent_clear_password();
  enterpriseCa_.clear();
  if (cfg_->wifiAuth == "personal") {
    if (WiFi.begin(cfg_->wifiSsid.c_str(), cfg_->wifiPass.c_str()) == WL_CONNECT_FAILED)
      logf("wifi: cannot start personal Wi-Fi connection");
    return true;
  }
  cfgrules::ConfigError validation;
  if (!cfgrules::validateWifiEnterprise(cfg_->wifiAuth, cfg_->wifiSsid, cfg_->wifiEapUser,
                                         cfg_->wifiEapPass, cfg_->wifiEapTrust, cfg_->wifiEapCa,
                                         validation)) {
    logf("wifi: invalid enterprise configuration: %s: %s",
         validation.field.c_str(), validation.message.c_str());
    return false;
  }
  esp_err_t result = esp_wifi_disconnect();
  if (result != ESP_OK && result != ESP_ERR_WIFI_NOT_CONNECT) {
    logf("wifi: cannot disconnect before enterprise setup: %s", esp_err_to_name(result));
    return false;
  }
  enterpriseCa_ = cfg_->wifiEapTrust == "ca" ? cfg_->wifiEapCa : "";
  const auto* user = reinterpret_cast<const unsigned char*>(cfg_->wifiEapUser.data());
  const auto* pass = reinterpret_cast<const unsigned char*>(cfg_->wifiEapPass.data());
  result = esp_wifi_sta_wpa2_ent_set_identity(user, cfg_->wifiEapUser.size());
  if (result == ESP_OK) result = esp_wifi_sta_wpa2_ent_set_username(user, cfg_->wifiEapUser.size());
  if (result == ESP_OK) result = esp_wifi_sta_wpa2_ent_set_password(pass, cfg_->wifiEapPass.size());
  if (result == ESP_OK && !enterpriseCa_.empty())
    result = esp_wifi_sta_wpa2_ent_set_ca_cert(
        reinterpret_cast<const unsigned char*>(enterpriseCa_.c_str()), enterpriseCa_.size() + 1);
  if (result == ESP_OK) result = esp_wifi_sta_wpa2_ent_set_disable_time_check(true);
  if (result == ESP_OK) result = esp_wifi_sta_wpa2_ent_enable();
  if (result != ESP_OK) {
    logf("wifi: cannot configure enterprise authentication: %s", esp_err_to_name(result));
    esp_wifi_sta_wpa2_ent_clear_ca_cert();
    esp_wifi_sta_wpa2_ent_clear_identity();
    esp_wifi_sta_wpa2_ent_clear_username();
    esp_wifi_sta_wpa2_ent_clear_password();
    return false;
  }
  enterpriseEnabled_ = true;
  if (enterpriseCa_.empty())
    logf("wifi: enterprise server certificate verification is disabled");
  wifi_config_t station = {};
  result = esp_wifi_get_config(WIFI_IF_STA, &station);
  if (result == ESP_OK) {
    std::memset(station.sta.ssid, 0, sizeof(station.sta.ssid));
    std::memcpy(station.sta.ssid, cfg_->wifiSsid.data(), cfg_->wifiSsid.size());
    std::memset(station.sta.password, 0, sizeof(station.sta.password));
    station.sta.bssid_set = false;
    station.sta.channel = 0;
    station.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    station.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    station.sta.threshold.rssi = -127;
    station.sta.threshold.authmode = WIFI_AUTH_WPA2_ENTERPRISE;
    result = esp_wifi_set_config(WIFI_IF_STA, &station);
  }
  if (result == ESP_OK) result = esp_wifi_connect();
  if (result != ESP_OK) {
    logf("wifi: cannot start enterprise connection: %s", esp_err_to_name(result));
    return false;
  }
  return true;
}

void NetworkService::begin(const DeviceConfig& cfg, net::LinkStatus& status, bool forceAp,
                           const std::function<void()>& onWait) {
  status_ = &status;
  hostname_ = net::effectiveHostname(cfg.hostname, WiFi.macAddress().c_str());
  WiFi.persistent(true);
  WiFi.setHostname(hostname_.c_str());
  WiFi.mode(WIFI_STA);
  // Widest legal channel set (1-13) so an AP on 12 or 13 is visible; the regulatory domain is
  // corrected from the AP's country IE once we associate.
  wifi_country_t country = {};
  memcpy(country.cc, "CN", 3);
  country.schan = 1;
  country.nchan = 13;
  country.policy = WIFI_COUNTRY_POLICY_AUTO;
  esp_wifi_set_country(&country);
  // Modem sleep adds a hundred milliseconds of latency to every packet, which shows up as stuttery
  // Art-Net and laggy API calls. The device is mains-powered, so trade the power for latency.
  esp_wifi_set_ps(WIFI_PS_NONE);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  if (cfg.netStatic && !cfg.ip.empty()) {
    WiFi.config(parseIp(cfg.ip), parseIp(cfg.gateway), parseIp(cfg.subnet),
                cfg.dns1.empty() ? parseIp(cfg.gateway) : parseIp(cfg.dns1),
                cfg.dns2.empty() ? IPAddress(0, 0, 0, 0) : parseIp(cfg.dns2));
  }

  cfg_ = &cfg;
  const unsigned long timeoutMs =
      cfg.wifiConnectTimeout > 0 ? static_cast<unsigned long>(cfg.wifiConnectTimeout) : 15000UL;
  bool started = false;
  if (!forceAp && !cfg.wifiSsid.empty()) {
    started = beginJoin();
    net::applyWifiAssoc(*status_, net::WifiAssoc::Joining, true, cfg.wifiSsid, "");
    const unsigned long start = millis();
    // Blocks boot until the join succeeds or times out; onWait keeps the boot animation moving so
    // the matrix does not look frozen.
    while (started && WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs) {
      if (onWait) onWait();
      delay(10);
    }
  }

  if (!started || WiFi.status() != WL_CONNECTED) {
    apMode_ = true;
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(hostname_.c_str());
    dns_.setErrorReplyCode(DNSReplyCode::NoError);
    dns_.start(53, "*", WiFi.softAPIP());
    logf("wifi: %s, provisioning AP \"%s\" at %s (captive portal)",
         forceAp ? "forced by button" : "no connection", hostname_.c_str(),
         WiFi.softAPIP().toString().c_str());
  } else {
    apMode_ = false;
    logf("wifi: connected to \"%s\" (%d dBm) as %s", WiFi.SSID().c_str(), WiFi.RSSI(),
         WiFi.localIP().toString().c_str());
    logf("heap: %u KB free with radio up",
         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_DEFAULT) / 1024));
    if (MDNS.begin(hostname_.c_str())) {
      String mac = WiFi.macAddress();
      mac.replace(":", "");
      mac.toLowerCase();
      const uint16_t port = cfg.webPort > 0 ? static_cast<uint16_t>(cfg.webPort) : 80;
      MDNS.addService("http", "tcp", port);
      MDNS.addService("awtrixng", "tcp", port);
      MDNS.addServiceTxt("awtrixng", "tcp", "id", mac.c_str());
      MDNS.addServiceTxt("awtrixng", "tcp", "name", hostname_.c_str());
      MDNS.addServiceTxt("awtrixng", "tcp", "type", "awtrixng");
    }
  }

  publishStatus();
  // The join loop above gives up silently, so nothing else would record why boot ended offline.
  if (status_->phase == net::LinkPhase::Offline &&
      status_->error == net::LinkError::None && !forceAp)
    status_->setError(net::LinkError::Timeout);
}

void NetworkService::tick(uint32_t nowMs) {
  if (apMode_) {
    dns_.processNextRequest();
    retryJoinFromAp(nowMs);
    return;
  }
  const bool connected = WiFi.status() == WL_CONNECTED;
  if ((status_->phase == net::LinkPhase::Connected) != connected) publishStatus();
  if (nowMs - lastCheckMs_ < kCheckMs) return;
  lastCheckMs_ = nowMs;
  publishStatus();
  if (!connected) {
    logf("wifi: connection lost, reconnecting");
    weakChecks_ = 0;
    WiFi.reconnect();
    net::noteWifiRetry(*status_, kCheckMs);
    return;
  }
  roamIfWeak(nowMs);
}

// Forces a re-association when the signal stays below the configured threshold, since the ESP32
// otherwise clings to a weak AP indefinitely. Requires several bad samples plus a long cooldown so
// a passing dip cannot start flapping.
void NetworkService::roamIfWeak(unsigned long nowMs) {
  if (cfg_->wifiRoamRssi >= 0) return;
  if (nowMs - lastRoamMs_ < kRoamCooldownMs) return;
  if (WiFi.RSSI() >= cfg_->wifiRoamRssi) {
    weakChecks_ = 0;
    return;
  }
  if (++weakChecks_ < kWeakChecksBeforeRoam) return;
  weakChecks_ = 0;
  lastRoamMs_ = nowMs;
  logf("wifi: %d dBm below the %d dBm roam threshold, looking for a stronger AP",
       static_cast<int>(WiFi.RSSI()), cfg_->wifiRoamRssi);
  WiFi.reconnect();
}

// In provisioning mode, keep trying the stored credentials so the device recovers on its own once
// the router comes back. Skipped while someone is attached to the AP, because a join attempt
// disrupts the portal they are using.
void NetworkService::retryJoinFromAp(uint32_t now) {
  if (cfg_->wifiSsid.empty()) return;
  if (WiFi.softAPgetStationNum() > 0) return;
  if (now - lastApRetryMs_ < kApRetryMs) return;
  lastApRetryMs_ = now;
  if (WiFi.status() != WL_CONNECTED) {
    publishStatus();
    net::noteWifiRetry(*status_, kApRetryMs);
    beginJoin();
    return;
  }
  logf("wifi: joined \"%s\" from provisioning mode, restarting to leave the AP",
       WiFi.SSID().c_str());
  if (onJoinedFromAp_) onJoinedFromAp_();
}

bool NetworkService::isConnected() const { return status_->phase == net::LinkPhase::Connected; }

std::string NetworkService::ip() const {
  return std::string((apMode_ ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str());
}

}
