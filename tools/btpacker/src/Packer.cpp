#include "Packer.hpp"
#include "AssetNormalize.hpp"
#include "TypeMapping.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>
#include <zstd.h>

#define XXH_INLINE_ALL
#include <xxhash.h>

#include "Blackthorn/Assets/PackExclusions.hpp"
#include "Blackthorn/Assets/PackFormat.hpp"
#include "Blackthorn/Assets/PackMetadataJson.hpp"
#include "Blackthorn/Assets/PackTypeTable.hpp"

#include "FileIO.hpp"

using namespace Blackthorn::Assets;

namespace BTPacker {

namespace {

/**
 * @brief Reads the entire contents of a file into a vector.
 * @return true on success; false if the file cannot be opened or read.
 */
bool readFile(const std::filesystem::path& path, std::vector<uint8_t>& out) {
	std::FILE* f = std::fopen(path.string().c_str(), "rb");
	if (!f) {
		std::cerr << "btpacker: error: cannot open source file '" << path.string() << "'\n";
		return false;
	}

	if (!Blackthorn::File::seekTo(f, 0, SEEK_END)) {
		std::fclose(f);
		return false;
	}

	const int64_t size = Blackthorn::File::fileTell(f);

	if (!Blackthorn::File::seekTo(f, 0, SEEK_SET)) {
		std::fclose(f);
		return false;
	}

	if (size < 0) {
		std::fclose(f);
		std::cerr << "btpacker: error: cannot determine size of '" << path.string() << "'\n";
		return false;
	}

	out.resize(static_cast<size_t>(size));
	const bool ok = Blackthorn::File::readExact(f, out.data(), out.size());
	std::fclose(f);

	if (!ok) {
		std::cerr << "btpacker: error: short read from '" << path.string() << "'\n";
		return false;
	}

	return true;
}

/**
 * @brief Compresses @p src with zstd at @p level into @p out.
 * @return true on success.
 */
bool compressZstd(
	const std::vector<uint8_t>& src,
	std::vector<uint8_t>& out,
	int level
) {
	const size_t bound = ZSTD_compressBound(src.size());
	out.resize(bound);

	const size_t result = ZSTD_compress(
		out.data(), bound,
		src.data(), src.size(),
		level
	);

	if (ZSTD_isError(result)) {
		std::cerr << "btpacker: zstd compress error: " << ZSTD_getErrorName(result) << "\n";
		return false;
	}

	out.resize(result);
	return true;
}

/**
 * @brief Decompresses one zstd blob into a vector sized to @p uncompressedSize.
 * @return true on success.
 */
bool decompressZstd(
	const std::vector<uint8_t>& src,
	std::vector<uint8_t>& out,
	uint64_t uncompressedSize
) {
	out.resize(static_cast<size_t>(uncompressedSize));
	const size_t result = ZSTD_decompress(
		out.data(), out.size(),
		src.data(), src.size()
	);

	if (ZSTD_isError(result)) {
		std::cerr << "btpacker: zstd decompress error: " << ZSTD_getErrorName(result) << "\n";
		return false;
	}

	return true;
}

/**
 * @brief Validates a manifest's type IDs and asset paths before anything is written.
 *
 * Reports every problem found, not just the first:
 *  - every type ID, in "types" and on assets, passes validateTypeID(), which
 *    reserves the "blackthorn." namespace for built-in types;
 *  - "types" does not redefine a built-in type's packing policy;
 *  - no asset has a forbidden extension (.btp, .key, .pub). A hand-written
 *    manifest bypasses generate-manifest's own exclusions, so they are
 *    enforced here as well.
 *
 * Also warns, once per type ID, about IDs that have no namespace.
 *
 * @return true if the manifest may be packed.
 */
bool validateManifest(const PackManifest& manifest) {
	bool valid = true;
	std::set<std::string> usedTypes;

	for (const auto& declared : manifest.types) {
		const std::string& id = declared.first;

		if (!reportInvalidTypeID(id, "manifest, 'types' section")) {
			valid = false;
			continue;
		}

		if (isBuiltinTypeID(id)) {
			std::cerr << "btpacker: error: manifest: '" << id
					  << "' is a built-in type; its packing policy cannot be changed\n";
			valid = false;
			continue;
		}

		usedTypes.insert(id);
	}

	for (const ManifestAsset& asset : manifest.assets) {
		const std::string assetPath = asset.sourcePath.generic_string();

		if (reportInvalidTypeID(asset.typeStr, "manifest, asset '" + assetPath + "'"))
			usedTypes.insert(asset.typeStr);
		else
			valid = false;

		if (classifyExclusion(asset.sourcePath) == ExclusionKind::Forbidden) {
			std::cerr << "btpacker: error: asset '" << assetPath
					  << "' cannot be packed: .btp, .key and .pub files are never packed\n";
			valid = false;
		}
	}

	for (const std::string& id : usedTypes)
		warnIfNotNamespaced(id);

	return valid;
}

const char* compressionName(PackCompression c) {
	switch (c) {
		case PackCompression::Zstd:
			return "zstd";
		case PackCompression::None:
			return "none";
		default:
			return "?";
	}
}

/**
 * @brief Reads and validates the BTPHeader from the beginning of @p f.
 * @return true on success; emits errors to stderr on failure.
 */
bool readHeader(std::FILE* f, BTPHeader& header, const std::string& filePath) {
	if (!Blackthorn::File::seekTo(f, 0)) {
		std::cerr << "btpacker: error: seek failed in '" << filePath << "'\n";
		return false;
	}

	if (!Blackthorn::File::readExact(f, &header, sizeof(BTPHeader))) {
		std::cerr << "btpacker: error: cannot read header from '" << filePath << "'\n";
		return false;
	}

	if (header.magic != BTP_MAGIC) {
		std::cerr << "btpacker: error: '" << filePath << "' is not a .btp file (bad magic)\n";
		return false;
	}

	if (header.version != BTP_VERSION) {
		std::cerr << "btpacker: error: '" << filePath
				  << "' uses version " << header.version
				  << " (expected " << BTP_VERSION << ")\n";

		return false;
	}

	return true;
}

/**
 * @brief Reads and decompresses the TOC from an already-open, validated pack file.
 * @return true on success.
 */
bool readTOC(
	std::FILE* f,
	const BTPHeader& header,
	const std::string& filePath,
	std::vector<BTPEntry>& entries
) {
	if (!Blackthorn::File::seekTo(f, header.tocOffset)) {
		std::cerr << "btpacker: error: seek to TOC failed in '" << filePath << "'\n";
		return false;
	}

	std::vector<uint8_t> compressedTOC(static_cast<size_t>(header.tocCompSize));
	if (!Blackthorn::File::readExact(f, compressedTOC.data(), compressedTOC.size())) {
		std::cerr << "btpacker: error: cannot read TOC from '" << filePath << "'\n";
		return false;
	}

	std::vector<uint8_t> rawTOC;
	if (!decompressZstd(compressedTOC, rawTOC, header.tocUncompSize))
		return false;

	if (rawTOC.size() % sizeof(BTPEntry) != 0) {
		std::cerr << "btpacker: error: decompressed TOC size is not a multiple of BTPEntry\n";
		return false;
	}

	const size_t count = rawTOC.size() / sizeof(BTPEntry);
	entries.resize(count);
	std::memcpy(entries.data(), rawTOC.data(), rawTOC.size());
	return true;
}

/**
 * @brief Reads and validates the type table, and checks every entry's type index against it.
 *
 * A pack with entries must have a type table. @p typeIDs receives the IDs in table order,
 * so typeIDs[entry.assetTypeIndex] is safe to use after this returns true.
 *
 * @return true on success; emits errors to stderr on failure.
 */
bool readTypeTable(
	std::FILE* f,
	const BTPHeader& header,
	const std::string& filePath,
	const std::vector<BTPEntry>& entries,
	std::vector<std::string>& typeIDs
) {
	typeIDs.clear();

	if (header.typeTableOff == 0 || header.typeTableSize == 0) {
		if (!entries.empty()) {
			std::cerr << "btpacker: error: '" << filePath << "' has entries but no type table\n";
			return false;
		}

		return true;
	}

	if (!Blackthorn::File::seekTo(f, header.typeTableOff)) {
		std::cerr << "btpacker: error: seek to type table failed in '" << filePath << "'\n";
		return false;
	}

	std::vector<uint8_t> block(static_cast<size_t>(header.typeTableSize));
	if (!Blackthorn::File::readExact(f, block.data(), block.size())) {
		std::cerr << "btpacker: error: cannot read type table from '" << filePath << "'\n";
		return false;
	}

	std::string problem;
	if (!parsePackTypeTable(block.data(), block.size(), typeIDs, problem)) {
		std::cerr << "btpacker: error: '" << filePath << "': " << problem << "\n";
		return false;
	}

	for (const BTPEntry& entry : entries) {
		if (entry.assetTypeIndex >= typeIDs.size()) {
			std::cerr << "btpacker: error: '" << filePath << "': entry 0x" << std::hex << entry.assetID
					  << std::dec << " has type index " << entry.assetTypeIndex
					  << " but the type table has " << typeIDs.size() << " entries\n";
			return false;
		}
	}

	return true;
}

/**
 * @brief Reads the symbol table from an open file into two maps.
 *
 * Populates @p symbols (assetID → string ID) and @p sources (assetID → relative source path).
 * No-op if header.symbolTableOff is 0.
 */
void readSymbolTable(
	std::FILE* f,
	const BTPHeader& header,
	std::unordered_map<uint64_t, std::string>& sources
) {
	if (header.symbolTableOff == 0 || header.symbolTableSize == 0)
		return;

	if (!Blackthorn::File::seekTo(f, header.symbolTableOff))
		return;

	std::vector<uint8_t> block(static_cast<size_t>(header.symbolTableSize));
	if (!Blackthorn::File::readExact(f, block.data(), block.size()))
		return;

	const uint8_t* cursor = block.data();
	const uint8_t* end = block.data() + block.size();

	while (cursor < end) {
		if (cursor + sizeof(uint64_t) > end)
			break;

		uint64_t assetID = 0;
		std::memcpy(&assetID, cursor, sizeof(uint64_t));
		cursor += sizeof(uint64_t);

		const uint8_t* pathStart = cursor;
		while (cursor < end && *cursor != '\0')
			++cursor;

		std::string srcPath(reinterpret_cast<const char*>(pathStart),
							static_cast<size_t>(cursor - pathStart));

		if (cursor < end)
			++cursor;

		sources[assetID] = std::move(srcPath);
	}
}

/**
 * @brief Appends one entry to the in-memory symbol table byte buffer.
 *
 * Binary layout per entry:
 *   uint64_t  assetID
 *   char      assetPath[]     (null-terminated canonical ID, e.g. "assets/textures/player.png")
 *
 * The reader in readSymbolTable() expects exactly this layout.
 *
 * @param buf         Buffer to append to.
 * @param assetID     xxHash64 of the canonical ID.
 * @param path        The canonical ID. Same string the engine passes to load().
 */
void appendSymbolEntry(
	std::vector<uint8_t>& buf,
	uint64_t assetID,
	const std::string& path
) {
	// -- assetID (8 bytes) --
	const size_t idStart = buf.size();
	buf.resize(idStart + sizeof(uint64_t));
	std::memcpy(buf.data() + idStart, &assetID, sizeof(uint64_t));

	// -- relative source path (null-terminated) --
	const size_t pathStart = buf.size();
	buf.resize(pathStart + path.size() + 1);
	std::memcpy(buf.data() + pathStart, path.data(), path.size());
	buf[pathStart + path.size()] = '\0';
}

std::optional<PackMetadata> loadPackMetadata(
	const std::filesystem::path& metadataPath,
	std::ostream& log
) {
	if (metadataPath.empty())
		return std::nullopt;

	std::ifstream file(metadataPath, std::ios::in);
	if (!file.is_open()) {
		std::cerr << "btpacker: warning: cannot open '" << metadataPath.string() << "', skipping pack metadata\n";
		return std::nullopt;
	}

	std::ostringstream ss;
	ss << file.rdbuf();

	const nlohmann::json json = nlohmann::json::parse(ss.str(), nullptr, false);

	if (json.is_discarded() || !json.is_object()) {
		std::cerr << "btpacker: warning: '" << metadataPath.string() << "' is not valid JSON, skipping pack metadata\n";
		return std::nullopt;
	}

	PackMetadata metadata = parsePackMetadata(json, [&metadataPath](const std::string& warning) {
		std::cerr << "btpacker: warning: '" << metadataPath.string() << "': " << warning << "\n";
	});

	if (metadata.empty()) {
		std::cerr << "btpacker: warning: '" << metadataPath.string() << "' has no usable fields, skipping pack metadata\n";
		return std::nullopt;
	}

	log << "  metadata   " << metadataPath.string() << "\n\n";
	return metadata;
}

/**
 * @brief Reads and parses the pack metadata block from an open file.
 * No-op (returns std::nullopt) if header.metadataOff is 0, the block can't
 * be read, or it isn't valid JSON. Readers should treat a corrupt
 * metadata block as "absent", not as a reason to fail the whole operation.
 */
std::optional<PackMetadata> readPackMetadata(std::FILE* f, const BTPHeader& header) {
	if (header.metadataOff == 0 || header.metadataSize == 0)
		return std::nullopt;

	if (!Blackthorn::File::seekTo(f, header.metadataOff))
		return std::nullopt;

	std::string text(static_cast<size_t>(header.metadataSize), '\0');
	if (!Blackthorn::File::readExact(f, text.data(), text.size()))
		return std::nullopt;

	const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
	if (json.is_discarded() || !json.is_object())
		return std::nullopt;

	return parsePackMetadata(json);
}

/**
 * @brief Reads the metadata block exactly as embedded; these are the bytes
 * the pack digest covers.
 *
 * @return The bytes (empty if the pack has no metadata block), or
 *         std::nullopt if a block is declared but cannot be read.
 */
std::optional<std::string> readMetadataBytes(std::FILE* f, const BTPHeader& header) {
	if (header.metadataOff == 0 || header.metadataSize == 0)
		return std::string();

	if (!Blackthorn::File::seekTo(f, header.metadataOff))
		return std::nullopt;

	std::string text(static_cast<size_t>(header.metadataSize), '\0');
	if (!Blackthorn::File::readExact(f, text.data(), text.size()))
		return std::nullopt;

	return text;
}

} // anonymous namespace

bool Packer::pack(const PackManifest& manifest, const PackOptions& opts, std::ostream& log) {
	if (!validateManifest(manifest))
		return false;

	const std::optional<PackMetadata> packMetadata = manifest.metadataPath.empty()
		? std::nullopt
		: loadPackMetadata(opts.input / manifest.metadataPath, log);
	const auto outDir = opts.output.parent_path();

	if (!outDir.empty() && !std::filesystem::exists(outDir)) {
		std::error_code ec;
		std::filesystem::create_directories(outDir, ec);

		if (ec) {
			std::cerr << "btpacker: error: cannot create output directory '"
					  << outDir.string() << "': " << ec.message() << "\n";

			return false;
		}
	}

	const std::string outPathStr = opts.output.string();
	std::FILE* out = std::fopen(outPathStr.c_str(), "wb");

	if (!out) {
		std::cerr << "btpacker: error: cannot create output file '" << outPathStr << "'\n";
		return false;
	}

	BTPHeader header{};
	if (!Blackthorn::File::writeExact(out, &header, sizeof(BTPHeader))) {
		std::cerr << "btpacker: error: cannot write header placeholder\n";
		std::fclose(out);
		std::filesystem::remove(opts.output);
		return false;
	}

	std::vector<BTPEntry> toc;
	toc.reserve(manifest.assets.size());

	std::vector<uint8_t> symbolTableBytes;
	PackTypeTableBuilder typeTable;

	uint64_t totalSourceBytes = 0;
	uint64_t totalCompressedBytes = 0;

	std::unordered_map<uint64_t, std::string> seenIDs;

	for (const ManifestAsset& asset : manifest.assets) {
		const auto normalized = Blackthorn::normalizeAssetPath(asset.sourcePath.generic_string());
		if (!normalized) {
			std::cerr << "btpacker: error: invalid asset path '" << asset.sourcePath.generic_string() << "'\n";
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}

		const std::string forHash = manifest.virtualRoot + "/" + *normalized;

		const uint64_t assetID = XXH64(forHash.data(), forHash.size(), 0);

		if (auto [it, inserted] = seenIDs.emplace(assetID, *normalized); !inserted) {
			std::cerr << "btpacker: error: '" << *normalized << "' collides with '"
					  << it->second << "' (hash 0x" << std::hex << assetID << std::dec << ")\n";
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}

		const std::filesystem::path assetSource = opts.input / *normalized;

		std::vector<uint8_t> raw;
		if (!readFile(assetSource, raw)) {
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}

		// Types whose policy says compress = false are stored uncompressed so that
		// PackMount::open() can stream them by offset. Audio is one: OGG, MP3, and
		// FLAC are already compressed, so zstd would save little there.
		const AssetTypeInfo typeInfo = manifest.typeInfo(asset.typeStr);
		const bool storeRaw = !typeInfo.compress;

		std::vector<uint8_t> compressed;
		if (storeRaw) {
			compressed = raw;
		} else if (!compressZstd(raw, compressed, manifest.compressionLevel)) {
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}

		const uint64_t blobHash = XXH64(compressed.data(), compressed.size(), 0);

		const int64_t dataOffset = Blackthorn::File::fileTell(out);
		if (dataOffset < 0) {
			std::cerr << "btpacker: error: ftell failed while writing '" << assetSource << "'\n";
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}

		if (!Blackthorn::File::writeExact(out, compressed.data(), compressed.size())) {
			std::cerr << "btpacker: error: write failed for asset '" << assetSource << "'\n";
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}

		BTPEntry entry{};
		entry.assetID = assetID;
		entry.dataOffset = static_cast<uint64_t>(dataOffset);
		entry.compressedSize = static_cast<uint64_t>(compressed.size());
		entry.uncompressedSize = static_cast<uint64_t>(raw.size());
		entry.xxhash = blobHash;
		entry.assetTypeIndex = typeTable.intern(asset.typeStr);
		entry.compression = storeRaw ? PackCompression::None : PackCompression::Zstd;
		toc.push_back(entry);

		if (manifest.writeSymbolTable) {
			appendSymbolEntry(
				symbolTableBytes,
				assetID,
				forHash
			);
		}

		const float ratio = raw.empty() ? 0.0f
			: (1.0f - static_cast<float>(compressed.size())
				/ static_cast<float>(raw.size())) * 100.0f;

		log << "  packed  " << *normalized
			<< "  [" << asset.typeStr << "]"
			<< "  " << raw.size() << " B  ->  " << compressed.size() << " B"
			<< "  (" << std::fixed << std::setprecision(1) << ratio << "% smaller)\n";

		totalSourceBytes += raw.size();
		totalCompressedBytes += compressed.size();
	}

	// All assets are known, so the type table can be put into canonical (sorted)
	// order. Entries hold provisional indices until they are remapped here.
	const std::vector<uint32_t> typeRemap = typeTable.finalize();
	for (BTPEntry& tocEntry : toc)
		tocEntry.assetTypeIndex = typeRemap[tocEntry.assetTypeIndex];

	const auto tocOffset = static_cast<uint64_t>(Blackthorn::File::fileTell(out));

	const size_t tocRawSize = toc.size() * sizeof(BTPEntry);
	std::vector<uint8_t> tocRaw(tocRawSize);
	std::memcpy(tocRaw.data(), toc.data(), tocRawSize);

	std::vector<uint8_t> tocCompressed;
	if (!compressZstd(tocRaw, tocCompressed, manifest.compressionLevel)) {
		std::fclose(out);
		std::filesystem::remove(opts.output);
		return false;
	}

	if (!Blackthorn::File::writeExact(out, tocCompressed.data(), tocCompressed.size())) {
		std::cerr << "btpacker: error: write failed for TOC\n";
		std::fclose(out);
		std::filesystem::remove(opts.output);
		return false;
	}

	uint64_t typeTableOff = 0;
	uint64_t typeTableSize = 0;

	if (!typeTable.empty()) {
		const std::vector<uint8_t> typeTableBytes = typeTable.serialize();

		typeTableOff = static_cast<uint64_t>(Blackthorn::File::fileTell(out));
		typeTableSize = static_cast<uint64_t>(typeTableBytes.size());

		if (!Blackthorn::File::writeExact(out, typeTableBytes.data(), typeTableBytes.size())) {
			std::cerr << "btpacker: error: write failed for type table\n";
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}
	}

	uint64_t symbolTableOff = 0;
	uint64_t symbolTableSize = 0;

	if (manifest.writeSymbolTable && !symbolTableBytes.empty()) {
		symbolTableOff = static_cast<uint64_t>(Blackthorn::File::fileTell(out));
		symbolTableSize = static_cast<uint64_t>(symbolTableBytes.size());

		if (!Blackthorn::File::writeExact(out, symbolTableBytes.data(), symbolTableBytes.size())) {
			std::cerr << "btpacker: error: write failed for symbol table\n";
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}
	}

	std::string metaText;
	uint64_t metadataOff = 0;
	uint64_t metadataSize = 0;

	if (packMetadata) {
		metaText = serializePackMetadata(*packMetadata);

		metadataOff = static_cast<uint64_t>(Blackthorn::File::fileTell(out));
		metadataSize = static_cast<uint64_t>(metaText.size());

		if (!Blackthorn::File::writeExact(out, metaText.data(), metaText.size())) {
			std::cerr << "btpacker: error: write failed for pack metadata\n";
			std::fclose(out);
			std::filesystem::remove(opts.output);
			return false;
		}
	}

	header.magic = BTP_MAGIC;
	header.version = BTP_VERSION;
	header.flags = 0;
	header.entryCount = static_cast<uint32_t>(toc.size());
	header.tocOffset = tocOffset;
	header.tocCompSize = static_cast<uint64_t>(tocCompressed.size());
	header.tocUncompSize = static_cast<uint64_t>(tocRawSize);
	header.symbolTableOff = symbolTableOff;
	header.symbolTableSize = symbolTableSize;
	header.metadataOff = metadataOff;
	header.metadataSize = metadataSize;
	header.typeTableOff = typeTableOff;
	header.typeTableSize = typeTableSize;

	if (!Blackthorn::File::seekTo(out, 0) || !Blackthorn::File::writeExact(out, &header, sizeof(BTPHeader))) {
		std::cerr << "btpacker: error: failed to patch header\n";
		std::fclose(out);
		std::filesystem::remove(opts.output);
		return false;
	}

	std::fclose(out);

	const float overallRatio = (totalSourceBytes == 0) ? 0.0f
		: (1.0f - static_cast<float>(totalCompressedBytes)
			/ static_cast<float>(totalSourceBytes)) * 100.0f;

	const auto fileSize = std::filesystem::file_size(opts.output);

	log << "\n"
		<< "  output:       " << outPathStr << "\n"
		<< "  assets:       " << toc.size() << "\n"
		<< "  types:        " << typeTable.size() << "\n"
		<< "  source size:  " << totalSourceBytes << " B\n"
		<< "  pack size:    " << fileSize << " B\n"
		<< "  reduction:    " << std::fixed << std::setprecision(1)
		<< overallRatio << "%\n"
		<< "  symbol table: " << (manifest.writeSymbolTable ? "yes" : "no")     << "\n"
		<< "  metadata:     " << (packMetadata ? "yes" : "no")                 << "\n";

	return true;
}

bool Packer::verify(const std::filesystem::path& btpPath, std::ostream& log) {
	const std::string pathStr = btpPath.string();
	std::FILE* f = std::fopen(pathStr.c_str(), "rb");
	if (!f) {
		std::cerr << "btpacker: error: cannot open '" << pathStr << "'\n";
		return false;
	}

	BTPHeader header{};
	if (!readHeader(f, header, pathStr)) {
		std::fclose(f);
		return false;
	}

	std::vector<BTPEntry> entries;
	if (!readTOC(f, header, pathStr, entries)) {
		std::fclose(f);
		return false;
	}

	std::unordered_map<uint64_t, std::string> sources;
	readSymbolTable(f, header, sources);

	std::vector<std::string> typeIDs;
	if (!readTypeTable(f, header, pathStr, entries, typeIDs)) {
		std::fclose(f);
		return false;
	}

	log << "verifying '" << pathStr << "' (" << entries.size() << " entries)...\n";

	int passed = 0;
	int failed = 0;

	for (const BTPEntry& entry : entries) {
		if (!Blackthorn::File::seekTo(f, entry.dataOffset)) {
			std::cerr << "  FAIL  0x" << std::hex << entry.assetID
					  << "; seek error\n" << std::dec;
			++failed;
			continue;
		}

		std::vector<uint8_t> compressed(static_cast<size_t>(entry.compressedSize));
		if (!Blackthorn::File::readExact(f, compressed.data(), compressed.size())) {
			std::cerr << "  FAIL  0x" << std::hex << entry.assetID
					  << "; read error\n" << std::dec;

			++failed;
			continue;
		}

		const uint64_t actualHash = XXH64(compressed.data(), compressed.size(), 0);
		if (actualHash != entry.xxhash) {
			std::cerr << "  FAIL  ";
			auto it = sources.find(entry.assetID);

			if (it != sources.end()) {
				std::cerr << it->second;
			} else {
				std::cerr << "0x" << std::hex << entry.assetID << std::dec;
			}

			std::cerr << "; hash mismatch (expected 0x" << std::hex
					  << entry.xxhash << ", got 0x" << actualHash << ")\n" << std::dec;

			++failed;
			continue;
		}

		if (entry.compression == PackCompression::Zstd) {
			std::vector<uint8_t> raw;
			if (!decompressZstd(compressed, raw, entry.uncompressedSize)) {
				std::cerr << "  FAIL  0x" << std::hex << entry.assetID
						  << "; decompression error\n" << std::dec;

				++failed;
				continue;
			}
		}

		auto it = sources.find(entry.assetID);
		const std::string label = (it != sources.end())
			? it->second
			: [&]{ std::ostringstream ss; ss << "0x" << std::hex << entry.assetID; return ss.str(); }();

		log << "  ok    " << label << "\n";
		++passed;
	}

	bool integrityOk = true;

	const std::optional<std::string> metadataBytes = readMetadataBytes(f, header);
	if (!metadataBytes) {
		std::cerr << "  FAIL  pack metadata block cannot be read\n";
		integrityOk = false;
	}

	std::fclose(f);

	log << "\n  passed: " << passed << " / " << (passed + failed) << "\n";

	return failed == 0 && integrityOk;
}

bool Packer::list(const std::filesystem::path& btpPath, std::ostream& log) {
	const std::string pathStr = btpPath.string();
	std::FILE* f = std::fopen(pathStr.c_str(), "rb");
	if (!f) {
		std::cerr << "btpacker: error: cannot open '" << pathStr << "'\n";
		return false;
	}

	BTPHeader header{};
	if (!readHeader(f, header, pathStr)) {
		std::fclose(f);
		return false;
	}

	std::vector<BTPEntry> entries;
	if (!readTOC(f, header, pathStr, entries)) {
		std::fclose(f);
		return false;
	}

	std::unordered_map<uint64_t, std::string> sources;
	readSymbolTable(f, header, sources);

	std::vector<std::string> typeIDs;
	if (!readTypeTable(f, header, pathStr, entries, typeIDs)) {
		std::fclose(f);
		return false;
	}

	const std::optional<PackMetadata> packMetadata = readPackMetadata(f, header);
	const std::optional<std::string> metadataBytes = readMetadataBytes(f, header);

	std::fclose(f);

	const auto fileSize = std::filesystem::file_size(btpPath);

	log << "pack: " << pathStr << "\n"
		<< "  version:      " << header.version << "\n"
		<< "  entries:      " << header.entryCount << "\n"
		<< "  types:        " << typeIDs.size() << "\n"
		<< "  file size:    " << fileSize << " B\n"
		<< "  symbol table: " << (header.symbolTableOff != 0 ? "yes" : "no") << "\n"
		<< "\n";

	if (packMetadata) {
		log << "  metadata:\n";

		if (!packMetadata->id.empty())
			log << "    id:                 " << packMetadata->id << "\n";

		if (!packMetadata->name.empty())
			log << "    name:               " << packMetadata->name << "\n";

		if (!packMetadata->version.empty())
			log << "    version:            " << packMetadata->version << "\n";

		if (!packMetadata->author.empty())
			log << "    author:             " << packMetadata->author << "\n";

		if (!packMetadata->shortDescription.empty())
			log << "    short description:  " << packMetadata->shortDescription << "\n";

		if (!packMetadata->longDescription.empty())
			log << "    long description:   " << packMetadata->longDescription << "\n";

		if (!packMetadata->dependencies.empty()) {
			log << "    dependencies:       ";

			for (size_t i = 0; i < packMetadata->dependencies.size(); ++i) {
				const PackDependency& dep = packMetadata->dependencies[i];
				log << (i ? ", " : "") << dep.id;

				if (!dep.versionRange.empty())
					log << " " << dep.versionRange;
			}

			log << "\n";
		}

		const auto printIDs = [&log](const char* label, const std::vector<std::string>& ids) {
			if (ids.empty())
				return;

			log << "    " << label;
			for (size_t i = 0; i < ids.size(); ++i)
				log << (i ? ", " : "") << ids[i];

			log << "\n";
		};

		printIDs("load before:        ", packMetadata->loadBefore);
		printIDs("load after:         ", packMetadata->loadAfter);
		printIDs("conflicts:          ", packMetadata->conflicts);
	} else {
		log << "  metadata:     no\n";
	}

	log << "\n";

	size_t typeWidth = 8;
	for (const std::string& typeID : typeIDs)
		typeWidth = std::max(typeWidth, typeID.size() + 2);

	log << std::left
		<< std::setw(20) << "asset ID (hex)"
		<< std::setw(static_cast<int>(typeWidth)) << "type"
		<< std::setw(8)  << "codec"
		<< std::setw(14) << "raw (B)"
		<< std::setw(14) << "packed (B)"
		<< "string ID / source path\n";
	log << std::string(79 + typeWidth, '-') << "\n";

	for (const BTPEntry& entry : entries) {
		std::ostringstream idHex;
		idHex << "0x" << std::hex << std::setw(16) << std::setfill('0') << entry.assetID;

		log << std::left << std::setfill(' ')
			<< std::setw(20) << idHex.str()
			<< std::setw(static_cast<int>(typeWidth)) << typeIDs[entry.assetTypeIndex]
			<< std::setw(8)  << compressionName(entry.compression)
			<< std::setw(14) << entry.uncompressedSize
			<< std::setw(14) << entry.compressedSize;

		auto srcIt = sources.find(entry.assetID);

		if (srcIt != sources.end() && !srcIt->second.empty())
			log << srcIt->second;

		log << "\n";
	}

	return true;
}

bool Packer::unpack(
	const std::filesystem::path& btpPath,
	const std::filesystem::path& destDir,
	std::ostream& log
) {
	const std::string pathStr = btpPath.string();
	std::FILE* f = std::fopen(pathStr.c_str(), "rb");
	if (!f) {
		std::cerr << "btpacker: error: cannot open '" << pathStr << "'\n";
		return false;
	}

	BTPHeader header{};
	if (!readHeader(f, header, pathStr)) {
		std::fclose(f);
		return false;
	}

	std::vector<BTPEntry> entries;
	if (!readTOC(f, header, pathStr, entries)) {
		std::fclose(f);
		return false;
	}

	std::unordered_map<uint64_t, std::string> sources;
	readSymbolTable(f, header, sources);

	std::error_code ec;
	std::filesystem::create_directories(destDir, ec);
	if (ec) {
		std::cerr << "btpacker: error: cannot create '" << destDir.string()
				  << "': " << ec.message() << "\n";
		std::fclose(f);
		return false;
	}

	log << "unpacking '" << pathStr << "' -> '" << destDir.string() << "'\n";

	bool anyFailed = false;

	for (const BTPEntry& entry : entries) {
		if (!Blackthorn::File::seekTo(f, entry.dataOffset)) {
			std::cerr << "btpacker: error: seek failed for entry 0x"
					  << std::hex << entry.assetID << std::dec << "\n";
			anyFailed = true;
			continue;
		}

		std::vector<uint8_t> compressed(static_cast<size_t>(entry.compressedSize));
		if (!Blackthorn::File::readExact(f, compressed.data(), compressed.size())) {
			std::cerr << "btpacker: error: read failed for entry 0x"
					  << std::hex << entry.assetID << std::dec << "\n";

			anyFailed = true;
			continue;
		}

		std::filesystem::path outFile;
		auto srcIt = sources.find(entry.assetID);
		const auto safeName = (srcIt != sources.end()) ? Blackthorn::normalizeAssetPath(srcIt->second) : std::nullopt;
		if (safeName) {
			outFile = destDir / *safeName;
		} else {
			std::ostringstream name;
			name << std::hex << std::setw(16) << std::setfill('0') << entry.assetID << ".bin";
			outFile = destDir / name.str();
		}

		std::filesystem::create_directories(outFile.parent_path(), ec);
		if (ec) {
			std::cerr << "btpacker: error: cannot create directory '"
					  << outFile.parent_path().string() << "'\n";

			anyFailed = true;
			continue;
		}

		std::vector<uint8_t> raw;
		if (entry.compression == PackCompression::Zstd) {
			if (!decompressZstd(compressed, raw, entry.uncompressedSize)) {
				anyFailed = true;
				continue;
			}
		} else {
			raw = std::move(compressed);
		}

		std::FILE* outF = std::fopen(outFile.string().c_str(), "wb");
		if (!outF) {
			std::cerr << "btpacker: error: cannot create '" << outFile.string() << "'\n";
			anyFailed = true;
			continue;
		}

		const bool wrote = Blackthorn::File::writeExact(outF, raw.data(), raw.size());
		std::fclose(outF);

		if (!wrote) {
			std::cerr << "btpacker: error: write failed for '" << outFile.string() << "'\n";
			anyFailed = true;
			continue;
		}

		const std::string label = (srcIt != sources.end())
			? srcIt->second
			: [&]{ std::ostringstream s; s << "0x" << std::hex << entry.assetID; return s.str(); }();

		log << "  unpacked  " << label << "  ->  " << outFile.string() << "\n";
	}

	const auto metadata = readPackMetadata(f, header);
	if (metadata) {
		std::filesystem::path outMetadata = destDir / ".metadata";
		std::ofstream st(outMetadata);

		if (st.is_open()) {
			st << serializePackMetadata(*metadata, 2);
		} else {
			std::cerr << "btpacker: error: failed to write metadata\n";
			anyFailed = true;
		}

		st.close();
	}

	std::fclose(f);
	return !anyFailed;
}

} // namespace BTPacker