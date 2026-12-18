// Helpers for UI code (the dock) to find and talk to document sources
// without depending on whether they are on Program or Preview.
#pragma once

#include <obs.h>

#include <string>
#include <vector>

namespace oos {

class OfficeSource;

bool is_office_source(obs_source_t *source);
// Returns the plugin object behind an obs source, or nullptr.
OfficeSource *office_source_from(obs_source_t *source);

// Names of every document source in the current scene collection.
std::vector<std::string> list_office_source_names();

} // namespace oos
