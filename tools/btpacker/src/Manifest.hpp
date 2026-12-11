#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "AssetTypeInfo.hpp"

namespace BTPacker {

/**
 * @brief One asset entry inside a pack manifest.
 */
struct ManifestAsset {
	std::filesystem::path sourcePath; ///< Path relative to the input directory. Required.
	std::string typeStr;              ///< The asset's type ID, e.g. "blackthorn.texture". Required.
};

/**
 * @brief Parsed representation of a .pack.json manifest.
 *
 * A manifest lists the assets of one project, relative to that project's input
 * directory. It doesn't say where the pack will be written. The pack step
 * supplies the input directory and output path.
 *
 * @code{.json}
 * {
 *     "root": "assets",
 *     "compression_level": 3,
 *     "symbol_table": true,
 *     "metadata": "assets.metadata",
 *     "types": {
 *         "com.example.voxel-world": { "compress": false }
 *     },
 *     "assets": [
 *         { "path": "textures/player.png", "type": "blackthorn.texture" },
 *         { "path": "audio/bgm.ogg",       "type": "blackthorn.audio"   },
 *         { "path": "world.vox",           "type": "com.example.voxel-world" }
 *     ]
 * }
 * @endcode
 *
 * Fields:
 *   root              - virtual root name, prefixed to every asset ID. Defaults to the input
 *                       directory's name. Must be a single name: no '/', '\', ':', or '@', not
 *                       "." or "..", and not "root" (reserved for references).
 *   compression_level - zstd level 1-22; default 3
 *   metadata          - metadata file, relative to the input directory (optional)
 *   symbol_table      - write a debug symbol table; default true
 *   types             - packing policy for custom (non built-in) types (optional). Each key is
 *                       a type ID and each value an object with "compress" (bool, default true).
 *                       Built-in types cannot appear here: their policy is fixed.
 *   assets            - non-empty array of asset objects (required)
 *
 * Each asset object:
 *   path - path relative to the input directory. The asset ID is root + "/" + path,
 *          for example "assets/textures/player.png". (required)
 *   type - the asset's type ID (required). Either a built-in ID ("blackthorn.texture",
 *          "blackthorn.audio", "blackthorn.shader", "blackthorn.truetype-font",
 *          "blackthorn.bitmap-font", "blackthorn.sprite-clip", "blackthorn.particle-effect",
 *          "blackthorn.localization", "blackthorn.script", "blackthorn.raw") or a
 *          custom ID in your own namespace, such as "com.example.voxel-world". Custom IDs
 *          are stored in the pack unchanged. The "blackthorn." namespace is reserved for
 *          built-in IDs.
 */
struct PackManifest {
	std::string virtualRoot;          ///< Prefix for every asset ID. Validated by isValidRootName().
	std::filesystem::path metadataPath; ///< Relative to the input directory. Empty if none.
	int compressionLevel = 3;
	bool writeSymbolTable = true;

	/// Packing policy for custom types, keyed by type ID. Built-in types never appear here.
	std::map<std::string, AssetTypeInfo> types;

	std::vector<ManifestAsset> assets;

	/**
	 * @brief Returns the packing policy for @p typeID.
	 *
	 * Looks in the manifest's own "types" section, then at the built-in
	 * policies, and otherwise returns the default (compress).
	 */
	[[nodiscard]] AssetTypeInfo typeInfo(const std::string& typeID) const {
		if (const auto it = types.find(typeID); it != types.end())
			return it->second;

		if (std::optional<AssetTypeInfo> builtin = builtinTypeInfo(typeID))
			return *builtin;

		AssetTypeInfo info;
		info.id = typeID;

		return info;
	}
};

} // namespace BTPacker
