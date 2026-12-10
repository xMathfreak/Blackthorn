#pragma once

#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Blackthorn/Assets/BuiltinAssetTypes.hpp"

namespace Blackthorn::Assets {

/**
 * @brief Maps file extensions to asset type IDs.
 *
 * Starts out holding the engine's built-in mappings (BUILTIN_EXTENSIONS) and
 * accepts additional mappings from external sources such as btpacker's
 * --type-map files. External mappings can add new extensions but can never
 * override an existing mapping: a mapping that disagrees with one already
 * present is reported as a conflict and not applied.
 *
 * This class does not validate type IDs. Callers run validateTypeID() on the
 * ID first, so that the reserved "blackthorn." namespace is enforced.
 *
 * @code
 * ExtensionMap map;
 * const auto result = map.add(".vox", "com.example.voxel-world", "exts.json");
 *
 * if (result.status == ExtensionMap::AddStatus::Conflict) {
 *     // result.existing describes the mapping that is in the way.
 * }
 * @endcode
 */
class ExtensionMap {
public:
	/// Origin label recorded for the built-in mappings.
	static constexpr std::string_view BUILTIN_ORIGIN = "built-in";

	/**
	 * @brief A resolved mapping and where it came from.
	 */
	struct Mapping {
		std::string typeID; ///< The mapped type ID.
		std::string origin; ///< BUILTIN_ORIGIN, or the name of the file that defined it.
	};

	/**
	 * @brief Outcome of add().
	 */
	enum class AddStatus : uint8_t {
		Added, ///< The mapping was new and has been added.
		Duplicate, ///< An identical mapping already exists. Nothing changed.
		Conflict, ///< A different mapping already exists. Nothing changed.
		InvalidExtension ///< The extension is malformed. Nothing changed.
	};

	/**
	 * @brief Result of add().
	 */
	struct AddResult {
		AddStatus status = AddStatus::Added;

		/// The normalized extension, or the input unchanged for InvalidExtension.
		std::string extension;

		/// The mapping already in place. Only meaningful for Duplicate and Conflict.
		Mapping existing;
	};

	/** @brief Creates a map pre-filled with the built-in mappings. */
	ExtensionMap() {
		mappings.reserve(std::size(BUILTIN_EXTENSIONS));

		for (const BuiltinExtension& builtin : BUILTIN_EXTENSIONS) {
			mappings.emplace(
				std::string(builtin.extension),
				Mapping{ .typeID=std::string(builtin.typeID), .origin=std::string(BUILTIN_ORIGIN) }
			);
		}
	}

	/**
	 * @brief Normalizes user-supplied extension text to lookup form.
	 *
	 * Lowercases (ASCII) and adds the leading dot if missing, so "PNG",
	 * "png" and ".png" all become ".png".
	 *
	 * Rejects anything that std::filesystem::path::extension() could never
	 * produce, so a mapping cannot silently never match: empty text, path
	 * separators, whitespace or control characters, and extensions with more
	 * than one dot (".tar.gz").
	 *
	 * @return The normalized extension, or std::nullopt if it is malformed.
	 */
	[[nodiscard]] static std::optional<std::string> normalizeExtension(std::string_view extension) {
		std::string result;
		result.reserve(extension.size() + 1);

		if (extension.empty() || extension.front() != '.')
			result.push_back('.');

		for (const char c : extension) {
			const auto byte = static_cast<unsigned char>(c);

			if (byte <= 0x20 || byte == 0x7F || c == '/' || c == '\\')
				return std::nullopt;

			result.push_back(Detail::asciiLower(c));
		}

		// Exactly one dot, at the front, followed by at least one character.
		if (result.size() < 2 || result.find('.', 1) != std::string::npos)
			return std::nullopt;

		return result;
	}

	/**
	 * @brief Adds an extension to type ID mapping from an external source.
	 *
	 * @param extension Extension text. Normalized with normalizeExtension().
	 * @param typeID The type ID to map to. Must already be validated.
	 * @param origin Label for diagnostics, typically the mapping file's name.
	 */
	[[nodiscard]] AddResult add(
		std::string_view extension,
		std::string_view typeID,
		std::string_view origin
	) {
		AddResult result;

		const std::optional<std::string> normalized = normalizeExtension(extension);

		if (!normalized) {
			result.status = AddStatus::InvalidExtension;
			result.extension = std::string(extension);
			return result;
		}

		result.extension = *normalized;

		const auto [it, inserted] = mappings.try_emplace(
			*normalized,
			Mapping{ .typeID=std::string(typeID), .origin=std::string(origin) }
		);

		if (inserted)
			return result;

		result.existing = it->second;
		result.status = (it->second.typeID == typeID) ? AddStatus::Duplicate : AddStatus::Conflict;

		return result;
	}

	/**
	 * @brief Looks up the mapping for an extension.
	 *
	 * @param normalizedExtension Lowercase extension with its leading dot, as
	 *        produced by normalizeExtension() or by lowercasing
	 *        std::filesystem::path::extension().
	 * @return The mapping, or nullptr if the extension is unmapped. The
	 *         pointer stays valid until the map is destroyed.
	 */
	[[nodiscard]] const Mapping* find(std::string_view normalizedExtension) const {
		const auto it = mappings.find(std::string(normalizedExtension));
		return it != mappings.end() ? &it->second : nullptr;
	}

	/** @brief Number of mapped extensions, built-in and external. */
	[[nodiscard]] size_t size() const noexcept {
		return mappings.size();
	}

private:
	std::unordered_map<std::string, Mapping> mappings;
};

} // namespace Blackthorn::Assets
