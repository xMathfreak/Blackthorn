#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "Blackthorn/Assets/BuiltinAssetTypes.hpp"

namespace BTPacker {

/**
 * @brief Packing policy for one asset type.
 */
struct AssetTypeInfo {
	std::string id; ///< The type ID, e.g. "blackthorn.audio".

	/// False means entries of this type are stored uncompressed, so that
	/// PackMount::open() can stream them straight from the pack by offset.
	bool compress = true;
};

/**
 * @brief Returns the packing policy of a built-in type.
 *
 * Audio is stored uncompressed: OGG, MP3 and FLAC are already compressed, so
 * zstd would save little, and raw storage lets PackMount::open() stream audio
 * by offset. Every other built-in type is compressed.
 *
 * Built-in policies are fixed. Neither a manifest nor an external mapping
 * file can change them.
 *
 * @return The policy, or std::nullopt if @p id is not a built-in type ID.
 */
[[nodiscard]] inline std::optional<AssetTypeInfo> builtinTypeInfo(std::string_view id) {
	if (!Blackthorn::Assets::isBuiltinTypeID(id))
		return std::nullopt;

	AssetTypeInfo info;
	info.id = std::string(id);
	info.compress = (id != Blackthorn::Assets::TypeID::Audio);

	return info;
}

} // namespace BTPacker
