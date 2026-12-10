#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

#include "Blackthorn/Assets/BuiltinAssetTypes.hpp"

namespace Blackthorn::Assets {

/**
 * @brief Extensions that must never end up in a pack.
 *
 * ".btp" prevents a pack from containing another pack. ".key" and ".pub" are
 * reserved for the pack-signing feature, so private and public keys can never
 * be shipped by accident inside an asset pack.
 *
 * Matching is ASCII case-insensitive. Nothing can override this list.
 */
inline constexpr auto FORBIDDEN_EXTENSIONS = std::to_array<std::string_view>({
	".btp",
	".key",
	".pub",
});

/**
 * @brief Editor and version-control litter that is never an asset.
 *
 * Compared against the whole filename, ASCII case-insensitive, and given in
 * lowercase.
 */
inline constexpr auto HOUSEKEEPING_FILENAMES = std::to_array<std::string_view>({
	".ds_store",
	"thumbs.db",
	"desktop.ini",
	".gitkeep",
	".gitignore",
	".gitattributes",
});

/**
 * @brief How a path is treated by the built-in exclusion rules.
 */
enum class ExclusionKind : uint8_t {
	None, ///< Not excluded by the built-in rules.

	/// Skipped silently. Never an error.
	Housekeeping,

	/// Never packed. btpacker's generate skips it with a warning, and
	/// Packer::pack rejects a manifest that contains it, so a hand-written
	/// manifest cannot bypass the rule.
	Forbidden
};

/**
 * @brief Classifies @p path against the built-in exclusion rules.
 *
 * Only the filename is inspected, never the directories above it. These
 * rules apply on top of, and cannot be overridden by, any user-supplied
 * exclude option.
 *
 * @param path Any path. Only its final component is examined.
 * @return Forbidden if the extension (or the whole filename, for dotfiles
 *         such as ".key") is in FORBIDDEN_EXTENSIONS, Housekeeping if the
 *         filename is in HOUSEKEEPING_FILENAMES, otherwise None.
 */
[[nodiscard]] inline ExclusionKind classifyExclusion(const std::filesystem::path& path) {
	const std::string name = Detail::toLowerAscii(path.filename().string());
	const std::string extension = Detail::toLowerAscii(path.extension().string());

	for (const std::string_view forbidden : FORBIDDEN_EXTENSIONS) {
		// std::filesystem reports no extension for a dotfile named exactly
		// ".key", so the filename is compared as well.
		if (extension == forbidden || name == forbidden)
			return ExclusionKind::Forbidden;
	}

	for (const std::string_view housekeeping : HOUSEKEEPING_FILENAMES) {
		if (name == housekeeping)
			return ExclusionKind::Housekeeping;
	}

	return ExclusionKind::None;
}

} // namespace Blackthorn::Assets
