#pragma once

#include <filesystem>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>

#include "AssetNormalize.hpp"
#include "AssetReference.hpp"
#include "Blackthorn/Assets/AssetStream.hpp"
#include "Blackthorn/Assets/ExtensionMap.hpp"
#include "Blackthorn/Assets/PackMount.hpp"
#include "Blackthorn/Core/Export.hpp"

namespace Blackthorn::Assets {

/**
 * @brief Bytes for one asset, plus the canonical ID they were requested under.
 *
 * The canonical ID is what loaders use as the base for resolving references
 * inside the asset's data. sourcePath is for diagnostics only.
 *
 * typeID is the asset's type, e.g. "blackthorn.texture". See AssetResolver::typeOf().
 */
struct BLACKTHORN_API AssetBytes {
	std::vector<U8> bytes;
	std::string     id;
	std::string     sourcePath;
	std::string     typeID;
};

/**
 * @class AssetResolver
 * @brief Single entry point for reading asset bytes and expanding references.
 *
 * Every asset ID is a canonical path of the form root/path/to/file, where the
 * first segment is a top-level folder under the loose root. The same ID works
 * in both build modes:
 *
 * - Loose builds read `looseRoot() / id` from disk.
 * - BT_PACK_MODE builds search mounted packs, highest priority first. A miss
 *   is an error. There is no loose-file fallback, so missing content fails
 *   loudly instead of hiding a packing mistake.
 *
 * @section references References inside data files
 * Data files reference other assets using resolveReference():
 *   smoke.png              relative to the containing file's directory
 *   ../textures/x.png      relative, climbing up but never past the root
 *   @root/particles/x.png  absolute within the containing file's own root
 *   @engine/particles/x.png absolute in the named root "engine"
 *
 * @section mount_order Mount order (pack mode)
 * Mounts are searched in reverse insertion order, so the last pack mounted
 * wins any ID conflict. Base game packs mount first, DLC and mods mount last.
 *
 * @section types Asset types
 * Every asset has a type ID such as "blackthorn.texture" or
 * "com.example.voxel-world", reported by typeOf() and AssetBytes::typeID. The
 * loader that handles an asset is chosen from it.
 *
 * - Pack mode: the type btpacker recorded in the pack's type table.
 * - Loose mode: derived from the file extension using the extension map, which
 *   starts with the engine's built-in mappings. Add more with
 *   addExtensionMapping() or loadExtensionMappings(). An extension with no
 *   mapping is "blackthorn.raw", exactly what btpacker does when it packs the
 *   same file, so both modes agree on every asset's type.
 *
 * @section thread_safety Thread safety
 * resolve(), has(), typeOf(), and resolveReference() are safe to call from any
 * thread. mount(), unmount(), setLooseRoot(), addExtensionMapping(), and
 * loadExtensionMappings() take an exclusive lock.
 */
class BLACKTHORN_API AssetResolver {
public:
	AssetResolver() = default;
	~AssetResolver() = default;

	AssetResolver(const AssetResolver&) = delete;
	AssetResolver& operator=(const AssetResolver&) = delete;

	/**
	 * @brief Sets the directory that loose-mode IDs are relative to.
	 *
	 * Defaults to the working directory at construction. Thread-safe.
	 *
	 * @param root Directory containing the top-level asset folders.
	 */
	void setLooseRoot(const std::filesystem::path& root);

	/// Current loose root.
	std::filesystem::path looseRoot() const;

	/**
	 * @brief Mounts a .btp file onto the top of the priority stack.
	 *
	 * Thread-safe. If the same path is already mounted, this is a no-op and
	 * returns true.
	 *
	 * @return true if the pack was mounted (or was already mounted).
	 */
	bool mount(const std::filesystem::path& path);

	/**
	 * @brief Unmounts a previously mounted pack file.
	 *
	 * Thread-safe. Assets already loaded from this pack stay in Store.
	 * If @p path is not mounted, this is a no-op.
	 */
	void unmount(const std::filesystem::path& path);

	/**
	 * @brief Reads the bytes for a canonical asset ID.
	 *
	 * @param id A canonical ID such as "assets/particles/smoke.png". The ID is
	 *           normalized before use, so "assets\\particles\\smoke.png" is
	 *           accepted and refers to the same asset.
	 * @return The bytes and canonical ID, or std::nullopt if the asset is not
	 *         found (not in any mounted pack in BT_PACK_MODE, not on disk
	 *         otherwise). Misses are logged.
	 */
	std::optional<AssetBytes> resolve(std::string_view id) const;

	/**
	 * @brief Opens an incremental stream over an asset's bytes.
	 *
	 * Searches the same way as resolve(). The first match wins and is streamed
	 * even if it can't be, so a higher-priority compressed entry is never
	 * silently replaced by a lower-priority one.
	 *
	 * Loose mode always returns a LooseAssetStream when the file exists. Pack
	 * mode returns a PackedAssetStream only for uncompressed entries. Compressed
	 * entries return nullptr, and so do misses. resolve() can read those instead.
	 *
	 * @param id A canonical ID, normalized before use.
	 */
	std::unique_ptr<IO::InputStream> open(std::string_view id) const;

	/**
	 * @brief Resolves a reference written inside the asset with ID @p baseID.
	 *
	 * See the class documentation for the reference forms. This does not check
	 * that the target exists; resolve() does that.
	 *
	 * @return The canonical ID, or std::nullopt if the reference is invalid.
	 */
	std::optional<std::string> resolveReference(std::string_view baseID, std::string_view ref) const;

	/**
	 * @brief Returns true if the asset exists in the active mode's storage.
	 *
	 * Does not read or decompress the asset.
	 */
	bool has(std::string_view id) const;

	/**
	 * @brief Returns the type ID of an asset. See the class documentation.
	 *
	 * Pack mode returns the type from the highest-priority mounted pack that
	 * contains the asset, or std::nullopt if no pack does. Loose mode never
	 * returns std::nullopt for a valid ID: it maps the extension, and falls back
	 * to "blackthorn.raw". It does not check that the file exists.
	 *
	 * @param id A canonical ID, normalized before use.
	 * @return The type ID, or std::nullopt if the ID is invalid or not found.
	 */
	std::optional<std::string> typeOf(std::string_view id) const;

	/**
	 * @brief Maps a file extension to a type ID for loose-mode type lookups.
	 *
	 * Adds to the extension map. A mapping that disagrees with an existing one,
	 * built-in or not, is rejected and logged: mappings never override. An
	 * identical mapping is accepted. The type ID must pass validateTypeID(), so
	 * the "blackthorn." namespace is limited to built-in types.
	 *
	 * Thread-safe.
	 *
	 * @param extension Extension such as ".vox" (the dot is optional, case is ignored).
	 * @param typeID    The type ID to map it to.
	 * @param origin    Label for log messages.
	 * @return true if the mapping is now in effect.
	 */
	bool addExtensionMapping(std::string_view extension, std::string_view typeID, std::string_view origin = "code");

	/**
	 * @brief Loads extension mappings from a JSON file, the same format btpacker's
	 *        --type-map reads.
	 *
	 * @code{.json}
	 * { "extensions": { ".vox": "com.example.voxel-world" } }
	 * @endcode
	 *
	 * Other keys, such as btpacker's "types" packing policy, are ignored. "//"
	 * comments are allowed. The file is applied all or nothing: if any mapping
	 * is invalid or conflicts, the first problem is logged and nothing changes.
	 *
	 * Thread-safe.
	 *
	 * @return true if the file was read and every mapping applied.
	 */
	bool loadExtensionMappings(const std::filesystem::path& file);

	/// Number of currently mounted packs.
	size_t mountCount() const;

	/**
	 * @brief Returns the metadata of the pack mounted at @p path.
	 *
	 * @return The pack's PackMetadata, or std::nullopt if no pack is mounted
	 *         at @p path.
	 */
	std::optional<PackMetadata> getPackMetadata(const std::filesystem::path& path) const;

private:
	/// Mounts in insertion order. resolve() iterates in reverse for last-wins.
	std::vector<PackMount> mounts;

	/// Loose-mode root directory.
	std::filesystem::path looseRootPath = std::filesystem::current_path();

	/// Extension to type ID table for loose mode. Starts with the built-in mappings.
	ExtensionMap extensionMap;

	/// Guards mounts, looseRootPath, and extensionMap.
	mutable std::shared_mutex mutex;

	/// Loose-mode type of a normalized ID: its mapped type, else "blackthorn.raw".
	std::string looseTypeOf(const std::string& normalizedID) const;
};

} // namespace Blackthorn::Assets
