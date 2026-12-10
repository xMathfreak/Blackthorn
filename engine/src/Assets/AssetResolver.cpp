#include "Blackthorn/Assets/AssetResolver.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <ranges>
#include <sstream>

#include <nlohmann/json.hpp>

#define XXH_INLINE_ALL
#include <xxhash.h>

#include "Blackthorn/Debug/Logger.hpp"
#include "FileIO.hpp"

namespace Blackthorn::Assets {

namespace {

/**
 * @brief Reads a whole stream into a fresh buffer. Fails on any short read or I/O error.
 */
std::optional<AssetBytes> readAllFrom(IO::InputStream& stream, const std::string& id, const std::string& sourcePath) {
	std::vector<U8> bytes(static_cast<size_t>(stream.size()));

	size_t total = 0;
	while (total < bytes.size()) {
		const size_t got = stream.read(std::span<U8>(bytes.data() + total, bytes.size() - total));
		if (got == 0)
			break;

		total += got;
	}

	if (!stream.ok() || total != bytes.size()) {
		BT_ERROR("AssetResolver: read failed for '{}' from '{}' ({} of {} bytes)",
			id, sourcePath, total, bytes.size());
		return std::nullopt;
	}

	AssetBytes out;
	out.bytes = std::move(bytes);
	out.id = id;
	out.sourcePath = sourcePath;
	return out;
}

/**
 * @brief Adds one extension mapping to @p map, logging the reason on failure.
 *
 * @return true if the mapping was added or already present identically.
 */
bool addMapping(ExtensionMap& map, std::string_view extension, std::string_view typeID, std::string_view origin) {
	const TypeIDError problem = validateTypeID(typeID);
	if (problem != TypeIDError::None) {
		BT_ERROR("AssetResolver: {}: cannot map '{}' to type '{}': {}",
			std::string(origin), std::string(extension), std::string(typeID), describeTypeIDError(problem));
		return false;
	}

	const ExtensionMap::AddResult result = map.add(extension, typeID, origin);

	switch (result.status) {
		case ExtensionMap::AddStatus::Added:
		case ExtensionMap::AddStatus::Duplicate:
			return true;

		case ExtensionMap::AddStatus::InvalidExtension:
			BT_ERROR("AssetResolver: {}: invalid extension '{}' (expected a single extension such as '.vox')",
				std::string(origin), std::string(extension));
			return false;

		case ExtensionMap::AddStatus::Conflict:
			BT_ERROR("AssetResolver: {}: extension mapping conflict for '{}': it is already mapped to '{}' ({}), "
				"so '{}' was rejected. Mappings cannot override existing mappings.",
				std::string(origin), result.extension, result.existing.typeID, result.existing.origin, std::string(typeID));
			return false;
	}

	return false;
}

} // namespace

void AssetResolver::setLooseRoot(const std::filesystem::path& root) {
	std::unique_lock lock(mutex);
	looseRootPath = root;
}

std::filesystem::path AssetResolver::looseRoot() const {
	std::shared_lock lock(mutex);
	return looseRootPath;
}

bool AssetResolver::mount(const std::filesystem::path& path) {
	std::unique_lock lock(mutex);

	for (const PackMount& m : mounts) {
		if (m.path() == path) {
			BT_WARN("AssetResolver: '{}' is already mounted, ignoring duplicate", path.string());
			return true;
		}
	}

	const U32 priority = static_cast<U32>(mounts.size());

	PackMount mount;
	if (!mount.mount(path, priority))
		return false;

	mounts.push_back(std::move(mount));
	return true;
}

void AssetResolver::unmount(const std::filesystem::path& path) {
	std::unique_lock lock(mutex);

	const auto it = std::ranges::find_if(mounts, [&path](const PackMount& m) {
		return m.path() == path;
	});

	if (it == mounts.end()) {
		BT_WARN("AssetResolver: unmount called for '{}' which is not mounted", path.string());
		return;
	}

	BT_LOG("AssetResolver: unmounting '{}' ({} asset(s))", path.string(), it->entryCount());
	mounts.erase(it);

	for (U32 i = 0; i < static_cast<U32>(mounts.size()); ++i)
		mounts[i].packPriority = i;
}

std::unique_ptr<IO::InputStream> AssetResolver::open(std::string_view id) const {
	const auto norm = Blackthorn::normalizeAssetPath(id);
	if (!norm) {
		BT_WARN("AssetResolver: invalid asset ID '{}'", std::string(id));
		return nullptr;
	}

#ifdef BT_PACK_MODE
	const U64 hash = XXH64(norm->data(), norm->size(), 0);

	std::shared_lock lock(mutex);

	for (auto& mount : std::views::reverse(mounts)) {
		if (!mount.find(hash))
			continue;

		// First match wins, even if it can't be streamed. A compressed entry in
		// a higher-priority pack must not fall through to a lower one.
		auto stream = mount.open(hash);
		if (!stream)
			BT_ERROR("AssetResolver: '{}' in '{}' can't be streamed (compressed entry, or truncated pack)",
				*norm, mount.path().string());

		return stream;
	}

	BT_WARN("AssetResolver: '{}' not found in any mounted pack", *norm);
	return nullptr;
#else
	const std::filesystem::path path = looseRoot() / *norm;

	auto stream = LooseAssetStream::open(path);
	if (!stream)
		BT_WARN("AssetResolver: '{}' not found at '{}'", *norm, path.generic_string());

	return stream;
#endif
}

std::optional<AssetBytes> AssetResolver::resolve(std::string_view id) const {
	const auto norm = Blackthorn::normalizeAssetPath(id);
	if (!norm) {
		BT_WARN("AssetResolver: invalid asset ID '{}'", std::string(id));
		return std::nullopt;
	}

#ifdef BT_PACK_MODE
	const U64 hash = XXH64(norm->data(), norm->size(), 0);

	std::shared_lock lock(mutex);

	for (auto& mount : std::views::reverse(mounts)) {
		const auto info = mount.find(hash);
		if (!info)
			continue;

		if (info->compression == PackCompression::Zstd) {
			// PackMount::read() decompresses and verifies the payload hash itself.
			auto packed = mount.read(hash);
			if (!packed) {
				BT_ERROR("AssetResolver: read failed for '{}' in '{}'", *norm, mount.path().string());
				return std::nullopt;
			}

			AssetBytes out{};
			out.bytes = std::move(packed->bytes);
			out.id = *norm;
			out.sourcePath = packed->sourcePath;
			out.typeID = std::move(packed->typeID);
			return out;
		}

		// Uncompressed entries are read through the stream. Streaming skips the
		// payload hash, so verify it here while we have the whole payload.
		auto stream = mount.open(hash);
		if (!stream) {
			BT_ERROR("AssetResolver: cannot open '{}' in '{}'", *norm, mount.path().string());
			return std::nullopt;
		}

		auto bytes = readAllFrom(*stream, *norm, mount.path().string());
		if (!bytes)
			return std::nullopt;

		const U64 actual = XXH64(bytes->bytes.data(), bytes->bytes.size(), 0);
		if (actual != info->payloadHash) {
			BT_ERROR("AssetResolver: payload hash mismatch for '{}' in '{}'", *norm, mount.path().string());
			return std::nullopt;
		}

		bytes->typeID = std::string(info->typeID);
		return bytes;
	}

	BT_WARN("AssetResolver: '{}' not found in any mounted pack", *norm);
	return std::nullopt;
#else
	const std::filesystem::path path = looseRoot() / *norm;

	auto stream = LooseAssetStream::open(path);
	if (!stream) {
		BT_WARN("AssetResolver: '{}' not found at '{}'", *norm, path.generic_string());
		return std::nullopt;
	}

	auto bytes = readAllFrom(*stream, *norm, path.string());
	if (bytes)
		bytes->typeID = looseTypeOf(*norm);

	return bytes;
#endif
}

std::optional<std::string> AssetResolver::resolveReference(std::string_view baseID, std::string_view ref) const {
	return Blackthorn::resolveAssetReference(baseID, ref);
}

bool AssetResolver::has(std::string_view id) const {
	const auto norm = Blackthorn::normalizeAssetPath(id);
	if (!norm)
		return false;

#ifdef BT_PACK_MODE
	const U64 hash = XXH64(norm->data(), norm->size(), 0);

	std::shared_lock lock(mutex);

	for (const auto & mount : std::views::reverse(mounts)) {
		if (mount.find(hash))
			return true;
	}

	return false;
#else
	std::error_code ec;
	return std::filesystem::is_regular_file(looseRoot() / *norm, ec);
#endif
}

std::optional<std::string> AssetResolver::typeOf(std::string_view id) const {
	const auto norm = Blackthorn::normalizeAssetPath(id);
	if (!norm) {
		BT_WARN("AssetResolver: invalid asset ID '{}'", std::string(id));
		return std::nullopt;
	}

#ifdef BT_PACK_MODE
	const U64 hash = XXH64(norm->data(), norm->size(), 0);

	std::shared_lock lock(mutex);

	for (const auto& mount : std::views::reverse(mounts)) {
		if (const auto info = mount.find(hash))
			return std::string(info->typeID);
	}

	return std::nullopt;
#else
	return looseTypeOf(*norm);
#endif
}

std::string AssetResolver::looseTypeOf(const std::string& normalizedID) const {
	const std::string extension = Detail::toLowerAscii(std::filesystem::path(normalizedID).extension().string());

	std::shared_lock lock(mutex);

	if (const ExtensionMap::Mapping* mapping = extensionMap.find(extension))
		return mapping->typeID;

	// What btpacker does with a file whose extension has no mapping, so loose and
	// packed builds agree on the type of every asset.
	return std::string(TypeID::Raw);
}

bool AssetResolver::addExtensionMapping(std::string_view extension, std::string_view typeID, std::string_view origin) {
	std::unique_lock lock(mutex);
	return addMapping(extensionMap, extension, typeID, origin);
}

bool AssetResolver::loadExtensionMappings(const std::filesystem::path& file) {
	const std::string origin = file.filename().string();

	std::ifstream stream(file, std::ios::in);
	if (!stream.is_open()) {
		BT_ERROR("AssetResolver: cannot open extension mapping file '{}'", file.string());
		return false;
	}

	std::ostringstream text;
	text << stream.rdbuf();

	// allow_exceptions = false, ignore_comments = true.
	const nlohmann::json json = nlohmann::json::parse(text.str(), nullptr, false, true);
	if (json.is_discarded() || !json.is_object()) {
		BT_ERROR("AssetResolver: '{}' is not a valid JSON object", file.string());
		return false;
	}

	// Other keys (btpacker's "types" packing policy) are not the engine's concern.
	const auto section = json.find("extensions");
	if (section == json.end())
		return true;

	if (!section->is_object()) {
		BT_ERROR("AssetResolver: {}: 'extensions' must be an object", origin);
		return false;
	}

	std::unique_lock lock(mutex);

	// Apply to a copy so a bad file changes nothing.
	ExtensionMap updated = extensionMap;

	for (const auto& [extension, target] : section->items()) {
		if (!target.is_string()) {
			BT_ERROR("AssetResolver: {}: the mapping for '{}' must be a type ID string", origin, extension);
			return false;
		}

		if (!addMapping(updated, extension, target.get<std::string>(), origin))
			return false;
	}

	extensionMap = std::move(updated);
	return true;
}

size_t AssetResolver::mountCount() const {
	std::shared_lock lock(mutex);
	return mounts.size();
}

std::optional<PackMetadata> AssetResolver::getPackMetadata(const std::filesystem::path& path) const {
	std::shared_lock lock(mutex);

	const auto it = std::ranges::find_if(
		mounts,
		[&path](const PackMount& m) { return m.path() == path; }
	);

	if (it == mounts.end())
		return std::nullopt;

	return it->getMetadata();
}

} // namespace Blackthorn::Assets
