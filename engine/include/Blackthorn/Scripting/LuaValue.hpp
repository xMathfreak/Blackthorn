#pragma once

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <lua.h>

#include "Blackthorn/Core/Export.hpp"
#include "Blackthorn/Scripting/LuaConverter.hpp"
#include "Blackthorn/Scripting/LuaFunctionRef.hpp"
#include "Blackthorn/Scripting/LuaResult.hpp"

namespace Blackthorn::Scripting {

/**
 * @brief A Lua value copied into plain C++ data.
 *
 * Lets C++ read tables with mixed contents, such as definitions written in
 * Lua, without a converter per struct. Tables become one of two kinds:
 * - Array: keys are exactly 1..n, n > 0.
 * - Object: string keys only, sorted by key so iteration order is the same on
 *   every run. An empty table is an empty Object.
 * Tables that mix the two, have gaps, or use other key types are rejected.
 *
 * Functions are kept as shared LuaFunctionRef handles. Userdata and threads
 * are rejected.
 */
struct LuaValue {
	using Array = std::vector<LuaValue>;
	struct Member;
	using Object = std::vector<Member>; ///< Sorted by key.
	using Function = std::shared_ptr<LuaFunctionRef>;

	using Storage = std::variant<
		std::monostate, // nil
		bool,
		double,
		std::string,
		Array,
		Object,
		Function
	>;

	Storage value;

	/// Builds an Object, sorting @p members by key. Keys must be unique.
	[[nodiscard]]
	static LuaValue object(Object members);

	[[nodiscard]]
	bool isNil() const noexcept {
		return std::holds_alternative<std::monostate>(value);
	}

	/**
	 * @brief Looks up a member of an Object.
	 * @return nullptr if this is not an Object or the key is absent.
	 */
	[[nodiscard]]
	const LuaValue* find(std::string_view key) const noexcept;

	/// @return A name for error messages, such as "number" or "array".
	[[nodiscard]] std::string_view typeName() const noexcept {
		static_assert(std::variant_size_v<Storage> == 7, "update typeName() for the new alternative");

		switch (value.index()) {
			case 0: return "nil";
			case 1: return "boolean";
			case 2: return "number";
			case 3: return "string";
			case 4: return "array";
			case 5: return "table";
			case 6: return "function";
			default: return "unknown";
		}
	}
};

struct LuaValue::Member {
	std::string first;
	LuaValue second;
};

[[nodiscard]]
inline LuaValue LuaValue::object(LuaValue::Object members) {
	std::ranges::sort(members, {}, &Member::first);

	if (std::ranges::adjacent_find(members, {}, &Member::first) != members.end())
		throw std::invalid_argument("LuaValue::object: duplicate member key");

	return LuaValue{ .value = std::move(members) };
}

[[nodiscard]]
inline const LuaValue* LuaValue::find(std::string_view key) const noexcept {
	const Object* members = std::get_if<Object>(&value);

	if (!members)
		return nullptr;

	const auto it = std::ranges::lower_bound(
		*members, key, {}, [](const Member& member) -> std::string_view { return member.first; }
	);

	return it != members->end() && it->first == key ? &it->second : nullptr;
}

/**
 * @brief Converts between Lua values and LuaValue.
 *
 * fromLua() copies the value. It enforces the nesting limit and element cap
 * from LuaConverter.hpp, plus a cap on the total number of values, and errors
 * name the failing location, for example `["effect"]["parameters"]: ...`.
 * Table access is raw, so metamethods never run.
 *
 * push() builds a new table. A function from a different script is pushed as
 * nil.
 */
template <>
struct BLACKTHORN_API LuaConverter<LuaValue> {
	static LuaResult<LuaValue> fromLua(lua_State* L, int index);
	static void push(lua_State* L, const LuaValue& value);
};

} // namespace Blackthorn::Scripting
