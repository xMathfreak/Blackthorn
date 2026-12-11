#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace Blackthorn::Assets {

/**
 * @brief Identifiers of the engine's built-in asset types.
 *
 * A type ID is the string stored in a pack's type table (see
 * PackTypeTable.hpp). The "blackthorn." namespace is reserved for the IDs
 * below; see validateTypeID().
 */
namespace TypeID {

inline constexpr std::string_view Texture = "blackthorn.texture";
inline constexpr std::string_view Audio = "blackthorn.audio";
inline constexpr std::string_view Shader = "blackthorn.shader";
inline constexpr std::string_view TrueTypeFont = "blackthorn.truetype-font";
inline constexpr std::string_view BitmapFont = "blackthorn.bitmap-font";
inline constexpr std::string_view SpriteClip = "blackthorn.sprite-clip";
inline constexpr std::string_view ParticleEffect = "blackthorn.particle-effect";
inline constexpr std::string_view Localization = "blackthorn.localization";
inline constexpr std::string_view Script = "blackthorn.script";

/// Fallback for files whose extension has no mapping. Loaded as opaque bytes.
inline constexpr std::string_view Raw = "blackthorn.raw";

} // namespace TypeID

/// Every engine-defined type ID. These are the only valid "blackthorn." IDs.
inline constexpr auto BUILTIN_TYPE_IDS = std::to_array<std::string_view>({
	TypeID::Texture,
	TypeID::Audio,
	TypeID::Shader,
	TypeID::TrueTypeFont,
	TypeID::BitmapFont,
	TypeID::SpriteClip,
	TypeID::ParticleEffect,
	TypeID::Localization,
	TypeID::Script,
	TypeID::Raw,
});

/**
 * @brief One built-in file extension to type ID mapping.
 *
 * Extensions are lowercase and include the leading dot.
 */
struct BuiltinExtension {
	std::string_view extension;
	std::string_view typeID;
};

/**
 * @brief The engine's built-in extension table.
 *
 * Shared by btpacker and the engine's loose-file resolver so the two cannot
 * drift apart. External mappings (see ExtensionMap) may add to this table but
 * never override it.
 *
 * ".metadata" is deliberately absent: it is a pack-level file handled
 * specially by the packer and is never an asset.
 */
// inline constexpr BuiltinExtension BUILTIN_EXTENSIONS[] = {
inline constexpr auto BUILTIN_EXTENSIONS = std::to_array<BuiltinExtension>({
	// Textures.
	{ .extension=".png", .typeID=TypeID::Texture },
	{ .extension=".jpg", .typeID=TypeID::Texture },
	{ .extension=".jpeg", .typeID=TypeID::Texture },
	{ .extension=".bmp", .typeID=TypeID::Texture },
	{ .extension=".tga", .typeID=TypeID::Texture },
	{ .extension=".hdr", .typeID=TypeID::Texture },
	{ .extension=".webp", .typeID=TypeID::Texture },

	// Audio.
	{ .extension=".ogg", .typeID=TypeID::Audio },
	{ .extension=".wav", .typeID=TypeID::Audio },
	{ .extension=".mp3", .typeID=TypeID::Audio },
	{ .extension=".flac", .typeID=TypeID::Audio },
	{ .extension=".opus", .typeID=TypeID::Audio },

	// Shaders.
	{ .extension=".vert", .typeID=TypeID::Shader },
	{ .extension=".frag", .typeID=TypeID::Shader },
	{ .extension=".geom", .typeID=TypeID::Shader },
	{ .extension=".comp", .typeID=TypeID::Shader },
	{ .extension=".tesc", .typeID=TypeID::Shader },
	{ .extension=".tese", .typeID=TypeID::Shader },
	{ .extension=".glsl", .typeID=TypeID::Shader },
	{ .extension=".hlsl", .typeID=TypeID::Shader },
	{ .extension=".wgsl", .typeID=TypeID::Shader },
	{ .extension=".spv", .typeID=TypeID::Shader },

	// Fonts. TrueType and bitmap fonts are different asset types with different loaders.
	{ .extension=".ttf", .typeID=TypeID::TrueTypeFont },
	{ .extension=".otf", .typeID=TypeID::TrueTypeFont },
	{ .extension=".woff", .typeID=TypeID::TrueTypeFont },
	{ .extension=".woff2", .typeID=TypeID::TrueTypeFont },
	{ .extension=".btf", .typeID=TypeID::BitmapFont },

	// Engine formats.
	{ .extension=".btclip", .typeID=TypeID::SpriteClip },
	{ .extension=".btfx", .typeID=TypeID::ParticleEffect },
	{ .extension=".btloc", .typeID=TypeID::Localization },

	// Scripts.
	{ .extension=".lua", .typeID=TypeID::Script },
	{ .extension=".luac", .typeID=TypeID::Script },
});

/// Namespace prefix reserved for engine-defined type IDs.
inline constexpr std::string_view RESERVED_NAMESPACE = "blackthorn.";

/// Longest type ID, in bytes, that the pack format accepts.
inline constexpr size_t MAX_TYPE_ID_LENGTH = 255;

namespace Detail {

/// ASCII-only lowercase of a single character. Locale independent.
[[nodiscard]] constexpr char asciiLower(char c) noexcept {
	return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

/// ASCII-only lowercase of a string. Locale independent.
[[nodiscard]] inline std::string toLowerAscii(std::string_view text) {
	std::string result(text);

	for (char& c : result)
		c = asciiLower(c);

	return result;
}

} // namespace Detail

/**
 * @brief Reasons a type ID can be rejected by validateTypeID().
 */
enum class TypeIDError : uint8_t {
	None, ///< The ID is valid.
	Empty, ///< The ID is an empty string.
	TooLong, ///< The ID is longer than MAX_TYPE_ID_LENGTH bytes.
	InvalidCharacter, ///< The ID contains a NUL or other control character.
	ReservedNamespace ///< The ID uses "blackthorn." but is not a built-in ID.
};

/** @brief Returns true if @p id is one of BUILTIN_TYPE_IDS (exact, case-sensitive match). */
[[nodiscard]] inline bool isBuiltinTypeID(std::string_view id) noexcept {
	for (const std::string_view builtin : BUILTIN_TYPE_IDS) {
		if (id == builtin)
			return true;
	}

	return false;
}

/**
 * @brief Returns true if @p id begins with RESERVED_NAMESPACE.
 *
 * The comparison is ASCII case-insensitive so that "Blackthorn.texture"
 * cannot pose as a distinct type that merely looks like an engine one.
 */
[[nodiscard]] inline bool startsWithReservedNamespace(std::string_view id) noexcept {
	if (id.size() < RESERVED_NAMESPACE.size())
		return false;

	for (size_t i = 0; i < RESERVED_NAMESPACE.size(); ++i) {
		if (Detail::asciiLower(id[i]) != RESERVED_NAMESPACE[i])
			return false;
	}

	return true;
}

/**
 * @brief Checks that @p id can be stored in and read back from a type table.
 *
 * Structural checks only: non-empty, at most MAX_TYPE_ID_LENGTH bytes, and no
 * control characters. This is what a pack reader applies; it deliberately
 * ignores the reserved namespace so a pack made by a newer engine, which may
 * contain a "blackthorn." type this build does not know, still mounts.
 *
 * @return TypeIDError::None if valid, otherwise the first problem found.
 */
[[nodiscard]] inline TypeIDError validateTypeIDSyntax(std::string_view id) noexcept {
	if (id.empty())
		return TypeIDError::Empty;

	if (id.size() > MAX_TYPE_ID_LENGTH)
		return TypeIDError::TooLong;

	for (const char c : id) {
		const auto byte = static_cast<unsigned char>(c);

		if (byte < 0x20 || byte == 0x7F)
			return TypeIDError::InvalidCharacter;
	}

	return TypeIDError::None;
}

/**
 * @brief Validates a type ID for authoring: packing, extension mapping and
 * loader registration.
 *
 * Applies validateTypeIDSyntax(), then enforces that the "blackthorn."
 * namespace is used only by built-in IDs. Beyond that, IDs pass through
 * unchanged and no naming style is enforced.
 *
 * @return TypeIDError::None if valid, otherwise the first problem found.
 */
[[nodiscard]] inline TypeIDError validateTypeID(std::string_view id) noexcept {
	const TypeIDError syntax = validateTypeIDSyntax(id);

	if (syntax != TypeIDError::None)
		return syntax;

	if (startsWithReservedNamespace(id) && !isBuiltinTypeID(id))
		return TypeIDError::ReservedNamespace;

	return TypeIDError::None;
}

/** @brief Returns a short human-readable reason for @p error, for use in log messages. */
[[nodiscard]] inline const char* describeTypeIDError(TypeIDError error) noexcept {
	switch (error) {
		case TypeIDError::None:
			return "valid";

		case TypeIDError::Empty:
			return "the type ID is empty";

		case TypeIDError::TooLong:
			return "the type ID exceeds the maximum length";

		case TypeIDError::InvalidCharacter:
			return "the type ID contains a control character";

		case TypeIDError::ReservedNamespace:
			return "the 'blackthorn.' namespace is reserved for engine types";
	}

	return "unknown error";
}

} // namespace Blackthorn::Assets
