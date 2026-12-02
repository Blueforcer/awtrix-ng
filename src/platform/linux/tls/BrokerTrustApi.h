#pragma once

#include <string>

namespace awtrix::tls {
class BrokerTrust;
class ClientCertificate;

// /api/v1/mqtt/tls: how the MQTT client trusts its broker, the uploaded broker CA, and the client
// certificate it logs in with. Runs on the main loop.
class BrokerTrustApi {
 public:
  BrokerTrustApi(BrokerTrust& broker, ClientCertificate& client) : broker_(broker), client_(client) {}
  // The HTTP status and JSON body, or 0 for a path that is not its own.
  int handle(const std::string& method, const std::string& path, const std::string& request, std::string& body);

 private:
  std::string status() const;
  int handleClient(const std::string& method, const std::string& request, std::string& body);
  BrokerTrust& broker_;
  ClientCertificate& client_;
};

}
