#pragma once

#include <filesystem>
#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "Manifest.hpp"

namespace BTPacker {

/**
 * @class ManifestGenerator
 * @brief Scans an asset directory and generates a .pack.json manifest.
 *
 * Every asset path in the generated manifest is relative to @c projectRoot,
 * which is also the engine's runtime working directory. The path string is
 * the asset ID, so a path that loads in loose-file mode is exactly the path
 * that packs under the same ID.
 *
 * Each file's type ID comes from its extension: first the built-in table, then
 * any mappings supplied with --type-map. A file whose extension has no mapping
 * is packed as "blackthorn.raw", unless --no-raw is given, in which case it is
 * skipped.
 *
 * Some files are never collected. ".btp", ".key" and ".pub" files are always
 * skipped, so a pack cannot contain another pack or a signing key, and common
 * editor litter (".DS_Store", "Thumbs.db" and so on) is skipped silently. These
 * rules cannot be overridden.
 *
 * @section usage Usage
 * @code
 * btpacker generate-manifest
 *     [--root my_mod]
 *     [--exclude video]
 *     [--exclude-ext .psd]
 *     [--type-map types.json]
 *     [--no-raw]
 *     [--level 3]
 *     [--no-symbols]
 *     <input>
 *     <output>
 * @endcode
 */
class ManifestGenerator {
public:
	struct Options {
		std::filesystem::path input;        ///< Path to scan for assets.
		std::filesystem::path output;       ///< Path to write the generated .pack.json.
		std::string root;                   ///< Virtual root path written into the packer.
		int                   compressionLevel = 3;
		bool                  writeSymbolTable = true;
		std::vector<std::string> excludeDirs;    ///< Subdirectory names to skip entirely (e.g. "video").

		/// Extra extensions to skip (--exclude-ext), e.g. ".psd". Normalized before use.
		std::vector<std::string> excludeExtensions;

		/// External extension-to-type mapping files (--type-map). See TypeMapping.
		std::vector<std::string> typeMapFiles;

		/// If false (--no-raw), files with an unmapped extension are skipped instead of
		/// being packed as "blackthorn.raw".
		bool collectRaw = true;
	};

	/**
	 * @brief Scans @p opts.input and writes a manifest to @p opts.output.
	 *
	 * @param opts  Generation options.
	 * @param log   Stream for progress output.
	 * @return true on success.
	 */
	static bool generate(const Options& opts, std::ostream& log);

private:
	/**
	 * @brief Writes the collected asset list as a formatted JSON manifest.
	 *
	 * @param opts         Generation options.
	 * @param assets       Collected asset entries, paths relative to projectRoot.
	 * @param types        Packing policy for each custom type used by @p assets.
	 *                     Built-in types are never listed.
	 * @param log          Stream for progress output.
	 * @param metadataPath Metadata path relative to projectRoot, or empty.
	 * @return true on success.
	 */
	static bool writeManifest(
		const Options&                          opts,
		const std::vector<ManifestAsset>&       assets,
		const std::map<std::string, AssetTypeInfo>& types,
		std::ostream&                           log,
		const std::string&                      metadataPath
	);
};

} // namespace BTPacker
