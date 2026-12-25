#pragma once

#include <concepts>
#include <deque>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

#include "Blackthorn/Types/Numeric.hpp"

namespace Blackthorn {

template <std::unsigned_integral IndexType = U32>
class NameTable {
public:
	NameTable() = default;

	NameTable(const NameTable&) = delete;
	NameTable& operator=(const NameTable&) = delete;

	IndexType intern(std::string_view name) {
		if (const auto it = ids.find(name); it != ids.end())
			return it->second;

		if (names.size() >= std::numeric_limits<IndexType>::max())
			throw std::length_error("NameTable: Name table exhausted");

		const auto id = static_cast<IndexType>(names.size());

		names.emplace_back(name);

		try {
			ids.emplace(std::string_view(names.back()), id);
		} catch (...) {
			names.pop_back();
			throw;
		}

		return id;
	}

	std::optional<IndexType> find(std::string_view name) const {
		auto it = ids.find(name);
		if (it != ids.end())
			return it->second;

		return std::nullopt;
	}

	std::string_view nameOf(IndexType id) const { return names.at(id); }
	[[nodiscard]] size_t size() const noexcept { return names.size(); }

private:
	std::deque<std::string> names;
	std::unordered_map<std::string_view, IndexType> ids;
};

} // namespace Blackthorn