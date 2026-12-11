#pragma once

#include <cmath>

#include "core/RuntimeState.h"
#include "hal/ISensorBus.h"

namespace awtrix {

// Copies one sensor reading into the runtime state. Temperature and humidity keep both the raw
// chip value, before the calibration offset, and the offset value every app and API has always
// seen. A reading the sensor did not produce (absent, or not a finite number) leaves the state
// untouched, so the raw fields never carry a made-up value.
// Like temperatureC itself, a stale raw value is kept when readings stop; nothing here clears it.
inline void applySensorReading(RuntimeState& rt, const SensorReading& reading, float tempOffset,
                               float humOffset) {
  if (!reading.present) return;
  if (std::isfinite(reading.temperatureC)) {
    rt.temperatureRawC = reading.temperatureC;
    rt.hasTemperatureRaw = true;
    rt.temperatureC = reading.temperatureC + tempOffset;
  }
  if (reading.hasHumidity && std::isfinite(reading.humidity)) {
    rt.humidityRaw = reading.humidity;
    rt.hasHumidityRaw = true;
    rt.humidity = reading.humidity + humOffset;
  }
  if (reading.hasPressure && std::isfinite(reading.pressureHpa)) {
    rt.pressureHpa = reading.pressureHpa;
  }
}

}
