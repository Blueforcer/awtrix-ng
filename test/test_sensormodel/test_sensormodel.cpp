#include <unity.h>

#include <cmath>
#include <limits>

#include "core/RuntimeState.h"
#include "core/sensing/SensorModel.h"

using namespace awtrix;

namespace {

SensorReading reading(float temperatureC, float humidity) {
  SensorReading r;
  r.present = true;
  r.hasHumidity = true;
  r.temperatureC = temperatureC;
  r.humidity = humidity;
  return r;
}

void test_raw_values_do_not_move_with_the_offset() {
  // Zero, positive, negative, fractional, and the stock TC001 defaults (-9.0 / 0.0).
  const float offsets[][2] = {{0.0f, 0.0f}, {2.5f, 5.0f}, {-3.5f, -10.0f}, {-9.0f, 0.0f}, {1.25f, -2.75f}};
  for (const auto& offset : offsets) {
    RuntimeState rt;
    applySensorReading(rt, reading(29.4f, 55.6f), offset[0], offset[1]);
    TEST_ASSERT_TRUE(rt.hasTemperatureRaw);
    TEST_ASSERT_TRUE(rt.hasHumidityRaw);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 29.4f, rt.temperatureRawC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 55.6f, rt.humidityRaw);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 29.4f + offset[0], rt.temperatureC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 55.6f + offset[1], rt.humidity);
  }
}

void test_an_absent_sensor_leaves_everything_untouched() {
  RuntimeState rt;
  rt.temperatureC = 21.0f;
  rt.humidity = 40.0f;
  rt.pressureHpa = 1013.0f;
  SensorReading r = reading(99.0f, 99.0f);
  r.present = false;
  r.hasPressure = true;
  r.pressureHpa = 1.0f;
  applySensorReading(rt, r, -9.0f, 3.0f);
  TEST_ASSERT_FALSE(rt.hasTemperatureRaw);
  TEST_ASSERT_FALSE(rt.hasHumidityRaw);
  TEST_ASSERT_EQUAL_FLOAT(21.0f, rt.temperatureC);
  TEST_ASSERT_EQUAL_FLOAT(40.0f, rt.humidity);
  TEST_ASSERT_EQUAL_FLOAT(1013.0f, rt.pressureHpa);
}

void test_a_non_finite_temperature_keeps_the_last_values() {
  RuntimeState rt;
  applySensorReading(rt, reading(20.0f, 40.0f), 0.0f, 0.0f);
  SensorReading bad = reading(std::numeric_limits<float>::quiet_NaN(), 41.0f);
  applySensorReading(rt, bad, -9.0f, 1.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 20.0f, rt.temperatureRawC);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 20.0f, rt.temperatureC);
  // The humidity half of the same reading is still usable.
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 41.0f, rt.humidityRaw);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 42.0f, rt.humidity);
}

void test_a_temperature_only_sensor_reports_no_raw_humidity() {
  RuntimeState rt;
  rt.humidity = 33.0f;
  SensorReading r = reading(24.5f, 88.0f);
  r.hasHumidity = false;
  r.hasPressure = true;
  r.pressureHpa = 1001.2f;
  applySensorReading(rt, r, -9.0f, 5.0f);
  TEST_ASSERT_TRUE(rt.hasTemperatureRaw);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 24.5f, rt.temperatureRawC);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 15.5f, rt.temperatureC);
  TEST_ASSERT_FALSE(rt.hasHumidityRaw);
  TEST_ASSERT_EQUAL_FLOAT(33.0f, rt.humidity);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1001.2f, rt.pressureHpa);
}

void test_an_infinite_humidity_keeps_the_last_values() {
  RuntimeState rt;
  SensorReading r = reading(22.0f, std::numeric_limits<float>::infinity());
  applySensorReading(rt, r, 1.0f, 1.0f);
  TEST_ASSERT_TRUE(rt.hasTemperatureRaw);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 23.0f, rt.temperatureC);
  TEST_ASSERT_FALSE(rt.hasHumidityRaw);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, rt.humidity);
}

}  // namespace

void setUp() {}
void tearDown() {}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_raw_values_do_not_move_with_the_offset);
  RUN_TEST(test_an_absent_sensor_leaves_everything_untouched);
  RUN_TEST(test_a_non_finite_temperature_keeps_the_last_values);
  RUN_TEST(test_a_temperature_only_sensor_reports_no_raw_humidity);
  RUN_TEST(test_an_infinite_humidity_keeps_the_last_values);
  return UNITY_END();
}
