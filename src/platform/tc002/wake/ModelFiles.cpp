#include "platform/tc002/wake/ModelFiles.h"

#include <algorithm>
#include <limits>

#include "core/api/JsonReader.h"
#include "platform/posix/Files.h"
#include "platform/tc002/wake/WakeFrontend.h"

namespace awtrix::tc002::wake {
namespace {
constexpr long long kFrontendStepMs = WakeFrontend::kStepMs;

std::size_t clampedSize(long long value) {
  if (value < 0) return 0;
  return static_cast<std::size_t>(
      std::min<unsigned long long>(static_cast<unsigned long long>(value), std::numeric_limits<std::size_t>::max()));
}

bool settings(const api::JsonReader& object, double& cutoff, std::size_t& window) {
  long long size = 0;
  if (!api::memberValue(object, "probability_cutoff").asDouble(cutoff) ||
      !api::memberValue(object, "sliding_window_size").asLong(size))
    return false;
  window = clampedSize(size);
  return true;
}
}

bool parseModelSettings(std::string_view json, const std::string& where, double& cutoff, std::size_t& window,
                        std::string& error) {
  const api::JsonReader root(json);
  const api::JsonReader micro = api::memberValue(root, "micro");
  const bool top = root.isObject() && settings(root, cutoff, window);
  if (!top && !(root.isObject() && settings(micro, cutoff, window))) {
    error = where + " needs probability_cutoff and sliding_window_size";
    return false;
  }
  const api::JsonReader step = api::memberValue(top ? root : micro, "feature_step_size");
  long long stepMs = 0;
  if (api::present(step) && (!step.asLong(stepMs) || stepMs != kFrontendStepMs)) {
    error = where + ": feature_step_size must be " + std::to_string(kFrontendStepMs);
    return false;
  }
  return true;
}

bool readModelFiles(const std::string& modelPath, ModelFiles& out, std::string& error) {
  const auto dot = modelPath.rfind('.');
  out.settingsPath = (dot == std::string::npos ? modelPath : modelPath.substr(0, dot)) + ".json";
  std::string json;
  if (!posix::readText(out.settingsPath, json, kMaxSettingsBytes)) {
    error = "cannot read " + out.settingsPath;
    return false;
  }
  if (!parseModelSettings(json, out.settingsPath, out.cutoff, out.window, error)) return false;
  out.model = std::make_shared<const posix::MappedFile>(modelPath, kMaxModelBytes);
  if (!out.model->valid()) {
    error = "cannot read " + modelPath;
    return false;
  }
  return true;
}

}
