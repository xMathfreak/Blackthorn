#include "Blackthorn/Core/PathResolver.hpp"

#include <SDL3/SDL.h>

#include "Blackthorn/Debug/Logger.hpp"

namespace Blackthorn {

bool PathResolver::init(const PrefPathConfig& cfg) {
	if (cfg.overridePath.has_value()) {
		rootPath = *cfg.overridePath;
	} else {
		if (cfg.organization.empty() || cfg.application.empty()) {
			BT_ERROR("PathResolver: Path resolver requires an organization and"
				" application name, or an explicit override path.");
			return false;
		}

		char* path = SDL_GetPrefPath(
			cfg.organization.c_str(),
			cfg.application.c_str()
		);

		if (!path) {
			BT_ERROR("PathResolver: Failed to obtain preference path: {}", SDL_GetError());
			return false;
		}

		rootPath = path;
		SDL_free(path);
	}

	std::error_code ec;
	std::filesystem::create_directories(rootPath, ec);

	if (ec) {
		BT_ERROR("PathResolver: Failed to create preference directory: {}", ec.message());
		return false;
	}

	return true;
}

std::filesystem::path PathResolver::resolve(
	const std::filesystem::path& relative
) const {
	return rootPath / relative;
}

} // namespace Blackthorn