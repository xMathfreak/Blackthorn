#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

#include "AssetTypeInfo.hpp"
#include "Blackthorn/Assets/ExtensionMap.hpp"

namespace BTPacker {

/**
 * @brief Prints an "Invalid type ID" error if @p typeID fails validation.
 *
 * Applies Blackthorn::Assets::validateTypeID(), which includes the rule that
 * the "blackthorn." namespace is reserved for built-in types. The error is
 * written to stderr in the form:
 *
 * @code
 * Error: Invalid type ID 'blackthorn.voxel-world' (exts.json, extension '.vox').
 *
 * The 'blackthorn.' namespace is reserved for engine types.
 * @endcode
 *
 * @param typeID The ID to check.
 * @param where Text for the parenthesis, saying where the ID came from.
 * @return True if the ID is valid. False after printing the error.
 */
bool reportInvalidTypeID(std::string_view typeID, std::string_view where);

/**
 * @brief Prints a warning if @p typeID has no namespace (contains no '.').
 *
 * This is only a warning: type IDs otherwise pass through unchanged. It
 * mostly catches legacy names such as "Texture" in old manifests, which would
 * otherwise become a brand new custom type.
 */
void warnIfNotNamespaced(std::string_view typeID);

/**
 * @brief The extension-to-type table and per-type packing policy used by
 * generate-manifest.
 *
 * Starts out with the engine's built-in mappings. External JSON files
 * (--type-map) add to it:
 *
 * @code{.json}
 * {
 *     "types": {
 *         "com.example.voxel-world": { "compress": false }
 *     },
 *     "extensions": {
 *         ".vox": "com.example.voxel-world",
 *         ".dlg": "com.example.dialogue"
 *     }
 * }
 * @endcode
 *
 * Both sections are optional. Rules, all enforced by loadFile():
 *  - Type IDs must pass validateTypeID(). "blackthorn." is reserved.
 *  - An extension that already has a different mapping is a conflict, and an
 *    error. External files can never override built-in mappings.
 *  - "types" may declare custom types only. Built-in policies are fixed.
 *  - ".metadata" and the always-excluded extensions cannot be mapped.
 *  - "//" comments are allowed.
 */
class TypeMapping {
public:
	/**
	 * @brief Loads one external mapping file.
	 *
	 * Prints a diagnostic to stderr and returns false on any problem. The
	 * mapping may be partially updated after a failure, so callers should
	 * abort.
	 *
	 * @param path Path to the JSON mapping file.
	 * @return True on success.
	 */
	bool loadFile(const std::filesystem::path& path);

	/** @brief The extension table: built-in mappings plus everything loaded so far. */
	[[nodiscard]] const Blackthorn::Assets::ExtensionMap& extensions() const noexcept {
		return extensionMap;
	}

	/**
	 * @brief Returns the packing policy for @p typeID.
	 *
	 * Built-in policy first, then a declared custom type, otherwise the
	 * default (compress).
	 */
	[[nodiscard]] AssetTypeInfo infoFor(const std::string& typeID) const;

private:
	struct DeclaredType {
		AssetTypeInfo info;
		std::string origin; ///< Name of the file that declared the type.
	};

	Blackthorn::Assets::ExtensionMap extensionMap;
	std::map<std::string, DeclaredType> declared;
};

} // namespace BTPacker
