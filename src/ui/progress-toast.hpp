#pragma once

#include <cstdint>
#include <string>

namespace oos {

// Small "Loading <file>" window in the bottom-right corner of the OBS main
// window, with a step text, a progress bar and the elapsed time. One per
// source (key), stacked if several load at once. It is not modal, so OBS
// stays usable while Office exports. Every function is safe on any thread.
//
// It only appears if loading takes longer than a moment, so cached files
// that open instantly don't flash a window.
void progress_begin(uintptr_t key, const std::string &file_path);
// percent: 0-100, or -1 for a busy bar when the step can't be measured.
void progress_update(uintptr_t key, const std::string &step, int percent);
void progress_end(uintptr_t key);

} // namespace oos
