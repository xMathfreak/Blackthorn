#include "ManifestGenerator.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include <nlohmann/json.hpp>

#include "AssetNormalize.hpp"
#include "AssetReference.hpp"
#include "StringHelper.hpp"
#include "TypeMapping.hpp"

#include "Blackthorn/Assets/BuiltinAssetTypes.hpp"
#include "Blackthorn/Assets/ExtensionMap.hpp"
#include "Blackthorn/Assets/PackExclusions.hpp"

namespace BTPacker {

namespace {

using Blackthorn::Assets::ExclusionKind;
using Blackthorn::Assets::ExtensionMap;

void error(std::string_view message) {
	std::cerr << "btpacker: error: " << message << '\n';
}

void warn(std::string_view message) {
	std::cerr << "btpacker: warning: " << message << '\n';
}

} // namespace

bool ManifestGenerator::generate(const Options& opts, std::ostream& log) {
	std::error_code ec;

	const auto assetsDirectory = std::filesystem::absolute(opts.input, ec).lexically_normal();
	if (ec || !std::filesystem::is_directory(assetsDirectory)) {
		error("asset directory '" + opts.input.string() + "' not found");
		return false;
	}

	TypeMapping typeMapping;

	for (const std::string& mappingFile : opts.typeMapFiles) {
		if (!typeMapping.loadFile(mappingFile))
			return false;
	}

	std::set<std::string> excludedExtensions;

	for (const std::string& text : opts.excludeExtensions) {
		const std::optional<std::string> normalized = ExtensionMap::normalizeExtension(text);

		if (!normalized) {
			error("invalid --exclude-ext value '" + text + "': expected a single extension such as '.psd'");
			return false;
		}

		excludedExtensions.insert(*normalized);
	}

	const std::set<std::string> excludeSet(
		opts.excludeDirs.begin(),
		opts.excludeDirs.end()
	);

	std::map<std::string, ManifestAsset> collected;
	std::vector<std::string> metadataPaths;
	size_t rawCount = 0;
	size_t unmappedSkipCount = 0;

	for (const auto& entry : std::filesystem::recursive_directory_iterator(
		assetsDirectory,
		std::filesystem::directory_options::skip_permission_denied,
		ec
	)) {
		if (ec) {
			warn("iteration error: " + ec.message());
			ec.clear();
			continue;
		}

		if (!entry.is_regular_file())
			continue;

		const auto& path = entry.path();
		bool excluded = false;

		for (const auto& part : path) {
			if (excludeSet.contains(part.string())) {
				excluded = true;
				break;
			}
		}

		if (excluded)
			continue;

		// Built-in exclusions come first and cannot be overridden by any option.
		switch (Blackthorn::Assets::classifyExclusion(path)) {
			case ExclusionKind::Forbidden:
				warn("skipped '" + path.string() + "' (.btp, .key and .pub files are never packed)");
				continue;

			case ExclusionKind::Housekeeping:
				continue;

			case ExclusionKind::None:
				break;
		}

		std::string ext = path.extension().string();
		Blackthorn::String::toLowerInPlace(ext);

		if (excludedExtensions.contains(ext))
			continue;

		// ".metadata" is a pack-level file, never an asset, so it has no type.
		const bool isMetadata = (ext == ".metadata");

		std::string typeID;
		bool isRaw = false;

		if (!isMetadata) {
			if (const ExtensionMap::Mapping* mapped = typeMapping.extensions().find(ext)) {
				typeID = mapped->typeID;
			} else if (opts.collectRaw) {
				typeID = std::string(Blackthorn::Assets::TypeID::Raw);
				isRaw = true;
			} else {
				log << "  skip  '" << path.filename().string()
					<< "'  (unmapped extension '" << ext << "', --no-raw)\n";
				++unmappedSkipCount;
				continue;
			}
		}

		const auto relativePath = std::filesystem::relative(path, assetsDirectory, ec);
		if (ec) {
			warn("cannot compute path for '" + path.string() + "', skipping");
			ec.clear();
			continue;
		}

		const auto normalizedKey = Blackthorn::normalizeAssetPath(relativePath.generic_string());
		if (!normalizedKey) {
			warn("'" + relativePath.generic_string() + "' is not a valid asset path, skipping");
			continue;
		}

		const std::string& key = *normalizedKey;

		if (isMetadata) {
			metadataPaths.push_back(key);
			continue;
		}

		if (collected.contains(key)) {
			warn("duplicate path '" + key + "', keeping first");
			continue;
		}

		ManifestAsset asset;
		asset.sourcePath = key;
		asset.typeStr = typeID;

		collected.emplace(key, std::move(asset));

		if (isRaw)
			++rawCount;

		log << "  found "
			<< std::left << std::setw(30) << ('[' + typeID + ']')
			<< key << "\n";
	}

	if (collected.empty())
		warn("no assets found");

	if (rawCount > 0) {
		log << "\n  note: " << rawCount << " file(s) packed as '" << Blackthorn::Assets::TypeID::Raw
			<< "' (use --no-raw to skip them, or --exclude-ext to drop specific extensions)\n";
	}

	if (unmappedSkipCount > 0) {
		log << "\n  note: " << unmappedSkipCount
			<< " file(s) with unmapped extensions skipped (--no-raw)\n";
	}

	// Only custom types are written to the manifest's "types" section. Built-in
	// policies are fixed inside the packer.
	std::map<std::string, AssetTypeInfo> customTypes;
	for (const auto& [path, asset] : collected) {
		if (!Blackthorn::Assets::isBuiltinTypeID(asset.typeStr) && !customTypes.contains(asset.typeStr))
			customTypes.emplace(asset.typeStr, typeMapping.infoFor(asset.typeStr));
	}

	std::vector<ManifestAsset> assets;
	assets.reserve(collected.size());
	for (auto& [k, v] : collected)
		assets.push_back(std::move(v));

	std::ranges::sort(metadataPaths);
	std::string metadataPath;
	if (!metadataPaths.empty())
		metadataPath = metadataPaths.front();

	if (metadataPaths.size() > 1)
		warn("found multiple .metadata files, using '" + metadataPath + '\'');

	return writeManifest(opts, assets, customTypes, log, metadataPath);
}

bool ManifestGenerator::writeManifest(
	const Options& opts,
	const std::vector<ManifestAsset>& assets,
	const std::map<std::string, AssetTypeInfo>& types,
	std::ostream& log,
	const std::string& metadataPath
) {
	std::string rootDirectory = opts.root;
	if (rootDirectory.empty()) {
		std::filesystem::path input(opts.input);
		if (input.filename().empty())
			input = input.parent_path();

		rootDirectory = input.filename().generic_string();
	}

	if (!Blackthorn::isValidRootName(rootDirectory)) {
		error("root name '" + rootDirectory + "' is invalid: use a single name that isn't 'root', with no '/', '\\', ':' or '@'");
		return false;
	}

	std::error_code ec;

	const auto outputDirectory = opts.output.parent_path();
	if (!outputDirectory.empty()) {
		std::filesystem::create_directories(outputDirectory, ec);
		if (ec) {
			error("cannot create manifest directory '" + outputDirectory.string() + "': " + ec.message());
			return false;
		}
	}

	std::ofstream out(opts.output);
	if (!out.is_open()) {
		error("cannot write manifest to '" + opts.output.string() + "'");
		return false;
	}

	// Grouped by type ID (sorted), then by path within each type.
	std::map<std::string, std::vector<const ManifestAsset*>> byType;
	for (const auto& asset : assets)
		byType[asset.typeStr].push_back(&asset);

	nlohmann::ordered_json json;
	json["root"] = rootDirectory;
	json["compression_level"] = opts.compressionLevel;
	json["symbol_table"] = opts.writeSymbolTable;

	if (!metadataPath.empty())
		json["metadata"] = metadataPath;

	if (!types.empty()) {
		nlohmann::ordered_json typesJson = nlohmann::ordered_json::object();

		for (const auto& [id, info] : types)
			typesJson[id] = { {"compress", info.compress} };

		json["types"] = std::move(typesJson);
	}

	json["assets"] = nlohmann::json::array();

	for (const auto& [type, group] : byType) {
		for (const ManifestAsset* asset : group) {
			json["assets"].push_back({
				{"path", asset->sourcePath.generic_string()},
				{"type", asset->typeStr}
			});
		}
	}

	out << json.dump(2);

	out.close();
	return true;
}

} // namespace BTPacker
