#pragma once

#include <string>
#include <string_view>

struct StringHash {
	using is_transparent = void;

	[[nodiscard]]
	std::size_t operator()(const char* cc) const noexcept {
		return std::hash<std::string_view>{}(cc);
	}

	[[nodiscard]]
	size_t operator()(std::string_view sv) const noexcept {
		return std::hash<std::string_view>{}(sv);
	}

	[[nodiscard]]
	size_t operator()(const std::string& s) const noexcept {
		return std::hash<std::string_view>{}(s);
	}
};

struct StringEqual {
	using is_transparent = void;

	bool operator()(std::string_view lhs, std::string_view rhs) const noexcept {
		return lhs == rhs;
	}
};