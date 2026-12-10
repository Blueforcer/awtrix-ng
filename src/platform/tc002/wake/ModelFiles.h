#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

#include "platform/posix/Files.h"

namespace awtrix::tc002::wake {

// The largest model and settings file the clock reads.
constexpr std::size_t kMaxModelBytes = 512 * 1024, kMaxSettingsBytes = 4096;

struct ModelFiles {
  std::shared_ptr<const posix::MappedFile> model;
  std::string settingsPath;
  double cutoff = 0;
  std::size_t window = 0;
};

bool readModelFiles(const std::string& modelPath, ModelFiles& out, std::string& error);

// probability_cutoff and sliding_window_size, at the top or under micro as in an ESPHome manifest;
// a feature_step_size, if any, must match the frontend. where names the settings in an error.
bool parseModelSettings(std::string_view json, const std::string& where, double& cutoff, std::size_t& window,
                        std::string& error);

}
