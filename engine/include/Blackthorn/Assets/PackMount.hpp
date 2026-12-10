#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Blackthorn/Assets/AssetStream.hpp"
#include "Blackthorn/Assets/PackFormat.hpp"
#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Types/Numeric.hpp"

namespace Blackthorn::Assets {

/**
 * @brief Decompressed asset bytes returned by PackMount::read().
 *
 * Move-only. Owns the decompressed byte buffer so callers can pass it
 * directly to an IAsyncAssetLoader::upload() without any extra copy.
 */
struct BLACKTHORN_API PackedAssetData {
	std::vector<U8> bytes; ///< Decompressed asset bytes, ready to pass to a loader.
	std::string typeID; ///< The entry's type ID from the pack's type table, e.g. "blackthorn.texture". Used to dispatch to the right loader.
	std::string sourcePath; ///< Original source path. Empty in release builds.

	PackedAssetData() = default;
	PackedAssetData(PackedAssetData&&) noexcept = default;
	PackedAssetData& operator=(PackedAssetData&&) noexcept = default;

	PackedAssetData(const PackedAssetData&) = delete;
	PackedAssetData& operator=(const PackedAssetData&) = delete;
};

/**
 * @brief Table-of-contents information for one entry, without any I/O.
 *
 * Returned by PackMount::find(). Everything here comes from the TOC that's
 * already in memory, so a lookup never reads, allocates, or decompresses.
 */
struct BLACKTHORN_API PackedAssetInfo {
	U64 id = 0;                       ///< xxHash64 of the canonical asset ID.
	U32 typeIndex = 0;                ///< Index of the entry's type in the pack's type table.

	/// The entry's type ID, e.g. "blackthorn.texture". Points into the mount's type
	/// table, so it is only valid while the pack stays mounted. Copy it to keep it.
	std::string_view typeID;

	U64 dataOffset = 0;               ///< Byte offset of the stored payload from the start of the pack.
	U64 compressedSize = 0;           ///< Stored (on-disk) payload size.
	U64 uncompressedSize = 0;         ///< Asset size after decompression. Equals compressedSize for None.

	PackCompression compression = PackCompression::None;
	U64 payloadHash = 0;              ///< xxHash64 of the stored payload (the BTPEntry::xxhash field).
};

/**
 * @class PackMount
 * @brief Represents one mounted .btp pack file.
 *
 * On mount(), the file header is validated, the compressed TOC block is read
 * and decompressed, and the resulting BTPEntry array is indexed into an
 * unordered_map keyed by assetID for O(1) lookup. The TOC lives in RAM for
 * the lifetime of the mount. Individual asset data blobs are NOT loaded into
 * memory until read() is called for a specific asset. Assets are read, hash-
 * verified, and decompressed on demand.
 *
 * In debug builds, the symbol table (if present) is also loaded, mapping
 * each U64 assetID back to its original string ID and source path for
 * logging.
 *
 * If present, the pack's metadata block (see PackMetadata) is also loaded
 * at mount time in all build configurations. Unlike the symbol table,
 * it's meant to be readable by game code (e.g. to show a mod its name,
 * author, and version in a mod browser UI), not just for debug logging.
 *
 * @note read() opens the file, seeks, reads, and closes per call. This is
 * intentional: pack files are typically on an SSD, asset loads are already
 * async (JobSystem), and avoiding a persistent file handle sidesteps
 * platform-specific sharing / locking issues entirely.
 */
class BLACKTHORN_API PackMount {
public:
	PackMount() = default;
	~PackMount() = default;

	PackMount(PackMount&&) noexcept = default;
	PackMount& operator=(PackMount&&) noexcept = default;

	PackMount(const PackMount&) = delete;
	PackMount& operator=(const PackMount&) = delete;

	/**
	 * @brief Opens and validates a .btp file, loading its TOC into memory.
	 *
	 * @param path     Absolute or relative path to the .btp file.
	 * @param priority Mount priority. Higher values win over lower values
	 *                 when the resolver searches the stack. Callers normally
	 *                 pass the mount index so last-mounted has the highest value.
	 * @return true on success; false if the file cannot be opened, the magic
	 *         or version is wrong, the TOC decompression fails, or the type
	 *         table is missing or malformed.
	 */
	bool mount(const std::filesystem::path& path, U32 priority);

	/**
	 * @brief Returns true if this mount contains an entry for the given hashed ID.
	 *
	 * @param assetID xxHash64 of the asset string ID.
	 */
	bool has(U64 assetID) const;

	/**
	 * @brief Reads, integrity-checks, and decompresses the asset blob for assetID.
	 *
	 * Opens the backing .btp file, seeks to the blob offset recorded in the TOC,
	 * reads compressedSize bytes, verifies the xxHash64, decompresses with zstd
	 * into a pre-allocated buffer of uncompressedSize bytes, then closes the file.
	 *
	 * @param assetID xxHash64 of the asset string ID.
	 * @return PackedAssetData on success; std::nullopt if the asset is not found,
	 *         the hash check fails, or decompression fails.
	 */
	std::optional<PackedAssetData> read(U64 assetID) const;

	/**
	 * @brief Looks up an entry's TOC information. Does no I/O or allocation of asset data.
	 *
	 * @param assetID xxHash64 of the canonical asset ID.
	 * @return The entry's info, or std::nullopt if the pack doesn't contain it.
	 */
	std::optional<PackedAssetInfo> find(U64 assetID) const;

	/**
	 * @brief Opens an incremental stream over an uncompressed entry.
	 *
	 * Only PackCompression::None entries can be streamed. Compressed entries,
	 * missing entries, and truncated packs all return nullptr. Callers that need
	 * to know which, check find() first.
	 *
	 * @param assetID xxHash64 of the canonical asset ID.
	 */
	std::unique_ptr<IO::InputStream> open(U64 assetID) const;

#ifdef BLACKTHORN_DEBUG
	/**
	 * @brief Original string ID for an entry, or empty if there's no symbol table.
	 *
	 * Debug builds only, like the symbol table itself. Returns an empty view in
	 * release builds.
	 */
	std::string_view nameOf(U64 assetID) const;

	/// Source path recorded by the packer, or empty if unavailable. Debug builds only.
	std::string_view sourceOf(U64 assetID) const;
#endif

	/// Path to the .btp file backing this mount.
	const std::filesystem::path& path() const { return packPath; }

	/// Priority value assigned at mount time (higher = wins conflicts).
	U32 priority() const { return packPriority; }

	/// Number of entries in the TOC.
	size_t entryCount() const { return contentMap.size(); }

	/// Returns true if mount() has been called successfully.
	bool isMounted() const { return mounted; }

	/**
	 * @brief Returns this pack's metadata (name, author, version, etc.).
	 *
	 * Empty (PackMetadata::empty() == true) if the pack was built without a
	 * metadata block, or if mount() hasn't been called successfully yet.
	 */
	const PackMetadata& getMetadata() const { return metadata; }

	/**
	 * @brief The pack's type table: the type IDs its entries refer to, in table order.
	 *
	 * Includes IDs this build may have no loader for, such as custom types from
	 * a mod or engine types from a newer version. Empty if mount() hasn't
	 * succeeded yet or the pack has no entries.
	 */
	const std::vector<std::string>& typeIDs() const { return typeTable; }

private:
	// AssetResolver re-assigns priorities after an unmount to keep the
	// last-mounted-wins invariant intact. Granting friend access avoids
	// exposing a public setter that callers should never call directly.
	friend class AssetResolver;

	/**
	 * @brief Reads and decompresses the TOC block from the already-open file.
	 *
	 * @param file   Open FILE* positioned anywhere (will seek internally).
	 * @param header Validated BTPHeader read from offset 0.
	 * @return true on success.
	 */
	bool loadTOC(std::FILE* file, const BTPHeader& header);

	/**
	 * @brief Reads and validates the type table, and checks every TOC entry against it.
	 *
	 * Must run after loadTOC(). Rejects a table that is missing while the pack has
	 * entries, is malformed (see parsePackTypeTable()), is implausibly large for the
	 * entry count, or is referenced out of range by an entry. The reserved
	 * "blackthorn." namespace is deliberately not checked: a pack made by a newer
	 * engine may hold types this build doesn't know, and should still mount.
	 *
	 * @param file   Open FILE* positioned anywhere (will seek internally).
	 * @param header Validated BTPHeader read from offset 0.
	 * @return true on success.
	 */
	bool loadTypeTable(std::FILE* file, const BTPHeader& header);

	/**
	 * @brief Reads and parses the pack metadata block if present.
	 *
	 * Populates @c metadata. No-op (leaving @c metadata default-constructed,
	 * i.e. empty) if @p metadataBytes is empty or isn't valid JSON. A corrupt
	 * metadata block is treated as "absent" rather than a mount failure.
	 *
	 * @param metadataBytes Exactly the bytes of the metadata block as
	 *                      embedded (see readMetadataBytes()).
	 */
	void loadMetadata(const std::string& metadataBytes);

	/**
	 * @brief Reads the metadata block's raw bytes exactly as embedded.
	 *
	 * These are the bytes the pack digest is computed over, so this must
	 * return the same bytes the packer wrote - not a re-serialization of
	 * the parsed PackMetadata, which could disagree in edge cases.
	 *
	 * @return The bytes, or an empty string if there is no metadata block or
	 *         it could not be read (logged as a warning; treated as "absent"
	 *         for both parsing and the digest, same as an absent block).
	 */
	std::string readMetadataBytes(std::FILE* file, const BTPHeader& header);

#ifdef BLACKTHORN_DEBUG
	/**
	 * @brief Reads the debug symbol table if present.
	 *
	 * Populates sources. No-op if symbolTableOff is 0.
	 *
	 * @param file   Open FILE* positioned anywhere (will seek internally).
	 * @param header Validated BTPHeader read from offset 0.
	 */
	void loadSymbolTable(std::FILE* file, const BTPHeader& header);
#endif

	std::filesystem::path packPath;
	U32 packPriority = 0;
	bool mounted  = false;

	/// TOC indexed by assetID (xxHash64) for O(1) lookup.
	std::unordered_map<U64, BTPEntry> contentMap;

	/// The pack's type table. typeTable[entry.assetTypeIndex] is that entry's type ID.
	/// Validated at mount time, so every entry's index is in range.
	std::vector<std::string> typeTable;

	/// This pack's metadata (name, author, version, etc.), if it has any.
	PackMetadata metadata;

#ifdef BLACKTHORN_DEBUG
	/// assetID → source path recorded by the packer (e.g. "assets/textures/player.png").
	std::unordered_map<U64, std::string> sources;
#endif
};

} // namespace Blackthorn::Assets
