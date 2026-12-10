#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/net/LinkStatus.h"
#include "core/script/ScriptMeta.h"
#include "core/script/SharedState.h"

namespace awtrix::script {
class ScriptHost;
}

namespace awtrix {
class CoreEngine;
class Canvas;
struct DeviceCapabilities;
namespace api {
class JsonWriter;
}

std::string buildSettingsJson(CoreEngine& engine);
std::string buildDisplayJson(CoreEngine& engine);
std::string buildScreenJson(const Canvas& canvas);
std::string buildAudioJson(CoreEngine& engine);
std::string buildSharedStateJson(const std::vector<script::SharedEntry>& entries);

void appendAudioJson(std::string& out, CoreEngine& engine);
// device, when given, lets each script's @needs and @display report whether this device has it.
void appendAppsJson(std::string& out, CoreEngine& engine,
                    const script::ScriptHost* scripts = nullptr,
                    const std::vector<script::StoredScript>* stored = nullptr,
                    const DeviceCapabilities* device = nullptr);
void appendSharedStateJson(std::string& out, const std::vector<script::SharedEntry>& entries);

void writeLinkStatus(api::JsonWriter& w, const net::LinkStatus& status);

// Platform facts the core cannot read for itself; the port fills these in before /device is built.
// A member the platform cannot measure is left out through its has flag, never sent as zero.
struct DeviceFacts {
  std::string boardType;
  std::string soc;
  std::string ipAddress;
  // The Wi-Fi station address the clock joins networks with, which MAC filters must admit.
  std::array<uint8_t, 6> macAddress{};
  std::string hostname;
  int wifiRssi = 0;
  long uptimeSeconds = 0;
  uint64_t freeHeapBytes = 0;
  uint64_t minFreeHeapBytes = 0;
  uint64_t largestFreeBlockBytes = 0;
  uint32_t psramTotalBytes = 0;
  uint32_t psramFreeBytes = 0;
  std::string resetReason;
  std::string updateImage;
  bool hasMacAddress = false;
  bool hasLargestFreeBlock = false;
  bool hasBattery = false;
  bool hasBatteryDivider = false;
  bool hasLightSensor = false;
  bool hasTemperature = false;
  bool hasHumidity = false;
  bool hasPressure = false;
  // The detected temperature/humidity chip (BME280, BMP280, …); empty when none was found.
  std::string sensorType;
  bool scriptingRunning = false;
};

// Adds members of the platform's own after the shared ones, such as the TC002's update status.
using DeviceMembersFn = std::function<void(api::JsonWriter&)>;

std::string buildDeviceJson(CoreEngine& engine, const std::string& uid, const DeviceFacts& facts,
                            const DeviceMembersFn& platformMembers = nullptr);

}
