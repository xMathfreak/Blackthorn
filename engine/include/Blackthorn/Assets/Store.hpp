#pragma once

#include <memory>
#include <unordered_map>
#include <vector>

#include "Blackthorn/Assets/AssetStatus.hpp"
#include "Blackthorn/Assets/IAssetLoader.hpp"
#include "Blackthorn/Assets/IStore.hpp"
#include "Blackthorn/Assets/LoadParams.hpp"

namespace Blackthorn::Assets {

template <typename AssetType>
class Store : public IStore {
public:
	struct Slot {
		std::unique_ptr<AssetType> asset;
		std::unique_ptr<LoadParams> params;

		AssetStatus status = AssetStatus::Missing;
		U64 generation = 0;

		bool async = false; ///< Set by the last load that started this slot. reload() uses it.

		[[nodiscard]] bool isPending(U64 expectedGeneration) const noexcept {
			return status == AssetStatus::Pending
				&& generation == expectedGeneration;
		}
	};

public:
	/**
	 * @brief The loaders registered for one type ID. Either member may be null, but not both.
	 */
	struct LoaderSet {
		std::unique_ptr<IAssetLoader<AssetType>> sync;
		std::unique_ptr<IAsyncAssetLoader<AssetType>> async;
	};

private:
	std::vector<Slot> slots;

	/// Loaders by type ID name (see AssetManager::registerLoader).
	/// In-flight async jobs hold raw pointers to loaders.
	std::unordered_map<U32, LoaderSet> loaders;

public:
	Store() = default;

	/// Sets or replaces the loaders for @p typeName, an interned type ID.
	void setLoaders(
		U32 typeName,
		std::unique_ptr<IAssetLoader<AssetType>> sync,
		std::unique_ptr<IAsyncAssetLoader<AssetType>> async
	) {
		LoaderSet& set = loaders[typeName];
		set.sync = std::move(sync);
		set.async = std::move(async);
	}

	/// The loaders registered for @p typeName, or nullptr if there are none.
	[[nodiscard]] LoaderSet* findLoaders(U32 typeName) noexcept {
		const auto it = loaders.find(typeName);
		return it != loaders.end() ? &it->second : nullptr;
	}

	[[nodiscard]] const LoaderSet* findLoaders(U32 typeName) const noexcept {
		const auto it = loaders.find(typeName);
		return it != loaders.end() ? &it->second : nullptr;
	}

	/// True if any loader is registered for this store's AssetType.
	[[nodiscard]] bool hasLoader() const noexcept {
		return !loaders.empty();
	}

	Slot& ensure(U32 name) {
		if (name >= slots.size())
			slots.resize(static_cast<size_t>(name) + 1);

		return slots[name];
	}

	Slot* find(U32 name) noexcept {
		if (name >= slots.size())
			return nullptr;

		return &slots[name];
	}

	[[nodiscard]] const Slot* find(U32 name) const noexcept {
		if (name >= slots.size())
			return nullptr;

		return &slots[name];
	}

	AssetType* get(U32 name) noexcept {
		auto* slot = find(name);
		return slot ? slot->asset.get() : nullptr;
	}

	[[nodiscard]] const AssetType* get(U32 name) const noexcept {
		auto* slot = find(name);
		return slot ? slot->asset.get() : nullptr;
	}

	[[nodiscard]] AssetStatus statusOf(U32 name) const noexcept {
		auto* slot = find(name);
		return slot ? slot->status : AssetStatus::Missing;
	}

	void add(U32 name, std::unique_ptr<AssetType> asset) {
		auto& slot = ensure(name);

		slot.asset = std::move(asset);
		slot.status = slot.asset
			? AssetStatus::Ready
			: AssetStatus::Missing;

		++slot.generation;
	}

	void markPending(U32 name) {
		auto& slot = ensure(name);

		slot.asset.reset();
		slot.status = AssetStatus::Pending;

		++slot.generation;
	}

	[[nodiscard]] bool isPending(U32 name, U64 generation) const noexcept {
		const auto* slot = find(name);
		return slot && slot->isPending(generation);
	}

	U64 beginPending(U32 name) {
		markPending(name);
		return ensure(name).generation;
	}

	void markFailed(U32 name, U64 generation) {
		auto* slot = find(name);

		if (!slot || slot->generation != generation)
			return;

		if (slot->status == AssetStatus::Pending)
			slot->status = AssetStatus::Failed;
	}

	void unload(U32 name) override {
		auto* slot = find(name);

		if (!slot)
			return;

		slot->asset.reset();
		slot->params.reset();
		slot->status = AssetStatus::Missing;

		// Invalidate async operations.
		++slot->generation;
	}

	void clear() override {
		for (auto& slot : slots) {
			slot.asset.reset();
			slot.params.reset();
			slot.status = AssetStatus::Missing;

			// Keep slots and invalidate outstanding operations.
			++slot.generation;
		}
	}

	[[nodiscard]] size_t size() const override {
		size_t count = 0;

		for (const auto& slot : slots) {
			if (slot.asset != nullptr)
				++count;
		}

		return count;
	}

	[[nodiscard]] size_t getMemoryUsage() const override {
		size_t total = 0;

		for (const auto& slot : slots) {
			if (slot.asset) {
				if constexpr (requires { slot.asset->getMemoryUsage(); }) {
					total += slot.asset->getMemoryUsage();
				} else {
					total += sizeof(AssetType);
				}
			}
		}

		return total;
	}
};

} // namespace Blackthorn::Assets