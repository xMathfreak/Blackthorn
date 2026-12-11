#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Blackthorn/Assets/AssetManager.hpp"
#include "Blackthorn/Assets/AssetResolver.hpp"
#include "Blackthorn/Assets/BuiltinAssetTypes.hpp"
#include "Blackthorn/Assets/IAssetLoader.hpp"
#include "Blackthorn/Assets/LoadParams.hpp"
#include "Blackthorn/Assets/RawAssetData.hpp"
#include "AssetNormalize.hpp"
#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Debug/Logger.hpp"
#include "Blackthorn/Localization/LocalizationManager.hpp"
#include "Blackthorn/Localization/LocalizationSource.hpp"

namespace Blackthorn::Localization {

/**
 * @brief Non-owning proxy registered with AssetManager for a locale source
 * owned by LocalizationManager.
 *
 * Destroying the proxy unloads the source. It's non-copyable so that a copy
 * can't unload the source twice.
 */
class BLACKTHORN_API LocalizationSource {
public:
	explicit LocalizationSource(SourceHandle h, LocalizationManager& lm)
		: locMan(lm)
		, handle(h)
	{}

	~LocalizationSource() {
		locMan.unloadSource(handle);
	}

	LocalizationSource(const LocalizationSource&) = delete;
	LocalizationSource& operator=(const LocalizationSource&) = delete;

	[[nodiscard]] SourceHandle getHandle() const noexcept { return handle; }

private:
	LocalizationManager& locMan;
	SourceHandle handle;
};

/**
 * @brief Load parameters for a locale source.
 *
 * The file is the asset's source path. A `.btloc` extension selects the
 * compiled format. Any other extension is treated as JSON text.
 */
struct BLACKTHORN_API LocaleLoadParams final : Assets::AssetLoadParams {
	I32 priority = 0;

	LocaleLoadParams(std::filesystem::path p, I32 pr = 0)
		: Assets::AssetLoadParams(std::move(p))
		, priority(pr)
	{}

	[[nodiscard]] std::unique_ptr<Assets::LoadParams> clone() const override {
		return std::make_unique<LocaleLoadParams>(*this);
	}

	/// A locale file is often plain JSON, whose extension says nothing about its type.
	[[nodiscard]] std::string_view loaderTypeID() const noexcept override {
		return Assets::TypeID::Localization;
	}
};

/// Raw bytes for one locale source, plus the priority it should load with.
struct BLACKTHORN_API RawLocalizationSourceData : Assets::IRawAssetData {
	std::vector<U8> bytes;
	I32 priority = 0;
	bool compiled = false;   ///< True for `.btloc`, false for JSON.
};

namespace Detail {

struct LocaleRequest {
	std::string id;
	I32         priority = 0;
	bool        compiled = false;
};

/**
 * @brief Canonical ID, priority, and format for a locale request.
 */
inline std::optional<LocaleRequest> localeRequest(const Assets::LoadParams& params) {
	const auto* base = dynamic_cast<const Assets::AssetLoadParams*>(&params);
	if (!base) {
		BT_ERROR("LocalizationSourceLoader: unrecognized LoadParams type");
		return std::nullopt;
	}

	const auto id = Blackthorn::normalizeAssetPath(base->source.generic_string());
	if (!id) {
		BT_ERROR("LocalizationSourceLoader: invalid asset path '{}'", base->source.generic_string());
		return std::nullopt;
	}

	const auto* lp = dynamic_cast<const LocaleLoadParams*>(&params);
	return LocaleRequest{
		.id=*id,
		.priority=lp ? lp->priority : 0,
		.compiled=std::filesystem::path(*id).extension() == ".btloc"
	};
}

/**
 * @brief Hands resolver bytes to LocalizationManager in the right format.
 */
inline auto commitLocale(
	LocalizationManager& locMan,
	const std::string& id,
	std::vector<U8>& bytes,
	I32 priority,
	bool compiled
) {
	return compiled
		? locMan.loadFromPackBytes(bytes, priority, id)
		: locMan.loadFromMemory(bytes, priority, id);
}

} // namespace Detail

/**
 * @brief Synchronous locale loader. Reads through the resolver.
 */
class BLACKTHORN_API LocalizationSourceLoader final : public Assets::IAssetLoader<LocalizationSource> {
public:
	explicit LocalizationSourceLoader(LocalizationManager& lm)
		: locMan(lm)
	{}

	std::unique_ptr<LocalizationSource> load(const Assets::LoadParams& params) override {
		if (!resolver) {
			BT_ERROR("LocalizationSourceLoader: no resolver, loader was not registered");
			return nullptr;
		}

		const auto request = Detail::localeRequest(params);
		if (!request)
			return nullptr;

		auto bytes = resolver->resolve(request->id);
		if (!bytes)
			return nullptr;

		auto result = Detail::commitLocale(locMan, request->id, bytes->bytes, request->priority, request->compiled);
		if (!result.handle) {
			BT_ERROR("LocalizationSourceLoader: failed to load '{}' (status {})",
				request->id, static_cast<int>(result.status));
			return nullptr;
		}

		return std::make_unique<LocalizationSource>(*result.handle, locMan);
	}

private:
	LocalizationManager& locMan;
};

/**
 * @brief Asynchronous locale loader. Reads on a worker, parses on the main thread.
 */
class BLACKTHORN_API AsyncLocalizationSourceLoader final : public Assets::IAsyncAssetLoader<LocalizationSource> {
public:
	explicit AsyncLocalizationSourceLoader(LocalizationManager& lm)
		: locMan(lm)
	{}

	std::unique_ptr<Assets::IRawAssetData> loadRaw(const Assets::LoadParams& params) override {
		if (!resolver) {
			BT_ERROR("AsyncLocalizationSourceLoader: no resolver, loader was not registered");
			return nullptr;
		}

		const auto request = Detail::localeRequest(params);
		if (!request)
			return nullptr;

		auto bytes = resolver->resolve(request->id);
		if (!bytes)
			return nullptr;

		auto raw = std::make_unique<RawLocalizationSourceData>();
		raw->bytes = std::move(bytes->bytes);
		raw->priority = request->priority;
		raw->compiled = request->compiled;
		raw->displayName = request->id;
		raw->valid = true;
		return raw;
	}

	void upload(Assets::IRawAssetData& rawBase, Assets::AssetManager& manager) override {
		auto& raw = static_cast<RawLocalizationSourceData&>(rawBase);

		auto result = Detail::commitLocale(locMan, raw.displayName, raw.bytes, raw.priority, raw.compiled);
		if (!result.handle) {
			BT_ERROR("AsyncLocalizationSourceLoader: '{}' failed to load (status {})",
				raw.displayName, static_cast<int>(result.status));
			return;
		}

		manager.add<LocalizationSource>({raw.assetName}, std::make_unique<LocalizationSource>(*result.handle, locMan));
		BT_DEBUG("AsyncLocalizationSourceLoader: '{}' ready", raw.displayName);
	}

private:
	LocalizationManager& locMan;
};

} // namespace Blackthorn::Localization
