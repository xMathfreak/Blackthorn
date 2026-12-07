#pragma once

#include <filesystem>
#include <string>
#include <optional>

#include "Blackthorn/Core/Export.hpp"

namespace Blackthorn {

struct BLACKTHORN_API PrefPathConfig {
	std::string organization;
	std::string application;

	/// If set, overrides SDL_GetPrefPath().
	std::optional<std::filesystem::path> overridePath;
};

} // namespace Blackthorn