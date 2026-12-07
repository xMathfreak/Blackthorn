#pragma once

#include <filesystem>

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Core/PrefPathConfig.hpp"

namespace Blackthorn {

class BLACKTHORN_API PathResolver {
public:
	bool init(const PrefPathConfig& cfg);

	[[nodiscard]] const std::filesystem::path& root() const {
		return rootPath;
	}

	[[nodiscard]] std::filesystem::path resolve(
		const std::filesystem::path& relative
	) const;

private:
	std::filesystem::path rootPath;
};

} // namespace Blackthorn