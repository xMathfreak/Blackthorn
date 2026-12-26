#include "Blackthorn/Scripting/LuaTableRef.hpp"

#include <string>

namespace Blackthorn::Scripting {

LuaTableRef LuaTableRef::capture(lua_State* L, int index) {
	LuaTableRef result;

	if (lua_istable(L, index))
		result.bind(L, index);

	return result;
}

LuaResult<LuaTableRef> LuaConverter<LuaTableRef>::fromLua(lua_State* L, int index) {
	if (!lua_istable(L, index)) {
		return LuaError{
			.message = std::string("table expected, got ") + luaL_typename(L, index),
			.argIndex = index
		};
	}

	LuaTableRef table = LuaTableRef::capture(L, index);

	if (!table.valid())
		return LuaError{ .message = "table references need a LuaScript state", .argIndex = index };

	return table;
}

void LuaConverter<LuaTableRef>::push(lua_State* L, const LuaTableRef& table) {
	if (!table.push(L))
		lua_pushnil(L);
}

} // namespace Blackthorn::Scripting
