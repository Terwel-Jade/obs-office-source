#include "source-registry.hpp"
#include "office-source.hpp"

#include <cstring>

namespace oos {

bool is_office_source(obs_source_t *source)
{
	const char *id = source ? obs_source_get_unversioned_id(source) : nullptr;
	return id && strcmp(id, kSourceId) == 0;
}

OfficeSource *office_source_from(obs_source_t *source)
{
	if (!is_office_source(source))
		return nullptr;
	return static_cast<OfficeSource *>(obs_obj_get_data(source));
}

std::vector<std::string> list_office_source_names()
{
	std::vector<std::string> names;
	obs_enum_sources(
		[](void *param, obs_source_t *source) {
			if (is_office_source(source))
				static_cast<std::vector<std::string> *>(param)->emplace_back(obs_source_get_name(source));
			return true;
		},
		&names);
	return names;
}

} // namespace oos
