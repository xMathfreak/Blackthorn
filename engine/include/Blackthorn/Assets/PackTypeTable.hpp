#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Blackthorn/Assets/BuiltinAssetTypes.hpp"

namespace Blackthorn::Assets {

/**
 * @brief Builds a pack's type table.
 *
 * The packer calls intern() once per asset to obtain a provisional index,
 * then finalize() once all assets are known. finalize() sorts the table into
 * canonical order and returns a remap so the provisional indices stored in
 * the TOC can be rewritten. Because the final order depends only on the set
 * of type IDs, never on the order assets were encountered, identical inputs
 * always produce an identical table (and therefore an identical pack).
 *
 * Serialized form: the IDs as consecutive null-terminated UTF-8 strings. An
 * ID's position in that sequence is its index, referenced by
 * BTPEntry::assetTypeIndex.
 *
 * @code
 * PackTypeTableBuilder table;
 *
 * for (BTPEntry& entry : toc)
 *     entry.assetTypeIndex = table.intern(typeIDOf(entry));
 *
 * const std::vector<uint32_t> remap = table.finalize();
 *
 * for (BTPEntry& entry : toc)
 *     entry.assetTypeIndex = remap[entry.assetTypeIndex];
 *
 * const std::vector<uint8_t> bytes = table.serialize();
 * @endcode
 */
class PackTypeTableBuilder {
public:
	/**
	 * @brief Returns the provisional index of @p id, adding it if it is new.
	 *
	 * The index is only meaningful until finalize() is called.
	 *
	 * @pre finalize() has not been called.
	 */
	uint32_t intern(const std::string& id) {
		assert(!finalized && "PackTypeTableBuilder::intern called after finalize()");

		const auto [it, inserted] = indexByID.try_emplace(id, static_cast<uint32_t>(ids.size()));

		if (inserted)
			ids.push_back(id);

		return it->second;
	}

	/**
	 * @brief Sorts the table into canonical order and freezes it.
	 *
	 * Order is bytewise (std::string comparison), independent of locale and of
	 * the order assets appeared in.
	 *
	 * @return A remap where remap[provisionalIndex] is the final index.
	 *
	 * @pre finalize() has not been called.
	 */
	[[nodiscard]] std::vector<uint32_t> finalize() {
		assert(!finalized && "PackTypeTableBuilder::finalize called twice");

		std::vector<uint32_t> order(ids.size());
		std::ranges::iota(order, 0u);

		std::ranges::sort(order, [this](uint32_t a, uint32_t b) {
			return ids[a] < ids[b];
		});

		std::vector<uint32_t> remap(ids.size());
		std::vector<std::string> sorted;
		sorted.reserve(ids.size());

		for (uint32_t finalIndex = 0; finalIndex < order.size(); ++finalIndex) {
			remap[order[finalIndex]] = finalIndex;
			sorted.push_back(std::move(ids[order[finalIndex]]));
		}

		ids = std::move(sorted);
		indexByID.clear();
		finalized = true;

		return remap;
	}

	/**
	 * @brief Serializes the table as consecutive null-terminated strings.
	 *
	 * @pre finalize() has been called.
	 * @return The table bytes. Empty if no IDs were interned.
	 */
	[[nodiscard]] std::vector<uint8_t> serialize() const {
		assert(finalized && "PackTypeTableBuilder::serialize called before finalize()");

		size_t total = 0;

		for (const std::string& id : ids)
			total += id.size() + 1;

		std::vector<uint8_t> out;
		out.reserve(total);

		for (const std::string& id : ids) {
			const auto* bytes = reinterpret_cast<const uint8_t*>(id.data());
			out.insert(out.end(), bytes, bytes + id.size());
			out.push_back(0);
		}

		return out;
	}

	/** @brief The type IDs in table order. Final order only after finalize(). */
	[[nodiscard]] const std::vector<std::string>& entries() const noexcept {
		return ids;
	}

	/** @brief Number of distinct type IDs interned so far. */
	[[nodiscard]] size_t size() const noexcept {
		return ids.size();
	}

	/** @brief True if no type IDs have been interned. */
	[[nodiscard]] bool empty() const noexcept {
		return ids.empty();
	}

private:
	std::vector<std::string> ids;
	std::unordered_map<std::string, uint32_t> indexByID;
	bool finalized = false;
};

/**
 * @brief Parses and validates a serialized type table.
 *
 * Rejects tables that are not null-terminated, contain an ID that fails
 * validateTypeIDSyntax(), or contain duplicates. The reserved "blackthorn."
 * namespace is intentionally not checked here (see validateTypeIDSyntax()).
 *
 * @param data Pointer to the table bytes. May be null only when @p size is 0.
 * @param size Size of the table in bytes. 0 yields an empty table.
 * @param[out] out Receives the IDs in table order. Cleared first.
 * @param[out] error Describes the first problem found when false is returned.
 * @return True if the table is well formed.
 */
inline bool parsePackTypeTable(
	const uint8_t* data,
	size_t size,
	std::vector<std::string>& out,
	std::string& error
) {
	out.clear();

	if (size == 0)
		return true;

	assert(data != nullptr);

	if (data[size - 1] != 0) {
		error = "type table is not null-terminated";
		return false;
	}

	std::unordered_set<std::string> seen;
	const char* cursor = reinterpret_cast<const char*>(data);
	const char* const end = cursor + size;

	while (cursor < end) {
		// Safe: the final byte is NUL, so strlen cannot run past the buffer.
		const size_t length = std::strlen(cursor);
		const std::string_view id(cursor, length);

		const TypeIDError problem = validateTypeIDSyntax(id);

		if (problem != TypeIDError::None) {
			error = "type table entry " + std::to_string(out.size()) + " is invalid: "
				+ describeTypeIDError(problem);
			return false;
		}

		if (!seen.emplace(id).second) {
			error = "type table contains duplicate identifier '" + std::string(id) + "'";
			return false;
		}

		out.emplace_back(id);
		cursor += length + 1;
	}

	return true;
}

} // namespace Blackthorn::Assets
