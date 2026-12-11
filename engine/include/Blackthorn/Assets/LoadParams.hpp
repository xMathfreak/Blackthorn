#pragma once

#include <filesystem>
#include <memory>
#include <string_view>

#include "Blackthorn/Core/Export.hpp"

namespace Blackthorn::Assets {

struct BLACKTHORN_API LoadParams {
	virtual ~LoadParams() = default;
	[[nodiscard]] virtual std::unique_ptr<LoadParams> clone() const = 0;

	/**
	 * @brief The type ID of the loader that should handle this request, or empty to
	 *        use the declared type of the asset's source file.
	 *
	 * AssetManager normally selects a loader from the type of
	 * AssetLoadParams::source, as declared by the pack (or, in loose builds, by the
	 * extension map), and fails the load if that type isn't the one being loaded.
	 * Override this for params whose source file is not of the asset's own type:
	 * a bitmap font built from a texture and a metrics file, or a locale source
	 * that is plain JSON. The named type then decides which loader runs, and the
	 * source's declared type is not consulted.
	 *
	 * The returned view must stay valid for the lifetime of the params, so
	 * return a string literal or one of the Assets::TypeID constants.
	 */
	[[nodiscard]] virtual std::string_view loaderTypeID() const noexcept { return {}; }
};

struct BLACKTHORN_API AssetLoadParams : LoadParams {
	std::filesystem::path source; ///< Asset file path either as a loose file or resolved through AssetResolver.

#ifdef BT_PACK_MODE
	std::filesystem::path packPath; ///< If set, only search this specific pack.
#endif

	explicit AssetLoadParams(std::filesystem::path p)
		: source(std::move(p))
	{}

	[[nodiscard]] std::unique_ptr<LoadParams> clone() const override {
		return std::make_unique<AssetLoadParams>(*this);
	}
};

} // namespace Blackthorn::Assets