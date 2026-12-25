#include "Blackthorn/Scripting/LuaValue.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include <lauxlib.h>

namespace Blackthorn::Scripting {

namespace {

/// Cap on values in one conversion. The per-table cap alone would still allow
/// a deeply nested tree to grow far larger than any definition needs.
constexpr size_t kMaxTotalNodes = size_t{ 1 } << 20;

template <typename... Ts>
struct Overloaded : Ts... {
	using Ts::operator()...;
};

LuaResult<LuaValue> convert(lua_State* L, int index, int argIndex, size_t& nodes);

/// @param tableIndex Absolute stack index of the table.
LuaResult<LuaValue> convertTable(lua_State* L, int tableIndex, int argIndex, size_t& nodes) {
	Detail::NestingGuard guard;
	if (!guard.ok())
		return LuaError{ .message="table nesting too deep", .argIndex=argIndex };

	const int base = lua_gettop(L);

	// Entries with positive integer keys, and entries with string keys.
	std::vector<std::pair<lua_Integer, LuaValue>> positional;
	LuaValue::Object named;
	size_t count = 0;

	const auto fail = [&](LuaError error) -> LuaResult<LuaValue> {
		lua_settop(L, base);
		return error;
	};

	lua_pushnil(L);
	while (true) {
		if (!lua_checkstack(L, 3))
			return fail(LuaError{ .message="Lua stack overflow", .argIndex=argIndex });

		if (lua_next(L, tableIndex) == 0)
			break;

		if (++count > Detail::kMaxContainerElements)
			return fail(LuaError{ .message="table too large", .argIndex=argIndex });

		const int valueIndex = lua_gettop(L);
		const int keyIndex = valueIndex - 1;

		lua_Integer position = 0;
		std::string name;

		// Only read the key in its own type: converting a number key to a
		// string in place would confuse lua_next.
		if (lua_type(L, keyIndex) == LUA_TSTRING) {
			size_t length = 0;
			const char* data = lua_tolstring(L, keyIndex, &length);
			name.assign(data, length);
		} else if (lua_isinteger(L, keyIndex)) {
			position = lua_tointeger(L, keyIndex);

			if (position < 1)
				return fail(LuaError{ .message="array keys must be positive", .argIndex=argIndex });
		} else {
			return fail(LuaError{
				.message=std::string("unsupported table key of type '") + luaL_typename(L, keyIndex) + "'",
				.argIndex=argIndex
			});
		}

		LuaResult<LuaValue> element = convert(L, valueIndex, argIndex, nodes);
		if (!element.ok()) {
			const std::string segment = position != 0
				? "[" + std::to_string(position) + "]"
				: "[\"" + name + "\"]";

			return fail(Detail::withPath(std::move(element.error()), segment));
		}

		if (position != 0)
			positional.emplace_back(position, std::move(element.value()));
		else
			named.emplace_back(std::move(name), std::move(element.value()));

		lua_pop(L, 1); // Keep the key for lua_next.
	}

	lua_settop(L, base);

	if (!positional.empty() && !named.empty())
		return LuaError{ .message="table mixes array and string keys", .argIndex=argIndex };

	if (!positional.empty()) {
		std::ranges::sort(positional, {}, &std::pair<lua_Integer, LuaValue>::first);

		LuaValue::Array array;
		array.reserve(positional.size());

		for (size_t i = 0; i < positional.size(); ++i) {
			if (positional[i].first != static_cast<lua_Integer>(i) + 1)
				return LuaError{ .message="array has gaps; keys must run 1..n", .argIndex=argIndex };

			array.push_back(std::move(positional[i].second));
		}

		return LuaValue{ .value = std::move(array) };
	}

	std::ranges::sort(named, {}, &LuaValue::Member::first);
	return LuaValue{ .value = std::move(named) };
}

/// @param index Absolute stack index.
LuaResult<LuaValue> convert(lua_State* L, int index, int argIndex, size_t& nodes) {
	if (++nodes > kMaxTotalNodes)
		return LuaError{ .message="value too large", .argIndex=argIndex };

	switch (lua_type(L, index)) {
		case LUA_TNIL:
		case LUA_TNONE:
			return LuaValue{};

		case LUA_TBOOLEAN:
			return LuaValue{ .value = lua_toboolean(L, index) != 0 };

		case LUA_TNUMBER:
			return LuaValue{ .value = static_cast<double>(lua_tonumber(L, index)) };

		case LUA_TSTRING: {
			size_t length = 0;
			const char* data = lua_tolstring(L, index, &length);
			return LuaValue{ .value = std::string(data, length) };
		}

		case LUA_TTABLE:
			return convertTable(L, index, argIndex, nodes);

		case LUA_TFUNCTION: {
			LuaFunctionRef ref = LuaFunctionRef::capture(L, index);

			if (!ref.valid())
				return LuaError{ .message="function values need a LuaScript state", .argIndex=argIndex };

			return LuaValue{ .value = std::make_shared<LuaFunctionRef>(std::move(ref)) };
		}

		default:
			return LuaError{
				.message=std::string("unsupported value of type '") + luaL_typename(L, index) + "'",
				.argIndex=argIndex
			};
	}
}

void pushValue(lua_State* L, const LuaValue& value) {
	Detail::NestingGuard guard;

	// Pushing cannot report failure, so degrade to nil rather than raise an
	// error that no protected call would catch.
	if (!guard.ok() || !lua_checkstack(L, 4)) {
		lua_pushnil(L);
		return;
	}

	std::visit(Overloaded{
		[&](std::monostate) {
			lua_pushnil(L);
		},
		[&](bool flag) {
			lua_pushboolean(L, flag ? 1 : 0);
		},
		[&](double number) {
			lua_pushnumber(L, number);
		},
		[&](const std::string& text) {
			lua_pushlstring(L, text.data(), text.size());
		},
		[&](const LuaValue::Array& array) {
			lua_createtable(L, static_cast<int>(array.size()), 0);

			for (size_t i = 0; i < array.size(); ++i) {
				pushValue(L, array[i]);
				lua_rawseti(L, -2, static_cast<lua_Integer>(i) + 1);
			}
		},
		[&](const LuaValue::Object& object) {
			lua_createtable(L, 0, static_cast<int>(object.size()));

			for (const LuaValue::Member& member : object) {
				lua_pushlstring(L, member.first.data(), member.first.size());
				pushValue(L, member.second);
				lua_rawset(L, -3);
			}
		},
		[&](const LuaValue::Function& function) {
			if (!function || !function->push(L))
				lua_pushnil(L);
		}
	}, value.value);
}

} // namespace

LuaResult<LuaValue> LuaConverter<LuaValue>::fromLua(lua_State* L, int index) {
	size_t nodes = 0;
	return convert(L, lua_absindex(L, index), index, nodes);
}

void LuaConverter<LuaValue>::push(lua_State* L, const LuaValue& value) {
	pushValue(L, value);
}

} // namespace Blackthorn::Scripting
