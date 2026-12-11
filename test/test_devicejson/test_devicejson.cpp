#include "../EngineFakes.h"
#include <unity.h>

#include <string>

#include "core/CoreEngine.h"
#include "core/api/JsonWriter.h"
#include "core/api/StateJson.h"
#include "core/sensing/SensorModel.h"

using namespace awtrix;

namespace {
using FDisplay = awtrix::test::NullDisplay;
using FSystem = awtrix::test::NullSystem;

struct Fixture {
  sound::AudioRouter audio;
  FDisplay display;
  FSystem system;
  CoreEngine engine{audio, display, system};

  Fixture() {
    RuntimeState& rt = engine.state().runtime();
    rt.fps = 40;
    rt.brightnessActual = 120;
    rt.batteryPercent = 87;
    rt.batteryVoltage = 4.05f;
    rt.batteryPinMillivolts = 2262;
    rt.lightLevel = 12.34f;
    rt.ldrRaw = 812;
    rt.temperatureC = 21.46f;
    rt.humidity = 40.04f;
  }
};

DeviceFacts esp32Facts() {
  DeviceFacts facts;
  facts.boardType = "awtrixng";
  facts.soc = "esp32";
  facts.updateImage = "firmware.bin";
  facts.ipAddress = "192.168.1.50";
  facts.macAddress = {0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6};
  facts.hasMacAddress = true;
  facts.hostname = "awtrix-abc123";
  facts.wifiRssi = -61;
  facts.uptimeSeconds = 1234;
  facts.freeHeapBytes = 118234;
  facts.minFreeHeapBytes = 91560;
  facts.largestFreeBlockBytes = 63488;
  facts.hasLargestFreeBlock = true;
  facts.resetReason = "poweron";
  facts.hasBattery = true;
  facts.hasBatteryDivider = true;
  facts.hasLightSensor = true;
  facts.hasTemperature = true;
  facts.hasHumidity = true;
  facts.scriptingRunning = true;
  return facts;
}

const std::string kLinks =
    R"("messageCount":0,"wifi":{"enabled":false,"state":"disabled","host":"","endpoint":"",)"
    R"("attempts":0,"retryInMs":0,"connects":0,"error":null,"lastError":null},)"
    R"("mqtt":{"enabled":false,"state":"disabled","host":"","endpoint":"","attempts":0,)"
    R"("retryInMs":0,"connects":0,"error":null,"lastError":null},)"
    R"("mirror":{"sharing":false,"viewers":0,"source":"","state":"off"})";
const std::string kIndicators =
    R"("indicators":[{"on":false,"color":"#000000","blinkMs":0,"fadeMs":0},)"
    R"({"on":false,"color":"#000000","blinkMs":0,"fadeMs":0},)"
    R"({"on":false,"color":"#000000","blinkMs":0,"fadeMs":0}],)";
}

void setUp() {}
void tearDown() {}

// The ESP32 device document.
static void test_esp32_document_is_unchanged() {
  Fixture f;
  const std::string expected =
      std::string(R"({"version":")") + AWTRIX_NG_VERSION +
      R"(","uid":"a1b2c3d4e5f6","boardType":"awtrixng","soc":"esp32",)"
      R"("updateImage":"firmware.bin","ipAddress":"192.168.1.50","macAddress":"A1:B2:C3:D4:E5:F6",)"
      R"("hostname":"awtrix-abc123",)"
      R"("wifiRssi":-61,"uptimeSeconds":1234,"freeHeapBytes":118234,"minFreeHeapBytes":91560,)"
      R"("largestFreeBlockBytes":63488,"scriptingRunning":true,"scriptHeapPool":"internal",)"
      R"("scriptHeapBudgetBytes":98304,"resetReason":"poweron","fps":40,"brightness":120,)"
      R"("lightLevel":12.3,"ldrRaw":812,"batteryPercent":87,"batteryVoltage":4.05,)"
      R"("batteryPinMillivolts":2262,"lowBattery":false,"temperature":21.5,"humidity":40,)"
      R"("matrixPower":true,"currentApp":"Time",)" + kIndicators + kLinks + "}";
  TEST_ASSERT_EQUAL_STRING(expected.c_str(),
                           buildDeviceJson(f.engine, "a1b2c3d4e5f6", esp32Facts()).c_str());
}

static void test_members_a_platform_cannot_measure_are_left_out() {
  Fixture f;
  DeviceFacts facts = esp32Facts();
  facts.hasMacAddress = false;
  facts.hasLargestFreeBlock = false;
  facts.hasBatteryDivider = false;
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", facts);
  TEST_ASSERT_EQUAL(std::string::npos, json.find("macAddress"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("ipAddress":"192.168.1.50","hostname")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find("largestFreeBlockBytes"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find("batteryPinMillivolts"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("minFreeHeapBytes":91560,"scriptingRunning")"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("batteryVoltage":4.05,"lowBattery")"));
}

static void test_platform_members_follow_the_shared_ones() {
  Fixture f;
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", esp32Facts(),
      [](api::JsonWriter& w) { w.key("update").beginObject().member("state", "idle").endObject(); });
  const std::string tail = R"("state":"off"},"update":{"state":"idle"}})";
  TEST_ASSERT_TRUE(json.size() > tail.size());
  TEST_ASSERT_EQUAL_STRING(tail.c_str(), json.substr(json.size() - tail.size()).c_str());
}

// Raw readings come from the chip, before tempOffset/humOffset; the calibrated fields keep
// their meaning. One decimal, like their calibrated siblings.
static void test_raw_readings_and_sensor_type_are_reported() {
  Fixture f;
  RuntimeState& rt = f.engine.state().runtime();
  SensorReading r;
  r.present = true;
  r.hasHumidity = true;
  r.hasPressure = true;
  r.temperatureC = 30.46f;
  r.humidity = 55.04f;
  r.pressureHpa = 1013.24f;
  applySensorReading(rt, r, -9.0f, -5.0f);

  DeviceFacts facts = esp32Facts();
  facts.hasPressure = true;
  facts.sensorType = "BME280";
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", facts);
  TEST_ASSERT_NOT_EQUAL(std::string::npos,
      json.find(R"("temperature":21.5,"temperatureRaw":30.5,"humidity":50,"humidityRaw":55,)"
                R"("pressureHpa":1013.2,"sensorType":"BME280")"));
}

// No sensor was found: no temperature fields at all, and no sensor type. Never a zero.
static void test_no_sensor_leaves_raw_fields_and_type_out() {
  Fixture f;
  RuntimeState& rt = f.engine.state().runtime();
  rt.temperatureRawC = 30.5f;
  rt.hasTemperatureRaw = true;
  rt.humidityRaw = 55.0f;
  rt.hasHumidityRaw = true;

  DeviceFacts facts = esp32Facts();
  facts.hasTemperature = false;
  facts.hasHumidity = false;
  facts.hasPressure = false;
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", facts);
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("temperatureRaw")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("humidityRaw")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("sensorType")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("temperature":)"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("humidity":)"));
}

// The chip was found but no reading has arrived yet: the type is known, the raw values are not
// reported as a made-up zero.
static void test_a_found_sensor_without_a_reading_reports_no_raw() {
  Fixture f;
  DeviceFacts facts = esp32Facts();
  facts.sensorType = "SHT31";
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", facts);
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("temperature":21.5,"humidity":40)"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("temperatureRaw")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("humidityRaw")"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("sensorType":"SHT31")"));
}

// A temperature-only sensor (BMP280) has no humidity, raw or calibrated.
static void test_raw_humidity_stays_out_without_a_humidity_sensor() {
  Fixture f;
  RuntimeState& rt = f.engine.state().runtime();
  rt.temperatureRawC = 30.5f;
  rt.hasTemperatureRaw = true;
  rt.humidityRaw = 55.0f;
  rt.hasHumidityRaw = true;

  DeviceFacts facts = esp32Facts();
  facts.hasHumidity = false;
  facts.sensorType = "BMP280";
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", facts);
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("temperatureRaw":30.5)"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("humidity")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("humidityRaw")"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("sensorType":"BMP280")"));
}

// The remote host gets only calibrated values over the wire: RemoteRole::takeReadings writes
// rt.temperatureC / rt.humidity directly and never calls applySensorReading, and the wire
// Sensors (RemoteWire) carry no raw values or sensor type. So the calibrated keys are
// reported, but the raw keys and sensorType stay out; do not "fix" this by expecting raw keys.
static void test_remote_path_reports_calibrated_values_without_raw_or_type() {
  Fixture f;
  RuntimeState& rt = f.engine.state().runtime();
  rt.hasTemperatureRaw = false;
  rt.hasHumidityRaw = false;

  DeviceFacts facts = esp32Facts();
  facts.hasTemperature = true;
  facts.hasHumidity = true;
  // sensorType left empty (the default), as no sensor type crosses the wire.
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", facts);
  TEST_ASSERT_NOT_EQUAL(std::string::npos, json.find(R"("temperature":21.5)"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("temperatureRaw")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("humidityRaw")"));
  TEST_ASSERT_EQUAL(std::string::npos, json.find(R"("sensorType")"));
}

static void test_mirror_status_reports_the_followed_clock() {
  Fixture f;
  mirror::Status& status = f.engine.state().runtime().mirror;
  status.sharing = true;
  status.viewers = 2;
  status.source = "kitchen.local";
  status.follow = mirror::FollowState::SizeMismatch;
  status.sourceWidth = 52;
  status.sourceHeight = 16;
  const std::string json = buildDeviceJson(f.engine, "a1b2c3d4e5f6", esp32Facts());
  TEST_ASSERT_NOT_EQUAL(std::string::npos,
      json.find(R"("mirror":{"sharing":true,"viewers":2,"source":"kitchen.local",)"
                R"("state":"sizeMismatch","sourceWidth":52,"sourceHeight":16})"));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_esp32_document_is_unchanged);
  RUN_TEST(test_raw_readings_and_sensor_type_are_reported);
  RUN_TEST(test_no_sensor_leaves_raw_fields_and_type_out);
  RUN_TEST(test_a_found_sensor_without_a_reading_reports_no_raw);
  RUN_TEST(test_raw_humidity_stays_out_without_a_humidity_sensor);
  RUN_TEST(test_remote_path_reports_calibrated_values_without_raw_or_type);
  RUN_TEST(test_members_a_platform_cannot_measure_are_left_out);
  RUN_TEST(test_mirror_status_reports_the_followed_clock);
  RUN_TEST(test_platform_members_follow_the_shared_ones);
  return UNITY_END();
}
