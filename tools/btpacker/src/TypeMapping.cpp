#include "TypeMapping.hpp"

#include <cctype>
#include <fstream>
#include <iostream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "Blackthorn/Assets/PackExclusions.hpp"

namespace BTPacker {

namespace {

using Blackthorn::Assets::ExtensionMap;
using Blackthorn::Assets::TypeIDError;

void error(const std::string& origin, const std::string& message) {
	std::cerr << "btpacker: error: " << origin << ": " << message << '\n';
}

void warn(const std::string& origin, const std::string& message) {
	std::cerr << "btpacker: warning: " << origin << ": " << message << '\n';
}

/// A printable form of a possibly malformed or very long ID, for diagnostics.
std::string displayID(std::string_view id, TypeIDError problem) {
	constexpr size_t maxShown = 64;

	if (problem == TypeIDError::InvalidCharacter)
		return "<invalid>";

	if (id.size() > maxShown)
		return std::string(id.substr(0, maxShown)) + "...";

	return std::string(id);
}

void printExtensionConflict(
	const std::string& extension,
	const ExtensionMap::Mapping& existing,
	const std::string& typeID,
	const std::string& origin
) {
	std::cerr << "Error: Extension mapping conflict for '" << extension << "'.\n\n"
		<< "  Existing mapping: " << existing.typeID << " (" << existing.origin << ")\n"
		<< "  New mapping:      " << typeID << " (" << origin << ")\n\n"
		<< (existing.origin == ExtensionMap::BUILTIN_ORIGIN
			? "External mappings cannot override built-in mappings.\n"
			: "An extension can only be mapped once.\n");
}

void printPolicyConflict(
	const std::string& typeID,
	bool existingCompress,
	const std::string& existingOrigin,
	bool newCompress,
	const std::string& newOrigin
) {
	const auto policy = [](bool compress) {
		return compress ? "compress = true" : "compress = false";
	};

	std::cerr << "Error: Type policy conflict for '" << typeID << "'.\n\n"
		<< "  Existing policy: " << policy(existingCompress) << " (" << existingOrigin << ")\n"
		<< "  New policy:      " << policy(newCompress) << " (" << newOrigin << ")\n\n"
		<< "A type's packing policy can only be declared once.\n";
}

} // namespace

bool reportInvalidTypeID(std::string_view typeID, std::string_view where) {
	const TypeIDError problem = Blackthorn::Assets::validateTypeID(typeID);

	if (problem == TypeIDError::None)
		return true;

	std::string reason = Blackthorn::Assets::describeTypeIDError(problem);
	reason[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(reason[0])));

	std::cerr << "Error: Invalid type ID '" << displayID(typeID, problem) << "' (" << where << ").\n\n"
		<< reason << ".\n";

	return false;
}

void warnIfNotNamespaced(std::string_view typeID) {
	if (typeID.find('.') != std::string_view::npos)
		return;

	std::cerr << "btpacker: warning: type '" << typeID << "' is not namespaced. "
		<< "Custom types should look like 'com.example.thing' "
		<< "('blackthorn.' is reserved for engine types).\n";
}

bool TypeMapping::loadFile(const std::filesystem::path& path) {
	const std::string origin = path.filename().string();

	std::ifstream file(path, std::ios::in);
	if (!file.is_open()) {
		error(origin, "cannot open type mapping file '" + path.string() + "'");
		return false;
	}

	std::ostringstream text;
	text << file.rdbuf();

	// allow_exceptions = false, ignore_comments = true (manifests allow "//" too).
	const nlohmann::json json = nlohmann::json::parse(text.str(), nullptr, false, true);

	if (json.is_discarded() || !json.is_object()) {
		error(origin, "not a valid JSON object");
		return false;
	}

	for (const auto& [key, value] : json.items()) {
		if (key != "types" && key != "extensions")
			warn(origin, "ignoring unknown key '" + key + "'");
	}

	if (const auto section = json.find("types"); section != json.end()) {
		if (!section->is_object()) {
			error(origin, "'types' must be an object");
			return false;
		}

		for (const auto& [id, spec] : section->items()) {
			if (!reportInvalidTypeID(id, origin + ", type declaration"))
				return false;

			if (Blackthorn::Assets::isBuiltinTypeID(id)) {
				error(origin, "'" + id + "' is a built-in type; its packing policy cannot be changed");
				return false;
			}

			if (!spec.is_object()) {
				error(origin, "type '" + id + "' must be an object, e.g. { \"compress\": false }");
				return false;
			}

			AssetTypeInfo info;
			info.id = id;

			for (const auto& [field, fieldValue] : spec.items()) {
				if (field != "compress") {
					warn(origin, "type '" + id + "': ignoring unknown field '" + field + "'");
					continue;
				}

				if (!fieldValue.is_boolean()) {
					error(origin, "type '" + id + "': 'compress' must be true or false");
					return false;
				}

				info.compress = fieldValue.get<bool>();
			}

			warnIfNotNamespaced(id);

			const auto [it, inserted] = declared.try_emplace(id, DeclaredType{ .info=info, .origin=origin });

			if (!inserted && it->second.info.compress != info.compress) {
				printPolicyConflict(id, it->second.info.compress, it->second.origin, info.compress, origin);
				return false;
			}
		}
	}

	if (const auto section = json.find("extensions"); section != json.end()) {
		if (!section->is_object()) {
			error(origin, "'extensions' must be an object");
			return false;
		}

		for (const auto& [extension, target] : section->items()) {
			if (!target.is_string()) {
				error(origin, "the mapping for '" + extension + "' must be a type ID string");
				return false;
			}

			const std::string typeID = target.get<std::string>();

			if (!reportInvalidTypeID(typeID, origin + ", extension '" + extension + "'"))
				return false;

			const std::optional<std::string> normalized = ExtensionMap::normalizeExtension(extension);

			if (!normalized) {
				error(origin, "invalid extension '" + extension + "': expected a single extension such as '.vox'");
				return false;
			}

			if (*normalized == ".metadata") {
				error(origin, "extension '.metadata' is reserved for pack metadata files and cannot be mapped");
				return false;
			}

			if (Blackthorn::Assets::classifyExclusion(std::filesystem::path("file" + *normalized))
				== Blackthorn::Assets::ExclusionKind::Forbidden
			) {
				error(origin, "extension '" + *normalized + "' cannot be mapped: .btp, .key and .pub files are never packed");
				return false;
			}

			warnIfNotNamespaced(typeID);

			const ExtensionMap::AddResult result = extensionMap.add(*normalized, typeID, origin);

			if (result.status == ExtensionMap::AddStatus::Conflict) {
				printExtensionConflict(result.extension, result.existing, typeID, origin);
				return false;
			}
		}
	}

	return true;
}

AssetTypeInfo TypeMapping::infoFor(const std::string& typeID) const {
	if (const std::optional<AssetTypeInfo> builtin = builtinTypeInfo(typeID))
		return *builtin;

	if (const auto it = declared.find(typeID); it != declared.end())
		return it->second.info;

	AssetTypeInfo info;
	info.id = typeID;

	return info;
}

} // namespace BTPacker
